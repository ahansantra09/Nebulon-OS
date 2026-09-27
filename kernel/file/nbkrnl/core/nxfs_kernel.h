#ifndef NXFS_KERNEL_H
#define NXFS_KERNEL_H

#include <stdint.h>

typedef struct {
    uint64_t partition_lba;
    uint32_t sector_size;
    uint32_t cluster_size;
    uint64_t mft_start;
    uint64_t data_start;
    uint32_t mft_record_size;
    void    *read_sectors_ctx;
    int    (*read_sectors)(void *ctx, uint64_t lba, uint32_t count, void *buf);
} nxfs_kernel_t;

typedef struct {
    uint32_t file_size;
    uint32_t first_cluster;
    int      is_dir;
} nxfs_kernel_fileinfo_t;

int  nxfs_kernel_init(nxfs_kernel_t *fs, void *partition_data, uint32_t part_size);
int  nxfs_kernel_find_file(nxfs_kernel_t *fs, const char *path, nxfs_kernel_fileinfo_t *info);
int  nxfs_kernel_read_file(nxfs_kernel_t *fs, const nxfs_kernel_fileinfo_t *info, void *buf, uint32_t bufsize);

#endif
