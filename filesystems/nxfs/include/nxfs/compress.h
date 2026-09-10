/*
 * compress.h - Transparent Compression (STEP 3.12)
 */

#ifndef NXFS_COMPRESS_H
#define NXFS_COMPRESS_H

#include "nxfs_types.h"

uint32_t nxfs_compress_cluster(const void *src, uint32_t src_size,
                                void *dst, uint32_t dst_size);
uint32_t nxfs_decompress_cluster(const void *src, uint32_t src_size,
                                  void *dst, uint32_t dst_size);
nxfs_bool_t nxfs_is_compressed(const void *data, uint32_t size);

#endif /* NXFS_COMPRESS_H */
