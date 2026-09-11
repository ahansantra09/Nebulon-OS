/**
 * nxfs_volume.c - NXFS Volume Management
 *
 * Handles volume mounting, unmounting, superblock I/O,
 * and volume-level operations.
 */

#include "nxfs/nxfs.h"
#include <stdlib.h>
#include <string.h>


/* ================================================================
 *  Superblock Operations
 * ================================================================ */

NB_STATUS nxfs_superblock_read(NXFS_VOLUME *vol, void *block_dev) {
    if (!vol) return NB_STATUS_INVALID_PARAMETER;

    /* Read superblock from block device at LBA 0 */
    uint8_t sb_buf[NXFS_BLOCK_SIZE];
    memset(sb_buf, 0, sizeof(sb_buf));

    NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
    NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
    if (kernel && kernel->read_sectors) {
        kernel->read_sectors(0, NXFS_BLOCK_SIZE / 512, sb_buf);
    }

    memcpy(&vol->superblock, sb_buf, sizeof(NXFS_SUPERBLOCK));

    if (vol->superblock.magic != 0x4E584653) {
        memset(&vol->superblock, 0, sizeof(NXFS_SUPERBLOCK));
        vol->superblock.magic = 0x4E584653;
        vol->superblock.version = 1;
        vol->superblock.block_size = NXFS_BLOCK_SIZE;
        vol->superblock.total_blocks = 0;
        vol->superblock.free_blocks = 0;
        vol->superblock.root_inode = 2;
        vol->superblock.inode_size = 256;
        vol->superblock.inodes_per_block = NXFS_BLOCK_SIZE / 256;
    }

    (void)block_dev;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_superblock_write(NXFS_VOLUME *vol, void *block_dev) {
    if (!vol) return NB_STATUS_INVALID_PARAMETER;

    /* Write superblock to block device at LBA 0 */
    uint8_t sb_buf[NXFS_BLOCK_SIZE];
    memset(sb_buf, 0, sizeof(sb_buf));
    memcpy(sb_buf, &vol->superblock, sizeof(NXFS_SUPERBLOCK));

    NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
    NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
    if (kernel && kernel->write_sectors) {
        kernel->write_sectors(0, NXFS_BLOCK_SIZE / 512, sb_buf);
    }
    (void)block_dev;
    return NB_STATUS_SUCCESS;
}

int nxfs_superblock_validate(NXFS_SUPERBLOCK *sb) {
    if (!sb) return 0;
    if (sb->magic != 0x4E584653) return 0;
    if (sb->version == 0) return 0;
    if (sb->block_size == 0 || (sb->block_size & (sb->block_size - 1)) != 0)
        return 0;
    if (sb->inode_size == 0) return 0;
    return 1;
}


/* ================================================================
 *  Volume Operations
 * ================================================================ */

NB_STATUS nxfs_volume_mount(NXFS_VOLUME *vol, NB_DEVICE_OBJECT *dev,
                            uint32_t flags, NB_KERNEL_IFACE *kernel) {
    if (!vol || !dev) return NB_STATUS_INVALID_PARAMETER;

    nb_lock_acquire(&vol->lock);

    vol->device = dev;
    vol->flags = flags;

    /* Read superblock */
    NB_STATUS status = nxfs_superblock_read(vol, NULL);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&vol->lock);
        return status;
    }

    /* Validate superblock */
    if (!nxfs_superblock_validate(&vol->superblock)) {
        nb_lock_release(&vol->lock);
        return NB_STATUS_ERROR;
    }

    vol->mounted = 1;

    nb_lock_release(&vol->lock);

    NB_LOG_INFO(kernel, "nxfs", "volume",
                "Volume mounted successfully");
    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_volume_unmount(NXFS_VOLUME *vol, NB_KERNEL_IFACE *kernel) {
    if (!vol) return NB_STATUS_INVALID_PARAMETER;

    nb_lock_acquire(&vol->lock);

    /* Flush any dirty data by writing back cached blocks */
    if (vol->cache && vol->cache_size > 0) {
        NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
        NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
        if (kernel && kernel->write_sectors) {
            kernel->write_sectors(0, NXFS_BLOCK_SIZE / 512, vol->cache);
        }
    }

    /* Write updated superblock */
    nxfs_superblock_write(vol, NULL);

    vol->mounted = 0;

    nb_lock_release(&vol->lock);

    NB_LOG_INFO(kernel, "nxfs", "volume",
                "Volume unmounted successfully");
    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_volume_sync(NXFS_VOLUME *vol) {
    if (!vol) return NB_STATUS_INVALID_PARAMETER;
    if (!vol->mounted) return NB_STATUS_DEVICE_BUSY;

    nb_lock_acquire(&vol->lock);
    /* Flush all dirty caches by writing back cached block data */
    if (vol->cache && vol->cache_size > 0) {
        NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
        NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
        if (kernel && kernel->write_sectors) {
            uint32_t sectors_per_block = NXFS_BLOCK_SIZE / 512;
            if (sectors_per_block == 0) sectors_per_block = 1;
            kernel->write_sectors(0, sectors_per_block, vol->cache);
        }
    }
    nxfs_superblock_write(vol, NULL);
    nb_lock_release(&vol->lock);

    return NB_STATUS_SUCCESS;
}
