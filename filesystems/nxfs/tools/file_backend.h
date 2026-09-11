/*
 * file_backend.h - File-backed block device for NXFS tools
 */

#ifndef FILE_BACKEND_H
#define FILE_BACKEND_H

#include "nxfs/block.h"

nxfs_status_t nxfs_file_backend_open(nxfs_block_device_t *dev, const char *path,
                                     uint64_t offset, uint32_t sector_size);
void          nxfs_file_backend_close(nxfs_block_device_t *dev);

#endif /* FILE_BACKEND_H */
