#include "nstorage/nstorage.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static NB_STATUS nstorage_read_sectors(NSTORAGE_DEVICE_EXT *ext, NSTORAGE_SECTOR_IO *io) {
    if (!io || io->disk_number >= ext->disk_count) return NB_STATUS_INVALID_PARAMETER;
    NSTORAGE_DISK_INFO *disk = &ext->disks[io->disk_number];
    if (!disk->online) return NB_STATUS_DEVICE_ERROR;
    if (io->lba + io->count > disk->total_sectors) return NB_STATUS_INVALID_PARAMETER;

    if (ext->kernel && ext->kernel->read_sectors) {
        NB_STATUS st = ext->kernel->read_sectors(io->lba, io->count, io->buffer);
        if (st == NB_STATUS_SUCCESS) {
            ext->stats.reads_completed++;
            ext->stats.read_sectors_total += io->count;
            ext->stats.read_bytes_total += (uint64_t)io->count * disk->sector_size;
        } else {
            ext->stats.read_errors++;
        }
        return st;
    }
    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS nstorage_write_sectors(NSTORAGE_DEVICE_EXT *ext, NSTORAGE_SECTOR_IO *io) {
    if (!io || io->disk_number >= ext->disk_count) return NB_STATUS_INVALID_PARAMETER;
    NSTORAGE_DISK_INFO *disk = &ext->disks[io->disk_number];
    if (!disk->online) return NB_STATUS_DEVICE_ERROR;
    if (disk->write_protect) return NB_STATUS_ACCESS_DENIED;
    if (io->lba + io->count > disk->total_sectors) return NB_STATUS_INVALID_PARAMETER;

    if (ext->kernel && ext->kernel->write_sectors) {
        NB_STATUS st = ext->kernel->write_sectors(io->lba, io->count, io->buffer);
        if (st == NB_STATUS_SUCCESS) {
            ext->stats.writes_completed++;
            ext->stats.write_sectors_total += io->count;
            ext->stats.write_bytes_total += (uint64_t)io->count * disk->sector_size;
        } else {
            ext->stats.write_errors++;
        }
        return st;
    }
    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS nstorage_scan_disks(NSTORAGE_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);
    ext->disk_count = 0;

    if (!ext->kernel) {
        nb_lock_release(&ext->lock);
        return NB_STATUS_DEVICE_ERROR;
    }

    uint32_t ss = ext->kernel->sector_size ? ext->kernel->sector_size : NSTORAGE_SECTOR_SIZE;
    uint64_t max_lba = 0;

    if (ext->kernel->read_sectors) {
        void *id_buf = ext->kernel->alloc_zero_pool ? ext->kernel->alloc_zero_pool(512) : NULL;
        if (id_buf) {
            NB_STATUS st = ext->kernel->read_sectors(0, 1, id_buf);
            if (st == NB_STATUS_SUCCESS) {
                max_lba = ext->kernel->partition_lba ? ext->kernel->partition_lba : 2048 * 1024 * 2;
            }
            ext->kernel->free_pool(id_buf);
        }
    }

    if (max_lba == 0) max_lba = 2048 * 1024 * 2;

    NSTORAGE_DISK_INFO *disk = &ext->disks[0];
    memset(disk, 0, sizeof(*disk));
    disk->disk_number = 0;
    disk->disk_type = NSTORAGE_DISK_TYPE_FIXED;
    disk->sector_size = ss;
    disk->total_sectors = max_lba;
    disk->capacity_bytes = max_lba * ss;
    disk->heads = 16;
    disk->sectors_per_track = 63;
    disk->cylinders = (uint32_t)(max_lba / (disk->heads * disk->sectors_per_track));
    disk->removable = 0;
    disk->write_protect = 0;
    disk->online = 1;
    disk->queue_depth = 32;
    nb_strncpy(disk->vendor_id, "NEB-NST", 8);
    nb_strncpy(disk->product_id, "Virtual Disk", 16);
    nb_strncpy(disk->revision, "1.00", 4);
    ext->disk_count = 1;

    ext->stats = (NSTORAGE_IO_STATS){0};

    nb_lock_release(&ext->lock);
    NB_LOG_INFO(ext->kernel, "nstorage", "scan", "Disk scan complete: 1 disk found");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorage_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS nstorage_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS nstorage_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS nstorage_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nstorage_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORAGE_DEVICE_EXT *ext = (NSTORAGE_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NSTORAGE_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "nstorage", "start", "Storage driver started");
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_STOP: {
        ext->initialized = 0;
        NB_LOG_INFO(ext->kernel, "nstorage", "stop", "Storage driver stopped");
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_GET_DISK_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORAGE_DISK_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t idx = *(uint32_t *)req->buffer;
        if (idx >= ext->disk_count) return NB_STATUS_INVALID_PARAMETER;
        memcpy(req->buffer, &ext->disks[idx], sizeof(NSTORAGE_DISK_INFO));
        req->bytes_transferred = sizeof(NSTORAGE_DISK_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_READ_SECTORS: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORAGE_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return nstorage_read_sectors(ext, (NSTORAGE_SECTOR_IO *)req->buffer);
    }
    case NSTORAGE_IOCTL_WRITE_SECTORS: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORAGE_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return nstorage_write_sectors(ext, (NSTORAGE_SECTOR_IO *)req->buffer);
    }
    case NSTORAGE_IOCTL_FLUSH_CACHE: {
        ext->stats.flush_count++;
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_SCAN_DISKS: {
        return nstorage_scan_disks(ext);
    }
    case NSTORAGE_IOCTL_GET_IO_STATS: {
        if (!req->buffer || req->buffer_length < sizeof(NSTORAGE_IO_STATS))
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(req->buffer, &ext->stats, sizeof(NSTORAGE_IO_STATS));
        req->bytes_transferred = sizeof(NSTORAGE_IO_STATS);
        return NB_STATUS_SUCCESS;
    }
    case NSTORAGE_IOCTL_SEND_COMMAND: {
        if (!req->buffer) return NB_STATUS_INVALID_PARAMETER;
        return NB_STATUS_NOT_SUPPORTED;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nstorage_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORAGE_DEVICE_EXT *ext = (NSTORAGE_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;

    NSTORAGE_SECTOR_IO io;
    memset(&io, 0, sizeof(io));
    io.disk_number = 0;
    io.lba = req->offset / NSTORAGE_SECTOR_SIZE;
    io.count = req->buffer_length / NSTORAGE_SECTOR_SIZE;
    io.buffer = req->buffer;
    io.buffer_length = req->buffer_length;

    NB_STATUS st = nstorage_read_sectors(ext, &io);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = req->buffer_length;
    return st;
}

static NB_STATUS nstorage_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NSTORAGE_DEVICE_EXT *ext = (NSTORAGE_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;

    NSTORAGE_SECTOR_IO io;
    memset(&io, 0, sizeof(io));
    io.disk_number = 0;
    io.lba = req->offset / NSTORAGE_SECTOR_SIZE;
    io.count = req->buffer_length / NSTORAGE_SECTOR_SIZE;
    io.buffer = req->buffer;
    io.buffer_length = req->buffer_length;

    NB_STATUS st = nstorage_write_sectors(ext, &io);
    if (st == NB_STATUS_SUCCESS)
        req->bytes_transferred = req->buffer_length;
    return st;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nstorage_drv_create;
    dt.close = nstorage_drv_close;
    dt.pnp = nstorage_drv_pnp;
    dt.power = nstorage_drv_power;
    dt.device_control = nstorage_drv_devctl;
    dt.read = nstorage_drv_read;
    dt.write = nstorage_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nstorage0", sizeof(NSTORAGE_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NSTORAGE_DEVICE_EXT *ext = (NSTORAGE_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    nstorage_scan_disks(ext);

    NB_LOG_INFO(kernel, "nstorage", "entry", "Storage unified I/O driver initialized");
    return NB_STATUS_SUCCESS;
}
