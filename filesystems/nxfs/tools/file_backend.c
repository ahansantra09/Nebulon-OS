/*
 * file_backend.c - File-backed block device for NXFS tools
 */

#include "nxfs/block.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    FILE *fp;
    uint64_t offset;
    uint32_t sector_size;
    nxfs_block_ops_t ops;
} file_backend_t;

static nxfs_status_t file_backend_read(void *ctx, nxfs_lba_t lba, uint32_t count, void *buf)
{
    file_backend_t *fb = (file_backend_t *)ctx;
    if (!fb || !fb->fp || !buf) return NXFS_ERR_INVAL;

    uint64_t byte_off = fb->offset + lba * fb->sector_size;
    uint32_t bytes = count * fb->sector_size;

    if (fseeko(fb->fp, byte_off, SEEK_SET) != 0)
        return NXFS_ERR_IO;

    if (fread(buf, 1, bytes, fb->fp) != bytes)
        return NXFS_ERR_IO;

    return NXFS_OK;
}

static nxfs_status_t file_backend_write(void *ctx, nxfs_lba_t lba, uint32_t count, const void *buf)
{
    file_backend_t *fb = (file_backend_t *)ctx;
    if (!fb || !fb->fp || !buf) return NXFS_ERR_INVAL;

    uint64_t byte_off = fb->offset + lba * fb->sector_size;
    uint32_t bytes = count * fb->sector_size;

    if (fseeko(fb->fp, byte_off, SEEK_SET) != 0)
        return NXFS_ERR_IO;

    if (fwrite(buf, 1, bytes, fb->fp) != bytes)
        return NXFS_ERR_IO;

    fflush(fb->fp);
    return NXFS_OK;
}

static nxfs_status_t file_backend_flush(void *ctx)
{
    file_backend_t *fb = (file_backend_t *)ctx;
    if (!fb || !fb->fp) return NXFS_ERR_INVAL;
    fflush(fb->fp);
    if (fsync(fileno(fb->fp)) != 0)
        return NXFS_ERR_IO;
    return NXFS_OK;
}

static void file_backend_destroy(void *ctx)
{
    file_backend_t *fb = (file_backend_t *)ctx;
    if (fb) {
        if (fb->fp) {
            fflush(fb->fp);
            fsync(fileno(fb->fp));
            fclose(fb->fp);
        }
        free(fb);
    }
}

nxfs_status_t nxfs_file_backend_open(nxfs_block_device_t *dev, const char *path,
                                     uint64_t offset, uint32_t sector_size)
{
    if (!dev || !path) return NXFS_ERR_INVAL;

    FILE *fp = fopen(path, "r+b");
    if (!fp) return NXFS_ERR_IO;

    fseeko(fp, 0, SEEK_END);
    uint64_t file_size = ftello(fp);
    fseeko(fp, 0, SEEK_SET);

    uint64_t total_sectors = (file_size - offset) / sector_size;

    file_backend_t *fb = (file_backend_t *)calloc(1, sizeof(file_backend_t));
    if (!fb) {
        fclose(fp);
        return NXFS_ERR_NOMEM;
    }
    fb->fp = fp;
    fb->offset = offset;
    fb->sector_size = sector_size;

    fb->ops.read    = file_backend_read;
    fb->ops.write   = file_backend_write;
    fb->ops.flush   = file_backend_flush;
    fb->ops.ioctl   = NULL;
    fb->ops.destroy = file_backend_destroy;

    nxfs_status_t st = nxfs_block_open(dev, path, &fb->ops, fb);
    if (st != NXFS_OK) {
        fclose(fp);
        free(fb);
        return st;
    }

    dev->total_sectors = total_sectors;
    dev->sector_size = sector_size;
    dev->max_sectors_per_io = 256;

    return NXFS_OK;
}

void nxfs_file_backend_close(nxfs_block_device_t *dev)
{
    if (dev && dev->driver_data) {
        file_backend_t *fb = (file_backend_t *)dev->driver_data;
        if (fb->fp) {
            fflush(fb->fp);
            fsync(fileno(fb->fp));
            fclose(fb->fp);
        }
        free(fb);
        dev->driver_data = NULL;
        dev->ops = NULL;
    }
}
