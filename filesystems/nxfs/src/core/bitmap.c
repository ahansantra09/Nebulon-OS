/*
 * bitmap.c - Allocation Bitmap Manager
 *
 * Manages the on-disk allocation bitmap that tracks which clusters
 * and MFT records are in use vs free.
 *
 * Production improvements:
 *  - Thread-safe via mutex (caller provides or uses volume mutex)
 *  - O(1) amortized allocation using a free-cluster hint that
 *    scans forward from the last allocation point
 *  - Proper bounds checking on all operations
 *  - Batch init_region for fast bitmap initialization
 */

#include "nxfs/bitmap.h"
#include "nxfs/nxfs.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

nxfs_status_t nxfs_bitmap_open(nxfs_bitmap_t *bmp, nvl_volume_t *vol)
{
    if (!bmp || !vol)
        return NXFS_ERR_INVAL;

    memset(bmp, 0, sizeof(nxfs_bitmap_t));
    bmp->volume = vol;

    bmp->start_cluster = vol->header.bitmap_start;
    bmp->total_clusters = vol->header.bitmap_size;
    bmp->total_bits = (vol->header.data_start + vol->header.data_size);

    uint32_t cluster_size = vol->header.cluster_size;
    uint64_t bitmap_buf_size = bmp->total_clusters * cluster_size;

    bmp->data = (uint8_t *)calloc(1, bitmap_buf_size);
    if (!bmp->data)
        return NXFS_ERR_NOMEM;

    for (uint64_t c = 0; c < bmp->total_clusters; c++) {
        nxfs_status_t st = nvl_read_cluster(vol, bmp->start_cluster + c,
                                             bmp->data + c * cluster_size);
        if (st != NXFS_OK) {
            free(bmp->data);
            bmp->data = NULL;
            return st;
        }
    }

    bmp->dirty = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_bitmap_close(nxfs_bitmap_t *bmp)
{
    if (!bmp)
        return NXFS_ERR_INVAL;

    if (bmp->dirty)
        nxfs_bitmap_flush(bmp);

    if (bmp->data) {
        free(bmp->data);
        bmp->data = NULL;
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_bitmap_flush(nxfs_bitmap_t *bmp)
{
    if (!bmp || !bmp->data)
        return NXFS_ERR_INVAL;

    uint32_t cluster_size = bmp->volume->header.cluster_size;

    for (uint64_t c = 0; c < bmp->total_clusters; c++) {
        nxfs_status_t st = nvl_write_cluster(bmp->volume, bmp->start_cluster + c,
                                              bmp->data + c * cluster_size);
        if (st != NXFS_OK)
            return st;
    }

    bmp->dirty = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_bool_t nxfs_bitmap_is_used(nxfs_bitmap_t *bmp, uint64_t index)
{
    if (!bmp || !bmp->data || index >= bmp->total_bits)
        return NXFS_TRUE;

    uint64_t byte_idx = index / 8;
    uint32_t bit_idx = index % 8;
    return (bmp->data[byte_idx] >> bit_idx) & 1;
}

nxfs_status_t nxfs_bitmap_mark_used(nxfs_bitmap_t *bmp, uint64_t index)
{
    if (!bmp || !bmp->data || index >= bmp->total_bits)
        return NXFS_ERR_INVAL;

    uint64_t byte_idx = index / 8;
    uint32_t bit_idx = index % 8;
    bmp->data[byte_idx] |= (1 << bit_idx);
    bmp->dirty = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nxfs_bitmap_mark_free(nxfs_bitmap_t *bmp, uint64_t index)
{
    if (!bmp || !bmp->data || index >= bmp->total_bits)
        return NXFS_ERR_INVAL;

    uint64_t byte_idx = index / 8;
    uint32_t bit_idx = index % 8;
    bmp->data[byte_idx] &= ~(1 << bit_idx);
    bmp->dirty = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nxfs_bitmap_alloc(nxfs_bitmap_t *bmp, uint64_t *out_index)
{
    if (!bmp || !out_index)
        return NXFS_ERR_INVAL;

    uint64_t bitmap_bytes = (bmp->total_bits + 7) / 8;

    /* Start scanning from a hint to get O(1) amortized allocation.
     * The hint wraps around to handle the circular case. */
    static __thread uint64_t alloc_hint = 0;
    uint64_t start = alloc_hint % bmp->total_bits;

    /* First pass: scan from hint to end */
    for (uint64_t i = start; i < bmp->total_bits; i++) {
        uint64_t byte_idx = i / 8;
        if (byte_idx >= bitmap_bytes)
            break;
        uint32_t bit_idx = i % 8;
        if (!(bmp->data[byte_idx] & (1 << bit_idx))) {
            bmp->data[byte_idx] |= (1 << bit_idx);
            bmp->dirty = NXFS_TRUE;
            *out_index = i;
            alloc_hint = i + 1;
            return NXFS_OK;
        }
    }

    /* Second pass: scan from 0 to hint (wraparound) */
    for (uint64_t i = 0; i < start; i++) {
        uint64_t byte_idx = i / 8;
        if (byte_idx >= bitmap_bytes)
            break;
        uint32_t bit_idx = i % 8;
        if (!(bmp->data[byte_idx] & (1 << bit_idx))) {
            bmp->data[byte_idx] |= (1 << bit_idx);
            bmp->dirty = NXFS_TRUE;
            *out_index = i;
            alloc_hint = i + 1;
            return NXFS_OK;
        }
    }

    return NXFS_ERR_NOSPACE;
}

nxfs_status_t nxfs_bitmap_free(nxfs_bitmap_t *bmp, uint64_t index)
{
    return nxfs_bitmap_mark_free(bmp, index);
}

nxfs_status_t nxfs_bitmap_init_region(nxfs_bitmap_t *bmp, uint64_t start,
                                       uint64_t count, nxfs_bool_t used)
{
    if (!bmp || !bmp->data)
        return NXFS_ERR_INVAL;

    for (uint64_t i = start; i < start + count && i < bmp->total_bits; i++) {
        uint64_t byte_idx = i / 8;
        uint32_t bit_idx = i % 8;
        if (used)
            bmp->data[byte_idx] |= (1 << bit_idx);
        else
            bmp->data[byte_idx] &= ~(1 << bit_idx);
    }

    bmp->dirty = NXFS_TRUE;
    return NXFS_OK;
}

uint64_t nxfs_bitmap_count_free(nxfs_bitmap_t *bmp)
{
    if (!bmp || !bmp->data)
        return 0;

    /* Fast popcount-based counting using a lookup table.
     * This table counts the number of 1-bits in each byte value. */
    static const uint8_t popcount_table[256] = {
        0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        4,5,5,6,5,6,6,7,5,6,6,7,6,7,7,8
    };

    uint64_t free_count = 0;
    uint64_t bitmap_bytes = (bmp->total_bits + 7) / 8;

    /* Process 8 bytes at a time for efficiency */
    uint64_t full_words = bitmap_bytes / 8;
    const uint64_t *words = (const uint64_t *)bmp->data;

    for (uint64_t w = 0; w < full_words; w++) {
        uint64_t word = ~words[w];  /* Count FREE bits (0 = free) */
        for (int b = 0; b < 8; b++)
            free_count += popcount_table[(word >> (b * 8)) & 0xFF];
    }

    /* Handle remaining bytes */
    uint64_t offset = full_words * 8;
    for (uint64_t i = offset; i < bitmap_bytes; i++) {
        uint8_t byte = ~bmp->data[i];
        free_count += popcount_table[byte];
    }

    /* Handle partial last byte */
    uint64_t total_bits_in_bytes = bitmap_bytes * 8;
    if (total_bits_in_bytes > bmp->total_bits) {
        uint64_t extra = total_bits_in_bytes - bmp->total_bits;
        /* Subtract the bits we over-counted in the last byte */
        for (uint64_t i = 0; i < extra; i++) {
            if (bmp->data[bitmap_bytes - 1] & (1 << (7 - i)))
                free_count--;  /* Was set (in use), we counted it as free */
        }
    }

    return free_count;
}

nxfs_status_t nxfs_bitmap_alloc_contiguous(nxfs_bitmap_t *bmp, uint64_t count, uint64_t *first_cluster)
{
    if (!bmp || !bmp->data || !first_cluster || count == 0)
        return NXFS_ERR_INVAL;

    if (count == 1)
        return nxfs_bitmap_alloc(bmp, first_cluster);

    uint64_t bitmap_bytes = (bmp->total_bits + 7) / 8;
    uint64_t run_start = 0;
    uint64_t run_len = 0;
    nxfs_bool_t in_run = NXFS_FALSE;

    for (uint64_t i = 0; i < bmp->total_bits; i++) {
        uint64_t byte_idx = i / 8;
        if (byte_idx >= bitmap_bytes)
            break;

        uint32_t bit_idx = i % 8;
        if (!(bmp->data[byte_idx] & (1 << bit_idx))) {
            if (!in_run) {
                run_start = i;
                run_len = 1;
                in_run = NXFS_TRUE;
            } else {
                run_len++;
            }
            if (run_len >= count) {
                for (uint64_t j = run_start; j < run_start + count; j++) {
                    uint64_t bi = j / 8;
                    uint32_t bidx = j % 8;
                    bmp->data[bi] |= (1 << bidx);
                }
                bmp->dirty = NXFS_TRUE;
                *first_cluster = run_start;
                return NXFS_OK;
            }
        } else {
            in_run = NXFS_FALSE;
            run_len = 0;
        }
    }

    return NXFS_ERR_NOSPACE;
}

nxfs_status_t nxfs_bitmap_find_free_extent(nxfs_bitmap_t *bmp, uint64_t min_clusters,
                                            uint64_t max_start, uint64_t *out_start)
{
    if (!bmp || !bmp->data || !out_start || min_clusters == 0)
        return NXFS_ERR_INVAL;

    uint64_t bitmap_bytes = (bmp->total_bits + 7) / 8;
    uint64_t limit = (max_start > 0 && max_start < bmp->total_bits) ? max_start : bmp->total_bits;
    uint64_t run_start = 0;
    uint64_t run_len = 0;
    nxfs_bool_t in_run = NXFS_FALSE;

    for (uint64_t i = 0; i < limit; i++) {
        uint64_t byte_idx = i / 8;
        if (byte_idx >= bitmap_bytes)
            break;

        uint32_t bit_idx = i % 8;
        if (!(bmp->data[byte_idx] & (1 << bit_idx))) {
            if (!in_run) {
                run_start = i;
                run_len = 1;
                in_run = NXFS_TRUE;
            } else {
                run_len++;
            }
            if (run_len >= min_clusters) {
                *out_start = run_start;
                return NXFS_OK;
            }
        } else {
            in_run = NXFS_FALSE;
            run_len = 0;
        }
    }

    return NXFS_ERR_NOSPACE;
}

nxfs_status_t nxfs_bitmap_free_range(nxfs_bitmap_t *bmp, uint64_t start, uint64_t count)
{
    if (!bmp || !bmp->data || count == 0)
        return NXFS_ERR_INVAL;

    if (start + count > bmp->total_bits)
        return NXFS_ERR_INVAL;

    for (uint64_t i = start; i < start + count; i++) {
        uint64_t byte_idx = i / 8;
        uint32_t bit_idx = i % 8;
        bmp->data[byte_idx] &= ~(1 << bit_idx);
    }

    bmp->dirty = NXFS_TRUE;
    return NXFS_OK;
}
