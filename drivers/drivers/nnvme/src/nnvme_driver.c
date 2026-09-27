#include <nnvme/nnvme.h>
#include <stdint.h>
#include <string.h>

static void nvme_mmio_write32(NVMe_CONTROLLER *ctrl, uint32_t offset, uint32_t value);
static uint32_t nvme_mmio_read32(NVMe_CONTROLLER *ctrl, uint32_t offset);
static void nvme_ring_doorbell_admin_sq(NVMe_CONTROLLER *ctrl);
static void nvme_ring_doorbell_cq(NVMe_CONTROLLER *ctrl, uint32_t cq_offset, uint16_t tail);
static uint16_t nvme_alloc_cid(NVMe_CONTROLLER *ctrl);
static NB_STATUS nvme_submit_admin_command(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, NVMe_SUBMISSION_QUEUE_ENTRY *cmd, NVMe_COMPLETION_QUEUE_ENTRY *completion);
static NB_STATUS nvme_send_identify(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, void *buffer);
static NB_STATUS nvme_create_io_queues(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel);
static NB_STATUS nvme_submit_io_command(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, NVMe_SUBMISSION_QUEUE_ENTRY *cmd, NVMe_COMPLETION_QUEUE_ENTRY *completion);
static NB_STATUS nnvme_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nnvme_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nnvme_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nnvme_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static void nvme_mmio_write32(NVMe_CONTROLLER *ctrl, uint32_t offset, uint32_t value)
{
    ctrl->regs[offset / 4] = value;
}

static uint32_t nvme_mmio_read32(NVMe_CONTROLLER *ctrl, uint32_t offset)
{
    return ctrl->regs[offset / 4];
}

static void nvme_ring_doorbell_admin_sq(NVMe_CONTROLLER *ctrl)
{
    uint32_t offset = NVMe_REG_CSTS + 4 * ctrl->doorbell_stride + 4;
    nvme_mmio_write32(ctrl, offset, ctrl->admin_sq_head);
}

static void nvme_ring_doorbell_cq(NVMe_CONTROLLER *ctrl, uint32_t cq_offset, uint16_t tail)
{
    uint32_t offset = NVMe_REG_CSTS + 4 * ctrl->doorbell_stride * cq_offset;
    nvme_mmio_write32(ctrl, offset, tail);
}

static uint16_t nvme_alloc_cid(NVMe_CONTROLLER *ctrl)
{
    uint16_t cid = ctrl->next_cid++;
    if (ctrl->next_cid == 0)
        ctrl->next_cid = 1;
    return cid;
}

static NB_STATUS nvme_submit_admin_command(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel,
                                           NVMe_SUBMISSION_QUEUE_ENTRY *cmd,
                                           NVMe_COMPLETION_QUEUE_ENTRY *completion)
{
    uint16_t cid = nvme_alloc_cid(ctrl);
    cmd->cdw0 = (cmd->cdw0 & 0xFFFF0000) | cid;

    uint16_t tail = ctrl->admin_sq_head;
    memcpy(&ctrl->admin_sq[tail], cmd, sizeof(NVMe_SUBMISSION_QUEUE_ENTRY));
    tail = (tail + 1) % (ctrl->max_queue_entries + 1);
    ctrl->admin_sq_head = tail;

    nvme_ring_doorbell_admin_sq(ctrl);

    for (int i = 0; i < 100000; i++) {
        uint16_t status = ctrl->admin_cq[ctrl->admin_cq_tail].status;
        if ((status & 1) == ctrl->admin_phase) {
            memcpy(completion, &ctrl->admin_cq[ctrl->admin_cq_tail], sizeof(NVMe_COMPLETION_QUEUE_ENTRY));
            ctrl->admin_cq_tail = (ctrl->admin_cq_tail + 1) % (ctrl->max_queue_entries + 1);
            if (ctrl->admin_cq_tail == 0)
                ctrl->admin_phase ^= 1;
            nvme_ring_doorbell_cq(ctrl, 0, ctrl->admin_cq_tail);
            return NB_STATUS_SUCCESS;
        }
    }

    NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Admin command timed out");
    return NB_STATUS_ERROR;
}

static NB_STATUS nvme_send_identify(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, void *buffer)
{
    (void)buffer;
    uint32_t buf_phys = 0;

    NVMe_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = (NVMe_CMD_IDENTIFY << 0);
    cmd.nsid = 0;
    cmd.prp1 = buf_phys;
    cmd.cdw10 = NVMe_IDENTIFY_CNS_NS;
    cmd.cdw11 = 1;

    NVMe_COMPLETION_QUEUE_ENTRY comp;
    return nvme_submit_admin_command(ctrl, kernel, &cmd, &comp);
}

static NB_STATUS nvme_create_io_queues(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel)
{
    uint32_t cq_phys = 0;

    NVMe_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = (NVMe_CMD_CREATE_IO_CQ << 0);
    cmd.prp1 = cq_phys;
    cmd.cdw10 = ctrl->queue_size;
    cmd.cdw11 = (1 << 0) | (1 << 1);

    NVMe_COMPLETION_QUEUE_ENTRY comp;
    NB_STATUS status = nvme_submit_admin_command(ctrl, kernel, &cmd, &comp);
    if (status != NB_STATUS_SUCCESS)
        return status;

    uint32_t sq_phys = 0;

    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = (NVMe_CMD_CREATE_IO_SQ << 0);
    cmd.prp1 = sq_phys;
    cmd.cdw10 = ctrl->queue_size;
    cmd.cdw11 = (1 << 0) | (0 << 2);
    cmd.cdw11 |= (0 << 16);

    status = nvme_submit_admin_command(ctrl, kernel, &cmd, &comp);
    return status;
}

static NB_STATUS nvme_submit_io_command(NVMe_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel,
                                        NVMe_SUBMISSION_QUEUE_ENTRY *cmd,
                                        NVMe_COMPLETION_QUEUE_ENTRY *completion)
{
    uint16_t cid = nvme_alloc_cid(ctrl);
    cmd->cdw0 = (cmd->cdw0 & 0xFFFF0000) | cid;

    uint16_t tail = ctrl->io_sq_head;
    memcpy(&ctrl->io_sq[tail], cmd, sizeof(NVMe_SUBMISSION_QUEUE_ENTRY));
    tail = (tail + 1) % (ctrl->queue_size + 1);
    ctrl->io_sq_head = tail;

    nvme_mmio_write32(ctrl, NVMe_REG_CSTS + 4, ctrl->io_sq_head);

    for (int i = 0; i < 1000000; i++) {
        uint16_t status = ctrl->io_cq[ctrl->io_cq_tail].status;
        if ((status & 1) == ctrl->io_phase) {
            memcpy(completion, &ctrl->io_cq[ctrl->io_cq_tail], sizeof(NVMe_COMPLETION_QUEUE_ENTRY));
            ctrl->io_cq_tail = (ctrl->io_cq_tail + 1) % (ctrl->queue_size + 1);
            if (ctrl->io_cq_tail == 0)
                ctrl->io_phase ^= 1;
            nvme_mmio_write32(ctrl, NVMe_REG_CSTS, ctrl->io_cq_tail);
            return NB_STATUS_SUCCESS;
        }
    }

    NB_LOG_ERROR(kernel, "NVMe", "nnvme", "I/O command timed out");
    return NB_STATUS_ERROR;
}

static NB_STATUS nnvme_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVMe_CONTROLLER *ctrl = (NVMe_CONTROLLER *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&ctrl->lock);

    uint64_t lba = request->offset / ctrl->sector_size;
    uint32_t count = request->buffer_length / ctrl->sector_size;
    if (count == 0) count = 1;

    uint32_t buf_phys = 0;

    NVMe_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = (NVMe_CMD_READ << 0);
    cmd.nsid = 1;
    cmd.prp1 = buf_phys;
    if (request->buffer_length > NVMe_PRP_PAGE_SIZE) {
        uint32_t offset = (request->offset & (NVMe_PRP_PAGE_SIZE - 1));
        uint32_t remaining = NVMe_PRP_PAGE_SIZE - offset;
        if (request->buffer_length > remaining)
            cmd.prp2 = buf_phys + remaining;
    }
    cmd.cdw10 = (uint32_t)(lba & 0xFFFFFFFF);
    cmd.cdw11 = (uint32_t)(lba >> 32);
    cmd.cdw12 = count - 1;

    NVMe_COMPLETION_QUEUE_ENTRY comp;
    NB_STATUS status = nvme_submit_io_command(ctrl, kernel, &cmd, &comp);

    nb_lock_release(&ctrl->lock);

    if (status == NB_STATUS_SUCCESS) {
        uint16_t sc = (comp.status >> 1) & 0xFF;
        if (sc != 0) {
            NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Read command failed");
            request->status = NB_STATUS_ERROR;
        } else {
            request->status = NB_STATUS_SUCCESS;
            request->bytes_transferred = request->buffer_length;
        }
    } else {
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nnvme_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVMe_CONTROLLER *ctrl = (NVMe_CONTROLLER *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&ctrl->lock);

    uint64_t lba = request->offset / ctrl->sector_size;
    uint32_t count = request->buffer_length / ctrl->sector_size;
    if (count == 0) count = 1;

    uint32_t buf_phys = 0;

    NVMe_SUBMISSION_QUEUE_ENTRY cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = (NVMe_CMD_WRITE << 0);
    cmd.nsid = 1;
    cmd.prp1 = buf_phys;
    if (request->buffer_length > NVMe_PRP_PAGE_SIZE) {
        uint32_t offset = (request->offset & (NVMe_PRP_PAGE_SIZE - 1));
        uint32_t remaining = NVMe_PRP_PAGE_SIZE - offset;
        if (request->buffer_length > remaining)
            cmd.prp2 = buf_phys + remaining;
    }
    cmd.cdw10 = (uint32_t)(lba & 0xFFFFFFFF);
    cmd.cdw11 = (uint32_t)(lba >> 32);
    cmd.cdw12 = count - 1;

    NVMe_COMPLETION_QUEUE_ENTRY comp;
    NB_STATUS status = nvme_submit_io_command(ctrl, kernel, &cmd, &comp);

    nb_lock_release(&ctrl->lock);

    if (status == NB_STATUS_SUCCESS) {
        uint16_t sc = (comp.status >> 1) & 0xFF;
        if (sc != 0) {
            NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Write command failed");
            request->status = NB_STATUS_ERROR;
        } else {
            request->status = NB_STATUS_SUCCESS;
            request->bytes_transferred = request->buffer_length;
        }
    } else {
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nnvme_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVMe_CONTROLLER *ctrl = (NVMe_CONTROLLER *)device->device_extension;

    nb_lock_acquire(&ctrl->lock);
    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = 0;
    nb_lock_release(&ctrl->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nnvme_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVMe_CONTROLLER *ctrl = (NVMe_CONTROLLER *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        nb_lock_init(&ctrl->lock);
        ctrl->next_cid = 1;
        ctrl->admin_phase = 1;
        ctrl->io_phase = 1;
        ctrl->admin_sq_head = 0;
        ctrl->admin_cq_tail = 0;
        ctrl->io_sq_head = 0;
        ctrl->io_cq_tail = 0;

        uint32_t cap_lo = nvme_mmio_read32(ctrl, NVMe_REG_CAP);
        uint32_t cap_hi = nvme_mmio_read32(ctrl, NVMe_REG_CAP + 4);
        uint64_t cap = ((uint64_t)cap_hi << 32) | cap_lo;

        ctrl->doorbell_stride = 1;
        uint32_t dstrd = (cap >> 32) & 0xF;
        for (uint32_t i = 0; i < dstrd; i++)
            ctrl->doorbell_stride *= 2;
        ctrl->doorbell_stride /= 4;

        ctrl->max_queue_entries = (uint32_t)(cap & 0xFFFF);
        ctrl->queue_size = NVMe_IO_QUEUE_SIZE;

        ctrl->admin_sq = kernel->alloc_zero_pool(
            (NVMe_ADMIN_QUEUE_SIZE + 1) * sizeof(NVMe_SUBMISSION_QUEUE_ENTRY));
        ctrl->admin_cq = kernel->alloc_zero_pool(
            (NVMe_ADMIN_QUEUE_SIZE + 1) * sizeof(NVMe_COMPLETION_QUEUE_ENTRY));
        ctrl->io_sq = kernel->alloc_zero_pool(
            (NVMe_IO_QUEUE_SIZE + 1) * sizeof(NVMe_SUBMISSION_QUEUE_ENTRY));
        ctrl->io_cq = kernel->alloc_zero_pool(
            (NVMe_IO_QUEUE_SIZE + 1) * sizeof(NVMe_COMPLETION_QUEUE_ENTRY));

        if (!ctrl->admin_sq || !ctrl->admin_cq || !ctrl->io_sq || !ctrl->io_cq) {
            NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Failed to allocate queues");
            return NB_STATUS_ERROR;
        }

        uint32_t cc = nvme_mmio_read32(ctrl, NVMe_REG_CC);
        cc |= NVMe_CC_EN | NVMe_CC_CSS_NVM;
        cc &= ~(0xF << NVMe_CC_IOQES_SHFT);
        cc |= (4 << NVMe_CC_IOQES_SHFT);
        cc &= ~(0xF << NVMe_CC_ADMINQES_SHFT);
        cc |= (4 << NVMe_CC_ADMINQES_SHFT);
        nvme_mmio_write32(ctrl, NVMe_REG_CC, cc);

        for (int i = 0; i < 100000; i++) {
            if (nvme_mmio_read32(ctrl, NVMe_REG_CSTS) & NVMe_CSTS_RDY)
                break;
        }

        if (!(nvme_mmio_read32(ctrl, NVMe_REG_CSTS) & NVMe_CSTS_RDY)) {
            NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Controller not ready");
            return NB_STATUS_ERROR;
        }

        uint32_t aqa = ((NVMe_ADMIN_QUEUE_SIZE - 1) & NVMe_AQA_AQS_MASK) |
                       (((NVMe_ADMIN_QUEUE_SIZE - 1) & NVMe_AQA_AQS_MASK) << 16);
        nvme_mmio_write32(ctrl, NVMe_REG_AQA, aqa);

        ctrl->admin_sq_phys = 0;
        ctrl->admin_cq_phys = 0;

        nvme_mmio_write32(ctrl, NVMe_REG_ASQ, ctrl->admin_sq_phys);
        nvme_mmio_write32(ctrl, NVMe_REG_ACQ, ctrl->admin_cq_phys);

        void *identify_buf = kernel->alloc_zero_pool(4096);
        if (identify_buf) {
            NB_STATUS id_status = nvme_send_identify(ctrl, kernel, identify_buf);
            if (id_status == NB_STATUS_SUCCESS) {
                uint32_t *ns_data = (uint32_t *)identify_buf;
                ctrl->total_sectors = ((uint64_t)ns_data[2] << 32) | ns_data[0];
                ctrl->sector_size = ns_data[4];
                if (ctrl->sector_size == 0)
                    ctrl->sector_size = 512;
            }
            kernel->free_pool(identify_buf);
        }

        ctrl->io_sq_phys = 0;
        ctrl->io_cq_phys = 0;

        NB_STATUS io_status = nvme_create_io_queues(ctrl, kernel);
        if (io_status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "NVMe", "nnvme", "Failed to create I/O queues");
            return NB_STATUS_ERROR;
        }

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nnvme_disk", sizeof(NVMe_CONTROLLER));
        if (child_device) {
            NVMe_CONTROLLER *child_ctrl = (NVMe_CONTROLLER *)child_device->device_extension;
            memcpy(child_ctrl, ctrl, sizeof(NVMe_CONTROLLER));
        }

        NB_LOG_INFO(kernel, "NVMe", "nnvme", "Controller initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        if (ctrl->io_sq) kernel->free_pool(ctrl->io_sq);
        if (ctrl->io_cq) kernel->free_pool(ctrl->io_cq);
        if (ctrl->admin_sq) kernel->free_pool(ctrl->admin_sq);
        if (ctrl->admin_cq) kernel->free_pool(ctrl->admin_cq);

        uint32_t cc = nvme_mmio_read32(ctrl, NVMe_REG_CC);
        cc &= ~NVMe_CC_EN;
        nvme_mmio_write32(ctrl, NVMe_REG_CC, cc);

        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nnvme_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nnvme_read,
    .write = nnvme_write,
    .device_control = nnvme_device_control,
    .internal_device_control = NULL,
    .pnp = nnvme_pnp,
    .power = NULL
};

void nnvme_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nnvme", kernel, sizeof(NVMe_CONTROLLER));
    if (driver) {
        nb_driver_register(driver, &nnvme_dispatch);
        NB_LOG_INFO(kernel, "NVMe", "nnvme", "Driver registered");
    }
}
