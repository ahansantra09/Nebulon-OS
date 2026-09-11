/*
 * block.c - Block Device Layer (STEP 3.1)
 */

#include "nxfs/block.h"
#include <string.h>

nxfs_status_t nxfs_block_open(nxfs_block_device_t *dev, const char *name,
                               nxfs_block_ops_t *ops, void *driver_data)
{
    if (!dev || !name || !ops)
        return NXFS_ERR_INVAL;

    memset(dev, 0, sizeof(nxfs_block_device_t));
    strncpy(dev->name, name, sizeof(dev->name) - 1);
    dev->ops = ops;
    dev->driver_data = driver_data;
    dev->ref_count = 1;

    return NXFS_OK;
}

void nxfs_block_close(nxfs_block_device_t *dev)
{
    if (!dev)
        return;

    if (dev->ref_count > 0) {
        dev->ref_count--;
    }

    if (dev->ref_count == 0 && dev->ops && dev->ops->destroy) {
        dev->ops->destroy(dev->driver_data);
    }
}

nxfs_status_t nxfs_block_read(nxfs_block_device_t *dev, nxfs_lba_t lba,
                               uint32_t count, void *buf)
{
    if (!dev || !dev->ops || !dev->ops->read)
        return NXFS_ERR_NOSUCHDEVICE;

    if (!buf || count == 0)
        return NXFS_ERR_INVAL;

    return dev->ops->read(dev->driver_data, lba, count, buf);
}

nxfs_status_t nxfs_block_write(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                uint32_t count, const void *buf)
{
    if (!dev || !dev->ops || !dev->ops->write)
        return NXFS_ERR_NOSUCHDEVICE;

    if (dev->flags & NXFS_BLOCK_READONLY)
        return NXFS_ERR_PERMISSION;

    if (!buf || count == 0)
        return NXFS_ERR_INVAL;

    return dev->ops->write(dev->driver_data, lba, count, buf);
}

nxfs_status_t nxfs_block_flush(nxfs_block_device_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->flush)
        return NXFS_OK;

    return dev->ops->flush(dev->driver_data);
}
