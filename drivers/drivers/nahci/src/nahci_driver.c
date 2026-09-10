#include "nahci/nahci.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static inline void ahci_mmio_write32(NAHCI_DEVICE_EXT *ext, uint32_t off, uint32_t val) {
    if (ext->hba_virt && ext->kernel && ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)ext->hba_virt + off, val);
}
static inline uint32_t ahci_mmio_read32(NAHCI_DEVICE_EXT *ext, uint32_t off) {
    if (ext->hba_virt && ext->kernel && ext->kernel->mmio_read32)
        return ext->kernel->mmio_read32((uint8_t *)ext->hba_virt + off);
    return 0;
}

static void ahci_port_stop(NAHCI_DEVICE_EXT *ext, uint8_t port) {
    volatile uint32_t *pmem = ext->ports[port].virt_addr;
    if (!pmem) return;
    uint32_t cmd = 0;
    if (ext->kernel->mmio_read32)
        cmd = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCMD);
    cmd &= ~NAHCI_PxCMD_ST;
    if (ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)pmem + NAHCI_PxCMD, cmd);
    uint32_t wait = 0;
    while (wait < 100000) {
        if (ext->kernel->mmio_read32)
            cmd = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCMD);
        if (!(cmd & NAHCI_PxCMD_CR)) break;
        wait++;
    }
}

static NB_STATUS ahci_port_start(NAHCI_DEVICE_EXT *ext, uint8_t port) {
    volatile uint32_t *pmem = ext->ports[port].virt_addr;
    if (!pmem) return NB_STATUS_DEVICE_ERROR;
    uint32_t cmd = 0;
    if (ext->kernel->mmio_read32)
        cmd = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCMD);
    cmd |= NAHCI_PxCMD_FRE;
    if (ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)pmem + NAHCI_PxCMD, cmd);
    cmd |= NAHCI_PxCMD_ST;
    if (ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)pmem + NAHCI_PxCMD, cmd);
    uint32_t wait = 0;
    while (wait < 100000) {
        if (ext->kernel->mmio_read32)
            cmd = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCMD);
        if (cmd & NAHCI_PxCMD_FR) break;
        wait++;
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_port_init(NAHCI_DEVICE_EXT *ext, uint8_t port) {
    NAHCI_PORT *p = &ext->ports[port];
    if (!ext->kernel->alloc_zero_pool) return NB_STATUS_INSUFFICIENT_RESOURCES;
    p->cmd_list = (NAHCI_CMD_HEADER *)ext->kernel->alloc_zero_pool(NAHCI_CMD_LIST_SIZE * 32);
    if (!p->cmd_list) return NB_STATUS_INSUFFICIENT_RESOURCES;
    p->cmd_list_phys = (uint64_t)(uintptr_t)p->cmd_list;
    p->fis_recv = ext->kernel->alloc_zero_pool(256);
    if (!p->fis_recv) return NB_STATUS_INSUFFICIENT_RESOURCES;
    p->fis_recv_phys = (uint64_t)(uintptr_t)p->fis_recv;
    for (int i = 0; i < NAHCI_CMD_LIST_SIZE; i++) {
        p->cmd_tables[i] = (NAHCI_CMD_TABLE *)ext->kernel->alloc_zero_pool(256);
        if (!p->cmd_tables[i]) return NB_STATUS_INSUFFICIENT_RESOURCES;
        p->cmd_tables_phys[i] = (uint64_t)(uintptr_t)p->cmd_tables[i];
        p->cmd_list[i].base_lo = (uint32_t)p->cmd_tables_phys[i];
        p->cmd_list[i].base_hi = (uint32_t)(p->cmd_tables_phys[i] >> 32);
    }
    volatile uint32_t *pmem = p->virt_addr;
    if (ext->kernel->mmio_write32) {
        ext->kernel->mmio_write32((uint8_t *)pmem + 0x00, (uint32_t)p->cmd_list_phys);
        ext->kernel->mmio_write32((uint8_t *)pmem + 0x04, (uint32_t)(p->cmd_list_phys >> 32));
        ext->kernel->mmio_write32((uint8_t *)pmem + 0x08, (uint32_t)p->fis_recv_phys);
        ext->kernel->mmio_write32((uint8_t *)pmem + 0x0C, (uint32_t)(p->fis_recv_phys >> 32));
    }
    if (ext->kernel->mmio_read32) {
        uint32_t ssts = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxSSTS);
        uint32_t det = ssts & NAHCI_PxSSTS_DET_MASK;
        if (det == NAHCI_PxSSTS_DET_PRESENT) {
            uint32_t sig = 0;
            sig = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxSIG);
            uint32_t sig_class = (sig >> 24) & 0xFF;
            if (sig_class == 0x00) {
                p->sector_size = 512;
                p->active = 1;
            }
        }
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_identify(NAHCI_DEVICE_EXT *ext, uint8_t port) {
    NAHCI_PORT *p = &ext->ports[port];
    if (!p->active || !p->cmd_list || !p->cmd_tables[0]) return NB_STATUS_DEVICE_ERROR;
    void *buf = NULL;
    if (ext->kernel->alloc_zero_pool)
        buf = ext->kernel->alloc_zero_pool(512);
    if (!buf) return NB_STATUS_INSUFFICIENT_RESOURCES;
    uint8_t slot = 0;
    NAHCI_CMD_HEADER *hdr = &p->cmd_list[slot];
    hdr->opts = (512 - 1) | (4 << 16) | (1u << 30);
    NAHCI_PRD *prd = (NAHCI_PRD *)((uint8_t *)p->cmd_tables[slot] + 128);
    prd->addr_lo = (uint32_t)(uintptr_t)buf;
    prd->addr_hi = (uint32_t)((uint64_t)(uintptr_t)buf >> 32);
    prd->opts = 512 - 1;
    NAHCI_CMD_TABLE *tbl = p->cmd_tables[slot];
    memset(tbl, 0, 256);
    NAHCI_FIS_REG_H2D *fis = (NAHCI_FIS_REG_H2D *)tbl->cfis;
    fis->fis_type = NAHCI_FIS_TYPE_REG_H2D;
    fis->command = NAHCI_CMD_IDENTIFY;
    fis->device = 0;
    fis->lba_low = 0;
    fis->lba_mid = 0;
    fis->lba_high = 0;
    fis->sector_count_l = 1;
    volatile uint32_t *pmem = p->virt_addr;
    if (ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)pmem + NAHCI_PxCI, 1u << slot);
    uint32_t wait = 0;
    while (wait < 1000000) {
        uint32_t ci = 0;
        if (ext->kernel->mmio_read32)
            ci = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCI);
        if (!(ci & (1u << slot))) break;
        wait++;
    }
    uint16_t *id = (uint16_t *)buf;
    if (p->sector_size == 0) {
        uint32_t sec = id[94] & 0xFFFF;
        if (sec && (sec & (sec - 1)) == 0) p->sector_size = sec;
        else p->sector_size = 512;
    }
    uint64_t sectors = 0;
    sectors = ((uint64_t)(id[101] & 0xFFFF) << 32) | (id[100] & 0xFFFF);
    if (sectors == 0 || sectors == 0xFFFFFFFFFFFFULL)
        sectors = ((uint64_t)(id[83] & 0x3FFF) << 32) | (id[60] & 0xFFFF);
    p->max_lba = sectors;
    memcpy(p->info.serial, &id[10], 20);
    memcpy(p->info.model, &id[27], 40);
    memcpy(p->info.firmware, &id[23], 8);
    p->info.sector_size = p->sector_size;
    p->info.max_lba = p->max_lba;
    p->info.port_num = port;
    p->info.active = 1;
    if (ext->kernel->free_pool) ext->kernel->free_pool(buf);
    ext->commands_completed++;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_io_dma(NAHCI_DEVICE_EXT *ext, uint8_t port, uint8_t cmd,
                               uint64_t lba, uint32_t count, void *buffer) {
    NAHCI_PORT *p = &ext->ports[port];
    if (!p->active || !p->cmd_list || !p->cmd_tables[0]) return NB_STATUS_DEVICE_ERROR;
    uint32_t buf_size = count * p->sector_size;
    uint8_t slot = 0;
    NAHCI_CMD_HEADER *hdr = &p->cmd_list[slot];
    hdr->opts = (buf_size - 1) | (5u << 16) | (1u << 30);
    NAHCI_PRD *prd = (NAHCI_PRD *)((uint8_t *)p->cmd_tables[slot] + 128);
    prd->addr_lo = (uint32_t)(uintptr_t)buffer;
    prd->addr_hi = (uint32_t)((uint64_t)(uintptr_t)buffer >> 32);
    prd->opts = buf_size - 1;
    NAHCI_CMD_TABLE *tbl = p->cmd_tables[slot];
    memset(tbl, 0, 256);
    NAHCI_FIS_REG_H2D *fis = (NAHCI_FIS_REG_H2D *)tbl->cfis;
    fis->fis_type = NAHCI_FIS_TYPE_REG_H2D;
    fis->command = cmd;
    fis->device = (1u << 6);
    fis->lba_low = (uint8_t)(lba & 0xFF);
    fis->lba_mid = (uint8_t)((lba >> 8) & 0xFF);
    fis->lba_high = (uint8_t)((lba >> 16) & 0xFF);
    fis->lba_low_exp = (uint8_t)((lba >> 24) & 0xFF);
    fis->lba_mid_exp = (uint8_t)((lba >> 32) & 0xFF);
    fis->lba_high_exp = (uint8_t)((lba >> 40) & 0xFF);
    fis->sector_count_l = (uint8_t)(count & 0xFF);
    fis->sector_count_h = (uint8_t)((count >> 8) & 0xFF);
    volatile uint32_t *pmem = p->virt_addr;
    ext->commands_sent++;
    if (ext->kernel->mmio_write32)
        ext->kernel->mmio_write32((uint8_t *)pmem + NAHCI_PxCI, 1u << slot);
    uint32_t wait = 0;
    while (wait < 10000000) {
        uint32_t ci = 0;
        if (ext->kernel->mmio_read32)
            ci = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxCI);
        if (!(ci & (1u << slot))) break;
        wait++;
    }
    if (wait >= 10000000) { ext->commands_failed++; return NB_STATUS_IO_TIMEOUT; }
    if (ext->kernel->mmio_read32) {
        uint32_t is = ext->kernel->mmio_read32((uint8_t *)pmem + NAHCI_PxIS);
        if (is & 1) { ext->commands_failed++; return NB_STATUS_DEVICE_ERROR; }
    }
    ext->commands_completed++;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_init_controller(NAHCI_DEVICE_EXT *ext) {
    if (!ext->hba_virt) return NB_STATUS_DEVICE_ERROR;
    ahci_mmio_write32(ext, NAHCI_GHC, NAHCI_GHC_HR);
    uint32_t wait = 0;
    while (wait < 100000) {
        uint32_t ghc = ahci_mmio_read32(ext, NAHCI_GHC);
        if (!(ghc & NAHCI_GHC_HR)) break;
        wait++;
    }
    ext->cap = ahci_mmio_read32(ext, NAHCI_CAP);
    ext->version = ahci_mmio_read32(ext, NAHCI_VER);
    uint32_t pi = ahci_mmio_read32(ext, NAHCI_PI);
    ext->port_count = 0;
    for (int i = 0; i < 32; i++) {
        if (!(pi & (1u << i))) continue;
        ext->ports[i].virt_addr = (volatile uint32_t *)(uintptr_t)((uint8_t *)ext->hba_virt + 0x100 + i * 0x80);
        ext->ports[i].port_num = i;
        ext->port_count++;
    }
    ahci_mmio_write32(ext, NAHCI_GHC, NAHCI_GHC_AHCIEN | NAHCI_GHC_IE);
    for (uint32_t i = 0; i < ext->port_count; i++) {
        uint8_t pn = ext->ports[i].port_num;
        ahci_port_init(ext, pn);
        ahci_port_start(ext, pn);
        if (ext->ports[pn].active)
            ahci_identify(ext, pn);
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS ahci_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS ahci_drv_pnp(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NAHCI_DEVICE_EXT *ext = (NAHCI_DEVICE_EXT *)dev->device_extension;
    if (!ext) return NB_STATUS_INVALID_PARAMETER;
    if (req->minor_function == NB_POWER_MN_SET_POWER_STATE) {
        NB_POWER_STATE *state = (NB_POWER_STATE *)req->buffer;
        if (state && *state == NB_POWER_D3 && ext->running) {
            for (uint32_t i = 0; i < ext->port_count; i++)
                ahci_port_stop(ext, ext->ports[i].port_num);
            ext->running = 0;
        }
        if (state) dev->power_state = *state;
    }
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ahci_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NAHCI_DEVICE_EXT *ext = (NAHCI_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    switch (req->io_control_code) {
    case NAHCI_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(NAHCI_CONTROLLER_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NAHCI_CONTROLLER_INFO *info = (NAHCI_CONTROLLER_INFO *)req->buffer;
        info->capacity_sectors = 0;
        info->sector_size = 512;
        info->port_count = ext->port_count;
        info->ahci_version = ext->version;
        for (uint32_t i = 0; i < ext->port_count; i++) {
            uint8_t pn = ext->ports[i].port_num;
            if (ext->ports[pn].active)
                info->capacity_sectors += (uint32_t)ext->ports[pn].max_lba;
        }
        req->bytes_transferred = sizeof(NAHCI_CONTROLLER_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NAHCI_IOCTL_START: {
        NB_STATUS st = ahci_init_controller(ext);
        if (st == NB_STATUS_SUCCESS) ext->running = 1;
        return st;
    }
    case NAHCI_IOCTL_STOP: {
        for (uint32_t i = 0; i < ext->port_count; i++)
            ahci_port_stop(ext, ext->ports[i].port_num);
        ext->running = 0;
        return NB_STATUS_SUCCESS;
    }
    case NAHCI_IOCTL_IDENTIFY: {
        if (!req->buffer || req->buffer_length < sizeof(NAHCI_PORT_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint8_t port = 0;
        for (uint32_t i = 0; i < ext->port_count; i++) {
            if (ext->ports[ext->ports[i].port_num].active) {
                port = ext->ports[i].port_num;
                break;
            }
        }
        memcpy(req->buffer, &ext->ports[port].info, sizeof(NAHCI_PORT_INFO));
        req->bytes_transferred = sizeof(NAHCI_PORT_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NAHCI_IOCTL_READ: {
        if (!req->buffer || req->buffer_length < sizeof(NAHCI_IO_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NAHCI_IO_INPUT *io = (NAHCI_IO_INPUT *)req->buffer;
        return ahci_io_dma(ext, io->port, NAHCI_CMD_READ_DMA_EXT, io->lba, io->count, io->buffer);
    }
    case NAHCI_IOCTL_WRITE: {
        if (!req->buffer || req->buffer_length < sizeof(NAHCI_IO_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NAHCI_IO_INPUT *io = (NAHCI_IO_INPUT *)req->buffer;
        return ahci_io_dma(ext, io->port, NAHCI_CMD_WRITE_DMA_EXT, io->lba, io->count, io->buffer);
    }
    case NAHCI_IOCTL_FLUSH: {
        for (uint32_t i = 0; i < ext->port_count; i++) {
            uint8_t pn = ext->ports[i].port_num;
            if (ext->ports[pn].active) {
                NB_STATUS st = ahci_io_dma(ext, pn, NAHCI_CMD_CACHE_FLUSH, 0, 0, NULL);
                if (st != NB_STATUS_SUCCESS) return st;
            }
        }
        return NB_STATUS_SUCCESS;
    }
    case NAHCI_IOCTL_GET_PORT_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NAHCI_PORT_INFO) * NAHCI_MAX_PORTS)
            return NB_STATUS_BUFFER_TOO_SMALL;
        for (uint32_t i = 0; i < ext->port_count; i++) {
            uint8_t pn = ext->ports[i].port_num;
            memcpy((char *)req->buffer + i * sizeof(NAHCI_PORT_INFO),
                   &ext->ports[pn].info, sizeof(NAHCI_PORT_INFO));
        }
        req->bytes_transferred = sizeof(NAHCI_PORT_INFO) * ext->port_count;
        return NB_STATUS_SUCCESS;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS ahci_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NAHCI_DEVICE_EXT *ext = (NAHCI_DEVICE_EXT *)dev->device_extension;
    if (!ext || !ext->running) return NB_STATUS_DEVICE_ERROR;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;
    uint8_t port = 0;
    for (uint32_t i = 0; i < ext->port_count; i++) {
        if (ext->ports[ext->ports[i].port_num].active) {
            port = ext->ports[i].port_num;
            break;
        }
    }
    uint32_t bs = ext->ports[port].sector_size;
    if (bs == 0) bs = 512;
    uint64_t lba = req->offset / bs;
    uint32_t count = (req->buffer_length + bs - 1) / bs;
    NB_STATUS st = ahci_io_dma(ext, port, NAHCI_CMD_READ_DMA_EXT, lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS) req->bytes_transferred = req->buffer_length;
    return st;
}

static NB_STATUS ahci_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NAHCI_DEVICE_EXT *ext = (NAHCI_DEVICE_EXT *)dev->device_extension;
    if (!ext || !ext->running) return NB_STATUS_DEVICE_ERROR;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;
    uint8_t port = 0;
    for (uint32_t i = 0; i < ext->port_count; i++) {
        if (ext->ports[ext->ports[i].port_num].active) {
            port = ext->ports[i].port_num;
            break;
        }
    }
    uint32_t bs = ext->ports[port].sector_size;
    if (bs == 0) bs = 512;
    uint64_t lba = req->offset / bs;
    uint32_t count = (req->buffer_length + bs - 1) / bs;
    NB_STATUS st = ahci_io_dma(ext, port, NAHCI_CMD_WRITE_DMA_EXT, lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS) req->bytes_transferred = req->buffer_length;
    return st;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;
    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = ahci_drv_create;
    dt.close = ahci_drv_close;
    dt.pnp = ahci_drv_pnp;
    dt.power = ahci_drv_power;
    dt.device_control = ahci_drv_devctl;
    dt.read = ahci_drv_read;
    dt.write = ahci_drv_write;
    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;
    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nahci0", sizeof(NAHCI_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;
    NAHCI_DEVICE_EXT *ext = (NAHCI_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);
    if (kernel->alloc_zero_pool) {
        ext->hba_virt = kernel->alloc_zero_pool(0x1100);
        if (ext->hba_virt) ext->hba_phys = (uint64_t)(uintptr_t)ext->hba_virt;
    }
    ext->initialized = 1;
    NB_LOG_INFO(kernel, "nahci", "entry", "AHCI driver initialized");
    return NB_STATUS_SUCCESS;
}
