#include "nnvme/nnvme.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

#define NVME_REG_CAP      0x00
#define NVME_REG_VS       0x08
#define NVME_REG_CC       0x14
#define NVME_REG_CSTS     0x1C
#define NVME_REG_AQA      0x24
#define NVME_REG_ASQ      0x28
#define NVME_REG_ACQ      0x30
#define NVME_REG_NSSR     0x20

#define NVME_CC_ENABLE    (1u << 0)
#define NVME_CC_CSS_NVM   (0u << 4)
#define NVME_CC_EN_CMSS   (0u << 11)
#define NVME_CC_IOCQES(n) (((n) & 0xFu) << 20)
#define NVME_CC_IOSQES(n) (((n) & 0xFu) << 16)

#define NVME_CSTS_RDY     (1u << 0)
#define NVME_CSTS_CFS     (1u << 1)
#define NVME_CSTS_SHST(n) (((n) >> 2) & 0x3u)

#define NVME_ADMIN_CMD_CREATE_IO_SQ 0x01
#define NVME_ADMIN_CMD_CREATE_IO_CQ 0x05
#define NVME_ADMIN_CMD_IDENTIFY      0x06
#define NVME_ADMIN_CMD_ABORT         0x08
#define NVME_ADMIN_CMD_SET_FEATURES  0x09

#define NVME_IO_CMD_READ   0x02
#define NVME_IO_CMD_WRITE  0x01
#define NVME_IO_CMD_FLUSH  0x00

#define NVME_ID_NS_CSI_NVM 0x00

typedef struct {
    NNVME_DEVICE_EXT *ext;
    NNVME_SUBMISSION_QUEUE_ENTRY entries[NNVME_IO_QUEUE_DEPTH];
} NNVME_CMD_CONTEXT;

static inline void nvme_mmio_write32(NNVME_DEVICE_EXT *ext, uint32_t off, uint32_t val) {
    if (ext->regs_virt && ext->kernel && ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)ext->regs_virt + off, val);
}

static inline uint32_t nvme_mmio_read32(NNVME_DEVICE_EXT *ext, uint32_t off) {
    if (ext->regs_virt && ext->kernel && ext->kernel->mmio_read32)
        return ext->kernel->mmio_read32((uint8_t *)ext->regs_virt + off);
    return 0;
}

static inline void nvme_mmio_write64(NNVME_DEVICE_EXT *ext, uint32_t off, uint64_t val) {
    if (ext->regs_virt && ext->kernel && ext->kernel->mmio_write64)
        ext->kernel->mmio_write64((uint8_t *)ext->regs_virt + off, val);
}

static NB_STATUS nvme_queue_init(NNVME_DEVICE_EXT *ext, NNVME_QUEUE *q,
                                  uint32_t depth, uint32_t queue_id) {
    uint32_t sq_size = depth * sizeof(NNVME_SUBMISSION_QUEUE_ENTRY);
    uint32_t cq_size = depth * sizeof(NNVME_COMPLETION_QUEUE_ENTRY);
    if (ext->kernel->alloc_zero_pool) {
        q->submission_virt = ext->kernel->alloc_zero_pool(NNVME_PAGE_SIZE);
        q->completion_virt = ext->kernel->alloc_zero_pool(NNVME_PAGE_SIZE);
    }
    if (!q->submission_virt || !q->completion_virt)
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    q->submission_phys = (uint64_t)(uintptr_t)q->submission_virt;
    q->completion_phys = (uint64_t)(uintptr_t)q->completion_virt;
    q->depth = depth;
    q->head = 0;
    q->tail = 0;
    q->phase = 1;
    q->queue_id = queue_id;
    (void)sq_size; (void)cq_size;
    return NB_STATUS_SUCCESS;
}


static uint16_t nvme_next_cid(NNVME_DEVICE_EXT *ext) {
    uint16_t cid = ext->next_command_id++;
    if (ext->next_command_id == 0) ext->next_command_id = 1;
    return cid;
}

static NB_STATUS nvme_submit_admin_cmd(NNVME_DEVICE_EXT *ext,
                                        NNVME_SUBMISSION_QUEUE_ENTRY *cmd,
                                        NNVME_COMPLETION_QUEUE_ENTRY *cqe_out) {
    if (!ext->admin_sq.submission_virt) return NB_STATUS_DEVICE_ERROR;
    nb_lock_acquire(&ext->lock);
    NNVME_SUBMISSION_QUEUE_ENTRY *sq = (NNVME_SUBMISSION_QUEUE_ENTRY *)ext->admin_sq.submission_virt;
    uint32_t tail = ext->admin_sq.tail;
    memcpy(&sq[tail], cmd, sizeof(NNVME_SUBMISSION_QUEUE_ENTRY));
    ext->admin_sq.tail = (tail + 1) % ext->admin_sq.depth;
    nvme_mmio_write32(ext, 0x1000, ext->admin_sq.tail);
    nb_lock_release(&ext->lock);
    uint32_t wait_count = 0;
    while (wait_count < 100000) {
        NNVME_COMPLETION_QUEUE_ENTRY *cq = (NNVME_COMPLETION_QUEUE_ENTRY *)ext->admin_cq.completion_virt;
        NNVME_COMPLETION_QUEUE_ENTRY *entry = &cq[ext->admin_cq.head];
        if (entry->phase_tag == ext->admin_cq.phase) {
            if (cqe_out) memcpy(cqe_out, entry, sizeof(NNVME_COMPLETION_QUEUE_ENTRY));
            ext->admin_cq.head = (ext->admin_cq.head + 1) % ext->admin_cq.depth;
            if (ext->admin_cq.head == 0) ext->admin_cq.phase ^= 1;
            nvme_mmio_write32(ext, 0x1000 + 0x1000, ext->admin_cq.head);
            ext->completed_commands++;
            return NB_STATUS_SUCCESS;
        }
        wait_count++;
        __asm__ __volatile__("pause");
    }
    ext->failed_commands++;
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nvme_enable_controller(NNVME_DEVICE_EXT *ext) {
    uint32_t cc = NVME_CC_CSS_NVM | NVME_CC_EN_CMSS |
                  NVME_CC_IOSQES(6) | NVME_CC_IOCQES(4) | NVME_CC_ENABLE;
    nvme_mmio_write32(ext, NVME_REG_CC, cc);
    uint32_t wait_count = 0;
    while (wait_count < 100000) {
        uint32_t csts = nvme_mmio_read32(ext, NVME_REG_CSTS);
        if (csts & NVME_CSTS_RDY) return NB_STATUS_SUCCESS;
        wait_count++;
        __asm__ __volatile__("pause");
    }
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nvme_disable_controller(NNVME_DEVICE_EXT *ext) {
    uint32_t cc = nvme_mmio_read32(ext, NVME_REG_CC) & ~NVME_CC_ENABLE;
    nvme_mmio_write32(ext, NVME_REG_CC, cc);
    uint32_t wait_count = 0;
    while (wait_count < 100000) {
        uint32_t csts = nvme_mmio_read32(ext, NVME_REG_CSTS);
        if (!(csts & NVME_CSTS_RDY)) return NB_STATUS_SUCCESS;
        wait_count++;
        __asm__ __volatile__("pause");
    }
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nvme_create_io_queues(NNVME_DEVICE_EXT *ext) {
    {
        NNVME_SUBMISSION_QUEUE_ENTRY cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.opcode = NVME_ADMIN_CMD_CREATE_IO_CQ;
        cmd.prp1 = ext->io_cq.completion_phys;
        cmd.cdw10 = ((ext->io_cq.depth - 1) << 16) | ext->io_cq.queue_id;
        cmd.cdw11 = 0x01;
        NNVME_COMPLETION_QUEUE_ENTRY cqe;
        memset(&cqe, 0, sizeof(cqe));
        NB_STATUS st = nvme_submit_admin_cmd(ext, &cmd, &cqe);
        if (st != NB_STATUS_SUCCESS) return st;
    }
    {
        NNVME_SUBMISSION_QUEUE_ENTRY cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.opcode = NVME_ADMIN_CMD_CREATE_IO_SQ;
        cmd.prp1 = ext->io_sq.submission_phys;
        cmd.cdw10 = ((ext->io_sq.depth - 1) << 16) | ext->io_sq.queue_id;
        cmd.cdw11 = (ext->io_cq.queue_id << 16) | 0x01;
        NNVME_COMPLETION_QUEUE_ENTRY cqe;
        memset(&cqe, 0, sizeof(cqe));
        NB_STATUS st = nvme_submit_admin_cmd(ext, &cmd, &cqe);
        if (st != NB_STATUS_SUCCESS) return st;
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvme_identify_namespaces(NNVME_DEVICE_EXT *ext) {
    if (!ext->kernel->alloc_zero_pool) return NB_STATUS_INSUFFICIENT_RESOURCES;
    void *buf = ext->kernel->alloc_zero_pool(NNVME_PAGE_SIZE);
    if (!buf) return NB_STATUS_INSUFFICIENT_RESOURCES;
    NNVME_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_CMD_IDENTIFY;
    cmd.nsid = 0;
    cmd.prp1 = (uint64_t)(uintptr_t)buf;
    cmd.cdw10 = 0;
    NNVME_COMPLETION_QUEUE_ENTRY cqe;
    memset(&cqe, 0, sizeof(cqe));
    NB_STATUS st = nvme_submit_admin_cmd(ext, &cmd, &cqe);
    if (st != NB_STATUS_SUCCESS) {
        if (ext->kernel->free_pool) ext->kernel->free_pool(buf);
        return st;
    }
    uint32_t nn = 0;
    nn = ((uint32_t *)buf)[0];
    if (nn > NNVME_MAX_NAMESPACES) nn = NNVME_MAX_NAMESPACES;
    ext->namespace_count = nn;
    if (ext->kernel->free_pool) ext->kernel->free_pool(buf);
    for (uint32_t i = 0; i < nn; i++) {
        void *ns_buf = ext->kernel->alloc_zero_pool(NNVME_PAGE_SIZE);
        if (!ns_buf) continue;
        memset(&cmd, 0, sizeof(cmd));
        cmd.opcode = NVME_ADMIN_CMD_IDENTIFY;
        cmd.nsid = i + 1;
        cmd.prp1 = (uint64_t)(uintptr_t)ns_buf;
        cmd.cdw10 = 0;
        memset(&cqe, 0, sizeof(cqe));
        st = nvme_submit_admin_cmd(ext, &cmd, &cqe);
        if (st == NB_STATUS_SUCCESS) {
            NNVME_IDENTIFY_NAMESPACE *ns_id = (NNVME_IDENTIFY_NAMESPACE *)ns_buf;
            ext->namespaces[i].namespace_id = i + 1;
            ext->namespaces[i].identify = *ns_id;
            ext->namespaces[i].active = 1;
            uint32_t lba_shift = ns_id->flbas & 0x0F;
            ext->namespaces[i].info.block_size = 1u << lba_shift;
            ext->namespaces[i].info.total_blocks = (uint32_t)ns_id->nsze;
            ext->namespaces[i].info.capacity_bytes = ns_id->nsze * (1u << lba_shift);
            ext->namespaces[i].info.namespace_id = i + 1;
        }
        if (ext->kernel->free_pool) ext->kernel->free_pool(ns_buf);
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvme_init_controller(NNVME_DEVICE_EXT *ext) {
    NB_STATUS st = nvme_disable_controller(ext);
    if (st != NB_STATUS_SUCCESS && st != NB_STATUS_IO_TIMEOUT) return st;
    nvme_mmio_write32(ext, NVME_REG_NSSR, 0);
    uint32_t aqa = (ext->admin_sq.depth - 1) | ((ext->admin_cq.depth - 1) << 16);
    nvme_mmio_write32(ext, NVME_REG_AQA, aqa);
    nvme_mmio_write64(ext, NVME_REG_ASQ, ext->admin_sq.submission_phys);
    nvme_mmio_write64(ext, NVME_REG_ACQ, ext->admin_cq.completion_phys);
    st = nvme_enable_controller(ext);
    if (st != NB_STATUS_SUCCESS) return st;
    st = nvme_create_io_queues(ext);
    if (st != NB_STATUS_SUCCESS) return st;
    st = nvme_identify_namespaces(ext);
    return st;
}

static NB_STATUS nvme_io_command(NNVME_DEVICE_EXT *ext, uint8_t opcode,
                                  uint32_t nsid, uint64_t lba, uint32_t count,
                                  void *buffer) {
    if (!ext->io_sq.submission_virt) return NB_STATUS_DEVICE_ERROR;
    nb_lock_acquire(&ext->lock);
    NNVME_SUBMISSION_QUEUE_ENTRY *sq = (NNVME_SUBMISSION_QUEUE_ENTRY *)ext->io_sq.submission_virt;
    NNVME_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = opcode;
    cmd.nsid = nsid;
    cmd.prp1 = (uint64_t)(uintptr_t)buffer;
    cmd.cdw10 = (uint32_t)(lba & 0xFFFFFFFF);
    cmd.cdw11 = (uint32_t)(lba >> 32);
    cmd.cdw12 = count - 1;
    cmd.cid = nvme_next_cid(ext);
    uint32_t tail = ext->io_sq.tail;
    memcpy(&sq[tail], &cmd, sizeof(NNVME_SUBMISSION_QUEUE_ENTRY));
    ext->io_sq.tail = (tail + 1) % ext->io_sq.depth;
    uint32_t db_off = 0x1000;
    nvme_mmio_write32(ext, db_off, ext->io_sq.tail);
    nb_lock_release(&ext->lock);
    uint32_t wait_count = 0;
    while (wait_count < 1000000) {
        NNVME_COMPLETION_QUEUE_ENTRY *cq = (NNVME_COMPLETION_QUEUE_ENTRY *)ext->io_cq.completion_virt;
        NNVME_COMPLETION_QUEUE_ENTRY *entry = &cq[ext->io_cq.head];
        if (entry->phase_tag == ext->io_cq.phase) {
            ext->io_cq.head = (ext->io_cq.head + 1) % ext->io_cq.depth;
            if (ext->io_cq.head == 0) ext->io_cq.phase ^= 1;
            nvme_mmio_write32(ext, db_off + 0x1000, ext->io_cq.head);
            ext->completed_commands++;
            return NB_STATUS_SUCCESS;
        }
        wait_count++;
        __asm__ __volatile__("pause");
    }
    ext->failed_commands++;
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nvme_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvme_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvme_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NNVME_DEVICE_EXT *ext = (NNVME_DEVICE_EXT *)dev->device_extension;
    if (!ext || !ext->running) return NB_STATUS_DEVICE_ERROR;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;
    if (ext->namespace_count == 0) return NB_STATUS_NO_MEDIA;
    NNVME_NAMESPACE *ns = &ext->namespaces[0];
    if (!ns->active) return NB_STATUS_NO_MEDIA;
    uint32_t block_size = ns->info.block_size;
    if (block_size == 0) block_size = 512;
    uint64_t lba = req->offset / block_size;
    uint32_t count = (req->buffer_length + block_size - 1) / block_size;
    NB_STATUS st = nvme_io_command(ext, NVME_IO_CMD_READ, ns->namespace_id,
                                    lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = req->buffer_length;
    return st;
}

static NB_STATUS nvme_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NNVME_DEVICE_EXT *ext = (NNVME_DEVICE_EXT *)dev->device_extension;
    if (!ext || !ext->running) return NB_STATUS_DEVICE_ERROR;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;
    if (ext->namespace_count == 0) return NB_STATUS_NO_MEDIA;
    NNVME_NAMESPACE *ns = &ext->namespaces[0];
    if (!ns->active) return NB_STATUS_NO_MEDIA;
    uint32_t block_size = ns->info.block_size;
    if (block_size == 0) block_size = 512;
    uint64_t lba = req->offset / block_size;
    uint32_t count = (req->buffer_length + block_size - 1) / block_size;
    NB_STATUS st = nvme_io_command(ext, NVME_IO_CMD_WRITE, ns->namespace_id,
                                    lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = req->buffer_length;
    return st;
}

static NB_STATUS nvme_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NNVME_DEVICE_EXT *ext = (NNVME_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    switch (req->io_control_code) {
    case NNVME_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(NNVME_CTRL_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NNVME_CTRL_INFO *info = (NNVME_CTRL_INFO *)req->buffer;
        memset(info, 0, sizeof(*info));
        info->cap = nvme_mmio_read32(ext, 0x00) | ((uint64_t)nvme_mmio_read32(ext, 0x04) << 32);
        info->vs = nvme_mmio_read32(ext, NVME_REG_VS);
        info->cc = nvme_mmio_read32(ext, NVME_REG_CC);
        info->csts = nvme_mmio_read32(ext, NVME_REG_CSTS);
        info->nn = ext->namespace_count;
        memcpy(info->serial, ext->controller_id.serial_number, 20);
        memcpy(info->model, ext->controller_id.model_number, 40);
        memcpy(info->firmware, ext->controller_id.firmware_revision, 8);
        req->bytes_transferred = sizeof(NNVME_CTRL_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NNVME_IOCTL_START: {
        NB_STATUS st = nvme_init_controller(ext);
        if (st == NB_STATUS_SUCCESS) ext->running = 1;
        return st;
    }
    case NNVME_IOCTL_STOP: {
        NB_STATUS st = nvme_disable_controller(ext);
        ext->running = 0;
        return st;
    }
    case NNVME_IOCTL_IDENTIFY: {
        if (!req->buffer || req->buffer_length < sizeof(NNVME_IDENTIFY_CONTROLLER))
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(req->buffer, &ext->controller_id, sizeof(NNVME_IDENTIFY_CONTROLLER));
        req->bytes_transferred = sizeof(NNVME_IDENTIFY_CONTROLLER);
        return NB_STATUS_SUCCESS;
    }
    case NNVME_IOCTL_GET_NS_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NNVME_NS_INFO) * NNVME_MAX_NAMESPACES)
            return NB_STATUS_BUFFER_TOO_SMALL;
        for (uint32_t i = 0; i < ext->namespace_count; i++)
            memcpy((char *)req->buffer + i * sizeof(NNVME_NS_INFO),
                   &ext->namespaces[i].info, sizeof(NNVME_NS_INFO));
        req->bytes_transferred = sizeof(NNVME_NS_INFO) * ext->namespace_count;
        return NB_STATUS_SUCCESS;
    }
    case NNVME_IOCTL_FLUSH: {
        if (ext->namespace_count == 0) return NB_STATUS_SUCCESS;
        return nvme_io_command(ext, NVME_IO_CMD_FLUSH, ext->namespaces[0].namespace_id, 0, 0, NULL);
    }
    case NNVME_IOCTL_READ:
    case NNVME_IOCTL_WRITE: {
        if (!req->buffer || req->buffer_length < sizeof(NNVME_IO_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NNVME_IO_INPUT *io = (NNVME_IO_INPUT *)req->buffer;
        uint8_t opcode = (req->io_control_code == NNVME_IOCTL_READ) ?
                          NVME_IO_CMD_READ : NVME_IO_CMD_WRITE;
        NB_STATUS st = nvme_io_command(ext, opcode, io->nsid, io->lba,
                                        io->count, io->buffer);
        if (st == NB_STATUS_SUCCESS)
            req->bytes_transferred = io->count * 512;
        return st;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nvme_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvme_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NNVME_DEVICE_EXT *ext = (NNVME_DEVICE_EXT *)dev->device_extension;
    if (!ext) return NB_STATUS_INVALID_PARAMETER;
    if (req->minor_function == NB_POWER_MN_SET_POWER_STATE) {
        NB_POWER_STATE *state = (NB_POWER_STATE *)req->buffer;
        if (state && *state == NB_POWER_D3 && ext->running) {
            nvme_disable_controller(ext);
            ext->running = 0;
        }
        if (state) dev->power_state = *state;
    }
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;
    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nvme_drv_create;
    dt.close = nvme_drv_close;
    dt.pnp = nvme_drv_pnp;
    dt.power = nvme_drv_power;
    dt.device_control = nvme_drv_devctl;
    dt.read = nvme_drv_read;
    dt.write = nvme_drv_write;
    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;
    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nnvme0", sizeof(NNVME_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;
    NNVME_DEVICE_EXT *ext = (NNVME_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);
    ext->next_command_id = 1;
    if (kernel->alloc_zero_pool) {
        ext->regs_virt = kernel->alloc_zero_pool(0x2000);
        if (ext->regs_virt) ext->regs_phys = (uint64_t)(uintptr_t)ext->regs_virt;
    }
    st = nvme_queue_init(ext, &ext->admin_sq, NNVME_ADMIN_QUEUE_DEPTH, 0);
    if (st != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(kernel, "nnvme", "entry", "Admin SQ init failed");
        return st;
    }
    st = nvme_queue_init(ext, &ext->admin_cq, NNVME_ADMIN_QUEUE_DEPTH, 0);
    if (st != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(kernel, "nnvme", "entry", "Admin CQ init failed");
        return st;
    }
    st = nvme_queue_init(ext, &ext->io_sq, NNVME_IO_QUEUE_DEPTH, 1);
    if (st != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(kernel, "nnvme", "entry", "IO SQ init failed");
        return st;
    }
    st = nvme_queue_init(ext, &ext->io_cq, NNVME_IO_QUEUE_DEPTH, 1);
    if (st != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(kernel, "nnvme", "entry", "IO CQ init failed");
        return st;
    }
    ext->initialized = 1;
    NB_LOG_INFO(kernel, "nnvme", "entry", "NVMe driver initialized");
    return NB_STATUS_SUCCESS;
}
