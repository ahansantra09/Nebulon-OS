/*
 * bitmap.h - Allocation Bitmap Manager
 *
 * Manages the cluster and MFT record allocation bitmaps.
 * Each bit represents one cluster/MFT record: 0 = free, 1 = in use.
 */

#ifndef NXFS_BITMAP_H
#define NXFS_BITMAP_H

#include "nxfs_types.h"
#include "nvl.h"

/* Bitmap handle */
typedef struct {
    nvl_volume_t    *volume;
    uint8_t         *data;          /* In-memory bitmap data */
    uint64_t         total_bits;    /* Total number of tracked items */
    uint64_t         total_clusters;/* Number of clusters in bitmap area */
    nxfs_cluster_t   start_cluster; /* First cluster of bitmap on disk */
    nxfs_bool_t      dirty;         /* True if in-memory bitmap differs from disk */
} nxfs_bitmap_t;

/* Bitmap operations */
nxfs_status_t nxfs_bitmap_open(nxfs_bitmap_t *bmp, nvl_volume_t *vol);
nxfs_status_t nxfs_bitmap_close(nxfs_bitmap_t *bmp);
nxfs_status_t nxfs_bitmap_flush(nxfs_bitmap_t *bmp);

/* Allocation operations */
nxfs_status_t nxfs_bitmap_alloc(nxfs_bitmap_t *bmp, uint64_t *out_index);
nxfs_status_t nxfs_bitmap_free(nxfs_bitmap_t *bmp, uint64_t index);
nxfs_status_t nxfs_bitmap_mark_used(nxfs_bitmap_t *bmp, uint64_t index);
nxfs_status_t nxfs_bitmap_mark_free(nxfs_bitmap_t *bmp, uint64_t index);
nxfs_bool_t   nxfs_bitmap_is_used(nxfs_bitmap_t *bmp, uint64_t index);

/* Bulk operations */
nxfs_status_t nxfs_bitmap_init_region(nxfs_bitmap_t *bmp, uint64_t start, uint64_t count, nxfs_bool_t used);

/* Extent-based allocation */
nxfs_status_t nxfs_bitmap_alloc_contiguous(nxfs_bitmap_t *bmp, uint64_t count, uint64_t *first_cluster);
nxfs_status_t nxfs_bitmap_find_free_extent(nxfs_bitmap_t *bmp, uint64_t min_clusters, uint64_t max_start, uint64_t *out_start);
nxfs_status_t nxfs_bitmap_free_range(nxfs_bitmap_t *bmp, uint64_t start, uint64_t count);

/* Utility */
uint64_t nxfs_bitmap_count_free(nxfs_bitmap_t *bmp);

#endif /* NXFS_BITMAP_H */
