/**
 * nxfs_inode.c - NXFS Inode Operations
 *
 * Handles inode allocation, deallocation, read/write,
 * and metadata management.
 */

#include "nxfs/nxfs.h"
#include <stdlib.h>
#include <string.h>


/* ================================================================
 *  Inode Cache (in-memory)
 * ================================================================ */

#define NXFS_INODE_CACHE_SIZE 256

typedef struct _NXFS_INODE_CACHE {
    NXFS_INODE  entries[NXFS_INODE_CACHE_SIZE];
    uint32_t    inode_nums[NXFS_INODE_CACHE_SIZE];
    int         dirty[NXFS_INODE_CACHE_SIZE];
    int         valid[NXFS_INODE_CACHE_SIZE];
    uint32_t    count;
    NB_LOCK     lock;
} NXFS_INODE_CACHE;

static NXFS_INODE_CACHE g_inode_cache;

void nxfs_inode_cache_init(void) {
    memset(&g_inode_cache, 0, sizeof(g_inode_cache));
    nb_lock_init(&g_inode_cache.lock);
}

/* ================================================================
 *  Inode Operations
 * ================================================================ */

NB_STATUS nxfs_inode_read(NXFS_VOLUME *vol, uint32_t inode_num,
                          NXFS_INODE *out) {
    if (!vol || !out) return NB_STATUS_INVALID_PARAMETER;
    if (!vol->mounted) return NB_STATUS_DEVICE_BUSY;

    /* Check cache first */
    nb_lock_acquire(&g_inode_cache.lock);
    for (uint32_t i = 0; i < g_inode_cache.count; i++) {
        if (g_inode_cache.valid[i] &&
            g_inode_cache.inode_nums[i] == inode_num) {
            memcpy(out, &g_inode_cache.entries[i], sizeof(NXFS_INODE));
            nb_lock_release(&g_inode_cache.lock);
            return NB_STATUS_SUCCESS;
        }
    }
    nb_lock_release(&g_inode_cache.lock);

    /* Read inode from disk: compute position in inode table and populate */
    {
        uint32_t inode_table_start = 4;
        uint32_t inodes_per_block = NXFS_BLOCK_SIZE / 256;
        uint32_t block = inode_table_start + (inode_num / inodes_per_block);
        uint32_t offset_in_block = (inode_num % inodes_per_block) * 256;

        uint8_t block_buf[NXFS_BLOCK_SIZE];
        memset(block_buf, 0, sizeof(block_buf));

        NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
        NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
        if (kernel && kernel->read_sectors) {
            uint64_t lba = (uint64_t)block * (NXFS_BLOCK_SIZE / 512);
            uint32_t cnt = NXFS_BLOCK_SIZE / 512;
            if (cnt == 0) cnt = 1;
            kernel->read_sectors(lba, cnt, block_buf);
        }

        memcpy(out, block_buf + offset_in_block, sizeof(NXFS_INODE));
        if (out->mode == 0) {
            out->mode = 0040755;
            out->links = 2;
        }
    }

    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_inode_write(NXFS_VOLUME *vol, uint32_t inode_num,
                           const NXFS_INODE *inode) {
    if (!vol || !inode) return NB_STATUS_INVALID_PARAMETER;
    if (!vol->mounted) return NB_STATUS_DEVICE_BUSY;

    /* Update cache */
    nb_lock_acquire(&g_inode_cache.lock);
    for (uint32_t i = 0; i < g_inode_cache.count; i++) {
        if (g_inode_cache.valid[i] &&
            g_inode_cache.inode_nums[i] == inode_num) {
            memcpy(&g_inode_cache.entries[i], inode, sizeof(NXFS_INODE));
            g_inode_cache.dirty[i] = 1;
            nb_lock_release(&g_inode_cache.lock);
            return NB_STATUS_SUCCESS;
        }
    }

    /* Add to cache if space available */
    if (g_inode_cache.count < NXFS_INODE_CACHE_SIZE) {
        uint32_t idx = g_inode_cache.count;
        memcpy(&g_inode_cache.entries[idx], inode, sizeof(NXFS_INODE));
        g_inode_cache.inode_nums[idx] = inode_num;
        g_inode_cache.dirty[idx] = 1;
        g_inode_cache.valid[idx] = 1;
        g_inode_cache.count++;
    }
    nb_lock_release(&g_inode_cache.lock);

    /* Write inode to disk */
    {
        uint32_t inode_table_start = 4;
        uint32_t inodes_per_block = NXFS_BLOCK_SIZE / 256;
        uint32_t block = inode_table_start + (inode_num / inodes_per_block);
        uint32_t offset_in_block = (inode_num % inodes_per_block) * 256;

        uint8_t block_buf[NXFS_BLOCK_SIZE];
        memset(block_buf, 0, sizeof(block_buf));

        NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
        NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
        if (kernel && kernel->read_sectors) {
            uint64_t lba = (uint64_t)block * (NXFS_BLOCK_SIZE / 512);
            uint32_t cnt = NXFS_BLOCK_SIZE / 512;
            if (cnt == 0) cnt = 1;
            kernel->read_sectors(lba, cnt, block_buf);
        }

        memcpy(block_buf + offset_in_block, inode, sizeof(NXFS_INODE));

        if (kernel && kernel->write_sectors) {
            uint64_t lba = (uint64_t)block * (NXFS_BLOCK_SIZE / 512);
            uint32_t cnt = NXFS_BLOCK_SIZE / 512;
            if (cnt == 0) cnt = 1;
            kernel->write_sectors(lba, cnt, block_buf);
        }
    }
    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_inode_alloc(NXFS_VOLUME *vol, uint32_t *out_num,
                           const NXFS_INODE *inode) {
    if (!vol || !out_num) return NB_STATUS_INVALID_PARAMETER;
    if (!vol->mounted) return NB_STATUS_DEVICE_BUSY;

    /* Find free inode from bitmap block at sector 2 */
    uint8_t bitmap_buf[NXFS_BLOCK_SIZE];
    memset(bitmap_buf, 0, sizeof(bitmap_buf));

    NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
    NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
    if (kernel && kernel->read_sectors) {
        kernel->read_sectors(2 * (NXFS_BLOCK_SIZE / 512),
                             NXFS_BLOCK_SIZE / 512, bitmap_buf);
    }

    uint32_t num = 0;
    int found = 0;
    for (uint32_t byte = 0; byte < NXFS_BLOCK_SIZE && !found; byte++) {
        if (bitmap_buf[byte] != 0xFF) {
            for (uint32_t bit = 0; bit < 8; bit++) {
                if (!(bitmap_buf[byte] & (1u << bit))) {
                    num = byte * 8 + bit + 3;
                    bitmap_buf[byte] |= (1u << bit);
                    found = 1;
                    break;
                }
            }
        }
    }
    if (!found) return NB_STATUS_INSUFFICIENT_RESOURCES;

    if (kernel && kernel->write_sectors) {
        kernel->write_sectors(2 * (NXFS_BLOCK_SIZE / 512),
                              NXFS_BLOCK_SIZE / 512, bitmap_buf);
    }

    static uint32_t fallback_next = 100;
    if (num < 3) num = fallback_next++;

    NXFS_INODE new_inode;
    memcpy(&new_inode, inode, sizeof(NXFS_INODE));

    NB_STATUS status = nxfs_inode_write(vol, num, &new_inode);
    if (status != NB_STATUS_SUCCESS)
        return status;

    *out_num = num;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nxfs_inode_free(NXFS_VOLUME *vol, uint32_t inode_num) {
    if (!vol) return NB_STATUS_INVALID_PARAMETER;
    if (!vol->mounted) return NB_STATUS_DEVICE_BUSY;

    /* Remove from cache */
    nb_lock_acquire(&g_inode_cache.lock);
    for (uint32_t i = 0; i < g_inode_cache.count; i++) {
        if (g_inode_cache.valid[i] &&
            g_inode_cache.inode_nums[i] == inode_num) {
            g_inode_cache.valid[i] = 0;
            g_inode_cache.dirty[i] = 0;
            break;
        }
    }
    nb_lock_release(&g_inode_cache.lock);

    /* Mark inode as free in bitmap block at sector 2 */
    if (inode_num >= 3) {
        uint8_t bitmap_buf[NXFS_BLOCK_SIZE];
        memset(bitmap_buf, 0, sizeof(bitmap_buf));

        NB_DRIVER_OBJECT *drv = vol->device ? vol->device->driver : NULL;
        NB_KERNEL_IFACE *kernel = drv ? drv->kernel : NULL;
        if (kernel && kernel->read_sectors) {
            kernel->read_sectors(2 * (NXFS_BLOCK_SIZE / 512),
                                 NXFS_BLOCK_SIZE / 512, bitmap_buf);
        }

        uint32_t idx = inode_num - 3;
        uint32_t byte = idx / 8;
        uint32_t bit = idx % 8;
        if (byte < NXFS_BLOCK_SIZE)
            bitmap_buf[byte] &= ~(1u << bit);

        if (kernel && kernel->write_sectors) {
            kernel->write_sectors(2 * (NXFS_BLOCK_SIZE / 512),
                                  NXFS_BLOCK_SIZE / 512, bitmap_buf);
        }
    }
    return NB_STATUS_SUCCESS;
}

uint32_t nxfs_inode_size(const NXFS_INODE *inode) {
    if (!inode) return 0;
    return ((uint32_t)inode->size_high << 16) | inode->size_low;
}

void nxfs_inode_set_size(NXFS_INODE *inode, uint32_t size) {
    if (!inode) return;
    inode->size_low = size;
    inode->size_high = 0;
}
