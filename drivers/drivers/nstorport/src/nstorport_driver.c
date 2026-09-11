#include "nstorport/nstorport.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static uint32_t nstorport_alloc_tag(NSTORPORT_DEVICE_EXT *ext) {
    uint32_t tag = ext->next_tag;
    ext->next_tag = (ext->next_tag + 1) & 0x0FFFFFFF;
    return tag | NSTORPORT_TAG_SIGNATURE;
}

static NSTORPORT_SRB *nstorport_alloc_srb(NSTORPORT_DEVICE_EXT *ext) {
    if (ext->kernel && ext->kernel->alloc_zero_pool) {
        NSTORPORT_SRB *srb = (NSTORPORT_SRB *)ext->kernel->alloc_zero_pool(sizeof(NSTORPORT_SRB));
        if (srb) {
            srb->tag = nstorport_alloc_tag(ext);
            srb->status = NSTORPORT_SRB_SUCCESS;
        }
        return srb;
    }
    return NULL;
}

static void nstorport_free_srb(NSTORPORT_DEVICE_EXT *ext, NSTORPORT_SRB *srb) {
    if (srb && ext->kernel && ext->kernel->free_pool)
        ext->kernel->free_pool(srb);
}

static NB_STATUS nstorport_scan_bus(NSTORPORT_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);
    ext->port_count = 0;
    ext->lun_count = 0;

    for (uint32_t p = 0; p < ext->miniport_count; p++) {
        NSTORPORT_MINIPORT *mp = &ext->miniports[p];
        if (!mp->active || !mp->device) continue;

        NSTORPORT_PORT_INFO *pi = &ext->ports[ext->port_count];
        memset(pi, 0, sizeof(*pi));
        pi->port_number = ext->port_count;
        pi->port_type = mp->port_type;
        pi->port_active = 1;
        pi->sector_size = 512;
        pi->max_lun_count = 1;
        pi->queue_depth = 32;
        pi->max_transfer_size = 128 * 1024;
        pi->max_sg_count = 16;

        if (mp->port_type == NSTORPORT_PORT_TYPE_SATA) {
            nb_strncpy(pi->vendor_id, "NEB-SATA", 8);
            nb_strncpy(pi->product_id, "SATA Controller", 16);
            nb_strncpy(pi->revision, "1.00", 4);
        } else if (mp->port_type == NSTORPORT_PORT_TYPE_NVME) {
            nb_strncpy(pi->vendor_id, "NEB-NVM", 8);
            nb_strncpy(pi->product_id, "NVMe Controller", 16);
            nb_strncpy(pi->revision, "1.00", 4);
        } else if (mp->port_type == NSTORPORT_PORT_TYPE_VIRTIO) {
            nb_strncpy(pi->vendor_id, "NEB-VIO", 8);
            nb_strncpy(pi->product_id, "VirtIO Block", 16);
            nb_strncpy(pi->revision, "1.00", 4);
        } else {
            nb_strncpy(pi->vendor_id, "NEB-GEN", 8);
            nb_strncpy(pi->product_id, "Generic Port", 16);
            nb_strncpy(pi->revision, "1.00", 4);
        }

        uint32_t luns_per_port = pi->max_lun_count;
        for (uint32_t l = 0; l < luns_per_port && ext->lun_count < NSTORPORT_MAX_LUNS; l++) {
            NSTORPORT_LUN_INFO *li = &ext->luns[ext->lun_count];
            memset(li, 0, sizeof(*li));
            li->port_number = pi->port_number;
            li->path_id = pi->port_number;
            li->target_id = l;
            li->lun = 0;
            li->sector_size = 512;
            li->max_lba = 2048 * 1024 * 2 - 1;
            li->capacity = (uint64_t)li->max_lba * li->sector_size;
            li->device_type = 0;
            li->removable = 0;
            li->write_protect = 0;
            nb_strncpy(li->vendor_id, pi->vendor_id, 8);
            nb_strncpy(li->product_id, pi->product_id, 16);
            nb_strncpy(li->revision, pi->revision, 4);
            ext->lun_count++;
        }

        pi->active_lun_count = luns_per_port;
        ext->port_count++;
    }

    ext->bus_scanned = 1;
    nb_lock_release(&ext->lock);

    NB_LOG_INFO(ext->kernel, "nstorport", "scan",
                "Bus scan complete: ports and LUNs discovered");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_execute_srb(NSTORPORT_DEVICE_EXT *ext, NSTORPORT_SRB *srb) {
    if (!srb) return NB_STATUS_INVALID_PARAMETER;
    if (!ext->bus_scanned) {
        srb->status = NSTORPORT_SRB_ERROR;
        return NB_STATUS_DEVICE_ERROR;
    }

    uint32_t port_idx = srb->path_id;
    if (port_idx >= ext->port_count) {
        srb->status = NSTORPORT_SRB_INVALID_REQUEST;
        return NB_STATUS_INVALID_PARAMETER;
    }

    NSTORPORT_MINIPORT *mp = &ext->miniports[port_idx];
    if (!mp->active || !mp->device) {
        srb->status = NSTORPORT_SRB_ERROR;
        return NB_STATUS_DEVICE_ERROR;
    }

    switch (srb->function) {
    case NSTORPORT_SRB_EXECUTE_SCSI: {
        NB_STATUS st = nb_send_sync_ioctl_to(
            ext->device, mp->device,
            (uint64_t)0x81010010,
            srb, sizeof(NSTORPORT_SRB),
            (uint32_t *)&srb->bytes_transferred);
        if (st == NB_STATUS_SUCCESS) {
            srb->status = NSTORPORT_SRB_SUCCESS;
            ext->srb_completed++;
        } else {
            srb->status = NSTORPORT_SRB_ERROR;
            ext->srb_failed++;
        }
        return st;
    }
    case NSTORPORT_SRB_IO_CONTROL: {
        NB_STATUS st = nb_send_sync_ioctl_to(
            ext->device, mp->device,
            (uint64_t)0x81010000,
            srb, sizeof(NSTORPORT_SRB),
            (uint32_t *)&srb->bytes_transferred);
        if (st == NB_STATUS_SUCCESS) {
            srb->status = NSTORPORT_SRB_SUCCESS;
            ext->srb_completed++;
        } else {
            srb->status = NSTORPORT_SRB_ERROR;
            ext->srb_failed++;
        }
        return st;
    }
    case NSTORPORT_SRB_OPEN:
    case NSTORPORT_SRB_CLOSE:
    case NSTORPORT_SRB_SHUTDOWN:
    case NSTORPORT_SRB_FLUSH:
        srb->status = NSTORPORT_SRB_SUCCESS;
        ext->srb_completed++;
        return NB_STATUS_SUCCESS;
    default:
        srb->status = NSTORPORT_SRB_INVALID_REQUEST;
        return NB_STATUS_INVALID_PARAMETER;
    }
}

static NB_STATUS nstorport_reset_bus(NSTORPORT_DEVICE_EXT *ext, uint32_t port_number) {
    if (port_number >= ext->port_count) return NB_STATUS_INVALID_PARAMETER;
    NB_LOG_INFO(ext->kernel, "nstorport", "reset",
                "Resetting storage bus");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorport_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORPORT_DEVICE_EXT *ext = (NSTORPORT_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NSTORPORT_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NSTORPORT_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "nstorport", "start",
                    "Storage port driver started");
        return NB_STATUS_SUCCESS;
    }
    case NSTORPORT_IOCTL_STOP: {
        for (uint32_t i = 0; i < ext->miniport_count; i++)
            ext->miniports[i].active = 0;
        ext->initialized = 0;
        NB_LOG_INFO(ext->kernel, "nstorport", "stop",
                    "Storage port driver stopped");
        return NB_STATUS_SUCCESS;
    }
    case NSTORPORT_IOCTL_SCAN_BUS: {
        return nstorport_scan_bus(ext);
    }
    case NSTORPORT_IOCTL_GET_PORT_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORPORT_PORT_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t idx = *(uint32_t *)req->buffer;
        if (idx >= ext->port_count) return NB_STATUS_INVALID_PARAMETER;
        memcpy(req->buffer, &ext->ports[idx], sizeof(NSTORPORT_PORT_INFO));
        req->bytes_transferred = sizeof(NSTORPORT_PORT_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NSTORPORT_IOCTL_GET_LUN_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORPORT_LUN_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t idx = *(uint32_t *)req->buffer;
        if (idx >= ext->lun_count) return NB_STATUS_INVALID_PARAMETER;
        memcpy(req->buffer, &ext->luns[idx], sizeof(NSTORPORT_LUN_INFO));
        req->bytes_transferred = sizeof(NSTORPORT_LUN_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NSTORPORT_IOCTL_ISSUE_SRB: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORPORT_SRB))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NSTORPORT_SRB *srb = (NSTORPORT_SRB *)req->buffer;
        return nstorport_execute_srb(ext, srb);
    }
    case NSTORPORT_IOCTL_RESET_BUS: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t port = *(uint32_t *)req->buffer;
        return nstorport_reset_bus(ext, port);
    }
    case NSTORPORT_IOCTL_EXECUTE_PASS: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORPORT_SRB))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NSTORPORT_SRB *srb = (NSTORPORT_SRB *)req->buffer;
        return nstorport_execute_srb(ext, srb);
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nstorport_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORPORT_DEVICE_EXT *ext = (NSTORPORT_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;

    NSTORPORT_SRB *srb = nstorport_alloc_srb(ext);
    if (!srb) return NB_STATUS_INSUFFICIENT_RESOURCES;

    srb->function = NSTORPORT_SRB_EXECUTE_SCSI;
    srb->path_id = 0;
    srb->target_id = 0;
    srb->lun = 0;
    srb->cdb[0] = 0x28;
    srb->cdb[1] = 0;
    uint32_t lba = (uint32_t)(req->offset / 512);
    uint32_t sectors = req->buffer_length / 512;
    srb->cdb[2] = (uint8_t)(lba >> 24);
    srb->cdb[3] = (uint8_t)(lba >> 16);
    srb->cdb[4] = (uint8_t)(lba >> 8);
    srb->cdb[5] = (uint8_t)(lba);
    srb->cdb[7] = (uint8_t)(sectors >> 8);
    srb->cdb[8] = (uint8_t)(sectors);
    srb->cdb_length = 10;
    srb->data_buffer = req->buffer;
    srb->data_transfer_length = req->buffer_length;

    NB_STATUS st = nstorport_execute_srb(ext, srb);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = srb->bytes_transferred;
    else
        req->bytes_transferred = 0;

    nstorport_free_srb(ext, srb);
    return st;
}

static NB_STATUS nstorport_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORPORT_DEVICE_EXT *ext = (NSTORPORT_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;

    NSTORPORT_SRB *srb = nstorport_alloc_srb(ext);
    if (!srb) return NB_STATUS_INSUFFICIENT_RESOURCES;

    srb->function = NSTORPORT_SRB_EXECUTE_SCSI;
    srb->path_id = 0;
    srb->target_id = 0;
    srb->lun = 0;
    srb->cdb[0] = 0x2A;
    srb->cdb[1] = 0;
    uint32_t lba = (uint32_t)(req->offset / 512);
    uint32_t sectors = req->buffer_length / 512;
    srb->cdb[2] = (uint8_t)(lba >> 24);
    srb->cdb[3] = (uint8_t)(lba >> 16);
    srb->cdb[4] = (uint8_t)(lba >> 8);
    srb->cdb[5] = (uint8_t)(lba);
    srb->cdb[7] = (uint8_t)(sectors >> 8);
    srb->cdb[8] = (uint8_t)(sectors);
    srb->cdb_length = 10;
    srb->data_buffer = req->buffer;
    srb->data_transfer_length = req->buffer_length;

    NB_STATUS st = nstorport_execute_srb(ext, srb);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = srb->bytes_transferred;
    else
        req->bytes_transferred = 0;

    nstorport_free_srb(ext, srb);
    return st;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nstorport_drv_create;
    dt.close = nstorport_drv_close;
    dt.pnp = nstorport_drv_pnp;
    dt.power = nstorport_drv_power;
    dt.device_control = nstorport_drv_devctl;
    dt.read = nstorport_drv_read;
    dt.write = nstorport_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nstorport0", sizeof(NSTORPORT_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NSTORPORT_DEVICE_EXT *ext = (NSTORPORT_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);
    ext->next_tag = 1;

    NB_LOG_INFO(kernel, "nstorport", "entry",
                "Storage port driver initialized");
    return NB_STATUS_SUCCESS;
}
