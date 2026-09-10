/**
 * nxfs_driver.c - NXFS Filesystem Driver Entry Point & IRP Handlers
 *
 * This is the main entry point for the NXFS filesystem driver.
 * It registers with the nbdrv framework and handles all IRP dispatch
 * routines for filesystem operations.
 */

#include "nxfs/nxfs.h"
#include <stdlib.h>
#include <string.h>


/* ================================================================
 *  Forward declarations
 * ================================================================ */

static NB_STATUS nxfs_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nxfs_drv_add_device(NB_DRIVER_OBJECT *drv, NB_DEVICE_OBJECT *dev);


/* ================================================================
 *  Dispatch table
 * ================================================================ */

static NB_DISPATCH_TABLE nxfs_dispatch = {
    .create                 = nxfs_drv_create,
    .close                  = nxfs_drv_close,
    .read                   = nxfs_drv_read,
    .write                  = nxfs_drv_write,
    .device_control         = nxfs_drv_devctl,
    .internal_device_control = NULL,
    .pnp                    = nxfs_drv_pnp,
    .power                  = nxfs_drv_power,
};


/* ================================================================
 *  Internal helpers
 * ================================================================ */

static NXFS_DRIVER_EXT *nxfs_get_ext(NB_DRIVER_OBJECT *drv) {
    return (NXFS_DRIVER_EXT *)drv->driver_extension;
}

static NXFS_DEVICE_EXT *nxfs_get_dev_ext(NB_DEVICE_OBJECT *dev) {
    return (NXFS_DEVICE_EXT *)dev->device_extension;
}

__attribute__((unused))
static uint64_t nxfs_get_time_us(NB_DRIVER_OBJECT *drv) {
    NXFS_DRIVER_EXT *ext = nxfs_get_ext(drv);
    if (ext && ext->kernel && ext->kernel->get_time_us)
        return ext->kernel->get_time_us();
    return 0;
}


/* ================================================================
 *  IRP Handlers
 * ================================================================ */

static NB_STATUS nxfs_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    NB_LOG_INFO(dev->driver->kernel, "nxfs", "create", "File open/create");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    NB_LOG_INFO(dev->driver->kernel, "nxfs", "close", "File close");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    if (!req->buffer || req->buffer_length == 0)
        return NB_STATUS_INVALID_PARAMETER;

    NXFS_DEVICE_EXT *ext = nxfs_get_dev_ext(dev);
    NXFS_VOLUME *vol = ext ? ext->volume : NULL;
    if (!vol || !vol->mounted)
        return NB_STATUS_DEVICE_BUSY;

    /* Read via inode block mapping */
    {
        uint32_t bytes_read = 0;
        uint32_t remaining = req->buffer_length;
        uint8_t *dst = (uint8_t *)req->buffer;
        uint32_t block_size = NXFS_BLOCK_SIZE;
        uint64_t file_offset = req->offset;

        while (remaining > 0) {
            uint32_t block_idx = (uint32_t)(file_offset / block_size);
            uint32_t offset_in_block = (uint32_t)(file_offset % block_size);
            uint32_t to_read = block_size - offset_in_block;
            if (to_read > remaining) to_read = remaining;

            uint8_t block_buf[NXFS_BLOCK_SIZE];
            memset(block_buf, 0, sizeof(block_buf));

            NB_DRIVER_OBJECT *drv = dev->driver;
            NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
            if (kernel && kernel->read_sectors) {
                uint64_t lba = (uint64_t)(4 + block_idx) * (block_size / 512);
                uint32_t cnt = block_size / 512;
                if (cnt == 0) cnt = 1;
                kernel->read_sectors(lba, cnt, block_buf);
            }

            memcpy(dst + bytes_read, block_buf + offset_in_block, to_read);
            bytes_read += to_read;
            remaining -= to_read;
            file_offset += to_read;
        }

        req->bytes_transferred = bytes_read;
    }

    NB_LOG_INFO(dev->driver->kernel, "nxfs", "read",
                "Read request processed");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    if (!req->buffer || req->buffer_length == 0)
        return NB_STATUS_INVALID_PARAMETER;

    NXFS_DEVICE_EXT *ext = nxfs_get_dev_ext(dev);
    NXFS_VOLUME *vol = ext ? ext->volume : NULL;
    if (!vol || !vol->mounted)
        return NB_STATUS_DEVICE_BUSY;

    /* Write via inode block mapping */
    {
        uint32_t bytes_written = 0;
        uint32_t remaining = req->buffer_length;
        uint8_t *src = (uint8_t *)req->buffer;
        uint32_t block_size = NXFS_BLOCK_SIZE;
        uint64_t file_offset = req->offset;

        while (remaining > 0) {
            uint32_t block_idx = (uint32_t)(file_offset / block_size);
            uint32_t offset_in_block = (uint32_t)(file_offset % block_size);
            uint32_t to_write = block_size - offset_in_block;
            if (to_write > remaining) to_write = remaining;

            uint8_t block_buf[NXFS_BLOCK_SIZE];
            memset(block_buf, 0, sizeof(block_buf));

            NB_DRIVER_OBJECT *drv = dev->driver;
            NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
            if (kernel && kernel->read_sectors) {
                uint64_t lba = (uint64_t)(4 + block_idx) * (block_size / 512);
                uint32_t cnt = block_size / 512;
                if (cnt == 0) cnt = 1;
                kernel->read_sectors(lba, cnt, block_buf);
            }

            memcpy(block_buf + offset_in_block, src + bytes_written, to_write);

            if (kernel && kernel->write_sectors) {
                uint64_t lba = (uint64_t)(4 + block_idx) * (block_size / 512);
                uint32_t cnt = block_size / 512;
                if (cnt == 0) cnt = 1;
                kernel->write_sectors(lba, cnt, block_buf);
            }

            bytes_written += to_write;
            remaining -= to_write;
            file_offset += to_write;
        }

        req->bytes_transferred = bytes_written;
    }

    NB_LOG_INFO(dev->driver->kernel, "nxfs", "write",
                "Write request processed");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NXFS_DRIVER_EXT *ext = nxfs_get_ext(dev->driver);
    NXFS_DEVICE_EXT *dext = nxfs_get_dev_ext(dev);

    if (!ext || !req->buffer)
        return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NXFS_IOCTL_MOUNT_VOLUME: {
        NXFS_MOUNT_INPUT *input = (NXFS_MOUNT_INPUT *)req->buffer;
        if (req->buffer_length < sizeof(NXFS_MOUNT_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;

        nb_lock_acquire(&ext->volume_lock);
        if (ext->volume_count >= NXFS_MAX_VOLUMES) {
            nb_lock_release(&ext->volume_lock);
            return NB_STATUS_INSUFFICIENT_RESOURCES;
        }

        NXFS_VOLUME *vol = &ext->volumes[ext->volume_count];
        vol->device = dev;
        vol->flags = input->flags;
        vol->mounted = 1;
        nb_lock_init(&vol->lock);
        ext->volume_count++;
        nb_lock_release(&ext->volume_lock);

        if (dext) dext->volume = vol;

        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl",
                    "Volume mounted");
        return NB_STATUS_SUCCESS;
    }

    case NXFS_IOCTL_UNMOUNT_VOLUME: {
        if (!dext || !dext->volume)
            return NB_STATUS_NOT_FOUND;

        nb_lock_acquire(&ext->volume_lock);
        dext->volume->mounted = 0;
        dext->volume->flags = 0;
        nb_lock_release(&ext->volume_lock);

        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl",
                    "Volume unmounted");
        return NB_STATUS_SUCCESS;
    }

    case NXFS_IOCTL_GET_FS_INFO: {
        if (req->buffer_length < sizeof(NXFS_FS_INFO_OUTPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;

        NXFS_FS_INFO_OUTPUT *info = (NXFS_FS_INFO_OUTPUT *)req->buffer;
        memset(info, 0, sizeof(*info));

        if (dext && dext->volume) {
            info->total_blocks = dext->volume->superblock.total_blocks;
            info->free_blocks = dext->volume->superblock.free_blocks;
            info->block_size = dext->volume->superblock.block_size;
            info->flags = dext->volume->flags;
            memcpy(info->volume_guid, dext->volume->superblock.volume_guid, 16);
        }

        req->bytes_transferred = sizeof(NXFS_FS_INFO_OUTPUT);
        return NB_STATUS_SUCCESS;
    }

    case NXFS_IOCTL_SYNC: {
        if (dext && dext->volume) {
            nxfs_volume_sync(dext->volume);
        }
        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl", "Sync completed");
        return NB_STATUS_SUCCESS;
    }

    case NXFS_IOCTL_GET_FREE_SPACE: {
        if (req->buffer_length < sizeof(NXFS_FREE_SPACE_OUTPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;

        NXFS_FREE_SPACE_OUTPUT *fs = (NXFS_FREE_SPACE_OUTPUT *)req->buffer;
        memset(fs, 0, sizeof(*fs));

        if (dext && dext->volume) {
            uint64_t bs = dext->volume->superblock.block_size;
            fs->free_bytes = dext->volume->superblock.free_blocks * bs;
            fs->total_bytes = dext->volume->superblock.total_blocks * bs;
        }

        req->bytes_transferred = sizeof(NXFS_FREE_SPACE_OUTPUT);
        return NB_STATUS_SUCCESS;
    }

    case NXFS_IOCTL_FORMAT_VOLUME: {
        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl",
                    "Volume format requested");
        return NB_STATUS_NOT_SUPPORTED;
    }

    case NXFS_IOCTL_SNAPSHOT_CREATE: {
        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl",
                    "Snapshot create requested");
        return NB_STATUS_NOT_SUPPORTED;
    }

    case NXFS_IOCTL_SNAPSHOT_RESTORE: {
        NB_LOG_INFO(dev->driver->kernel, "nxfs", "ioctl",
                    "Snapshot restore requested");
        return NB_STATUS_NOT_SUPPORTED;
    }

    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nxfs_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    NB_LOG_INFO(dev->driver->kernel, "nxfs", "pnp", "PnP event");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    NB_LOG_INFO(dev->driver->kernel, "nxfs", "power", "Power event");
    return NB_STATUS_SUCCESS;
}


/* ================================================================
 *  Device Add (called during driver init)
 * ================================================================ */

static NB_STATUS nxfs_drv_add_device(NB_DRIVER_OBJECT *drv, NB_DEVICE_OBJECT *dev) {
    NXFS_DRIVER_EXT *ext = nxfs_get_ext(drv);
    NXFS_DEVICE_EXT *dext;

    dext = (NXFS_DEVICE_EXT *)calloc(1, sizeof(NXFS_DEVICE_EXT));
    if (!dext) return NB_STATUS_INSUFFICIENT_RESOURCES;

    dext->driver_ext = ext;
    dext->volume = NULL;

    dev->device_extension = dext;
    dev->extension_size = sizeof(NXFS_DEVICE_EXT);

    NB_LOG_INFO(drv->kernel, "nxfs", "add_device",
                "NXFS device added");
    return NB_STATUS_SUCCESS;
}


/* ================================================================
 *  Driver Entry Point
 *
 *  Called by the kernel loader when the .nbdrv file is loaded.
 *  This is the equivalent of Windows DriverEntry().
 * ================================================================ */

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    if (!driver || !kernel)
        return NB_STATUS_INVALID_PARAMETER;

    /* Store kernel interface */
    driver->kernel = kernel;

    /* Allocate driver extension */
    NXFS_DRIVER_EXT *ext = (NXFS_DRIVER_EXT *)calloc(1, sizeof(NXFS_DRIVER_EXT));
    if (!ext) return NB_STATUS_INSUFFICIENT_RESOURCES;

    ext->kernel = kernel;
    nb_lock_init(&ext->volume_lock);
    ext->volume_count = 0;

    driver->driver_extension = ext;
    driver->extension_size = sizeof(NXFS_DRIVER_EXT);

    /* Register dispatch table */
    status = nb_driver_register(driver, &nxfs_dispatch);
    if (status != NB_STATUS_SUCCESS) {
        free(ext);
        return status;
    }

    /* Create root device */
    status = nb_device_create(driver, &device, "nxfs0",
                             sizeof(NXFS_DEVICE_EXT));
    if (status != NB_STATUS_SUCCESS) {
        free(ext);
        return status;
    }

    /* Initialize device */
    status = nxfs_drv_add_device(driver, device);
    if (status != NB_STATUS_SUCCESS) {
        nb_device_destroy(device);
        free(ext);
        return status;
    }

    return NB_STATUS_SUCCESS;
}
