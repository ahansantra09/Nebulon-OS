/*
 * block.h - Block Device Layer (STEP 3.1)
 *
 * Generic block storage abstraction providing a unified
 * interface for all storage backends (SATA, NVMe, etc.)
 */

#ifndef NXFS_BLOCK_H
#define NXFS_BLOCK_H

#include "nxfs_types.h"

/* Block device operations */
typedef struct nxfs_block_ops {
    nxfs_status_t (*read)(void *ctx, nxfs_lba_t lba, uint32_t count, void *buf);
    nxfs_status_t (*write)(void *ctx, nxfs_lba_t lba, uint32_t count, const void *buf);
    nxfs_status_t (*flush)(void *ctx);
    nxfs_status_t (*ioctl)(void *ctx, uint32_t cmd, void *arg);
    void          (*destroy)(void *ctx);
} nxfs_block_ops_t;

/* Block device handle */
typedef struct nxfs_block_device {
    char                name[64];
    nxfs_lba_t          total_sectors;
    uint32_t            sector_size;
    uint32_t            max_sectors_per_io;
    uint32_t            flags;
    void               *driver_data;
    nxfs_block_ops_t   *ops;
    uint32_t            ref_count;
} nxfs_block_device_t;

/* Device flags */
#define NXFS_BLOCK_READONLY   0x01
#define NXFS_BLOCK_REMOVABLE  0x02
#define NXFS_BLOCK_VIRTUAL    0x04

/* Block device API */
nxfs_status_t nxfs_block_open(nxfs_block_device_t *dev, const char *name,
                               nxfs_block_ops_t *ops, void *driver_data);
void          nxfs_block_close(nxfs_block_device_t *dev);
nxfs_status_t nxfs_block_read(nxfs_block_device_t *dev, nxfs_lba_t lba,
                               uint32_t count, void *buf);
nxfs_status_t nxfs_block_write(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                uint32_t count, const void *buf);
nxfs_status_t nxfs_block_flush(nxfs_block_device_t *dev);

/* High-level helpers (sector <-> byte conversion) */
static inline uint64_t nxfs_sector_to_byte(nxfs_lba_t sector, uint32_t sector_size)
{
    return (uint64_t)sector * sector_size;
}

static inline nxfs_lba_t nxfs_byte_to_sector(uint64_t bytes, uint32_t sector_size)
{
    return (nxfs_lba_t)(bytes / sector_size);
}

#endif /* NXFS_BLOCK_H */
