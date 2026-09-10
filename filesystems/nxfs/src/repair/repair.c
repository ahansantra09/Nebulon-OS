/*
 * repair.c - NXFS Repair Tool & Defragmentation
 *
 * Overhauled repair engine with:
 * - Dynamic scan limits from volume header
 * - Data run integrity checks
 * - Cross-link detection
 * - Orphan detection
 * - Attribute consistency checks
 * - Full bitmap rebuild from ALL MFT records
 * - Checkpoint/rollback support
 * - Online defragmentation API
 */

#include "nxfs/repair.h"
#include "nxfs/recovery.h"
#include "nxfs/bitmap.h"
#include "nxfs/file.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* Calculate maximum MFT record count from volume header */
static uint64_t repair_mft_record_count(nxfs_volume_t *vol)
{
    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry)
        return 0;

    uint64_t mft_area_bytes = mft_entry->size_clusters * vol->volume->cluster_size;
    return mft_area_bytes / NXFS_MFT_RECORD_SIZE;
}

/* Collect all clusters referenced by non-resident data runs in an MFT record */
static void repair_collect_data_clusters(mft_record_header_t *rec,
                                          uint64_t *clusters, uint32_t *count,
                                          uint32_t max_count)
{
    *count = 0;
    uint16_t offset = rec->attrs_offset;

    while (offset < NXFS_MFT_RECORD_SIZE) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
        if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR)
            break;
        if (attr->length == 0)
            break;

        if (attr->non_resident && (attr->type == ATTR_DATA || attr->type == ATTR_INDEX_ALLOC)) {
            nxfs_attr_nonres_header_t *nr =
                (nxfs_attr_nonres_header_t *)((uint8_t *)attr + sizeof(nxfs_attr_header_t) +
                                               attr->name_length * sizeof(wchar_t));
            uint16_t run_offset = nr->data_runs_offset;
            if (run_offset > 0 && run_offset < attr->length) {
                nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
                uint32_t run_count = 0;
                const uint8_t *run_data = (const uint8_t *)attr + run_offset;
                uint32_t run_size = attr->length - run_offset;

                if (nxfs_parse_data_runs(run_data, run_size, runs, &run_count) == NXFS_OK) {
                    int64_t cluster_offset = 0;
                    for (uint32_t r = 0; r < run_count; r++) {
                        cluster_offset += runs[r].offset;
                        for (uint64_t c = 0; c < runs[r].length; c++) {
                            if (*count < max_count) {
                                clusters[*count] = (uint64_t)cluster_offset + c;
                                (*count)++;
                            }
                        }
                    }
                }
            }
        }

        offset += attr->length;
        if (offset >= NXFS_MFT_RECORD_SIZE)
            break;
    }
}

/* ============================================================
 * Checkpoint / Rollback
 * ============================================================ */

nxfs_status_t nxfs_repair_checkpoint_save(nxfs_volume_t *vol, nxfs_repair_checkpoint_t *cp)
{
    if (!vol || !vol->bitmap || !cp)
        return NXFS_ERR_INVAL;

    memset(cp, 0, sizeof(nxfs_repair_checkpoint_t));

    cp->bitmap_size = vol->bitmap->total_bits;
    cp->bitmap_snapshot = (uint8_t *)malloc((cp->bitmap_size + 7) / 8);
    if (!cp->bitmap_snapshot)
        return NXFS_ERR_NOMEM;

    memcpy(cp->bitmap_snapshot, vol->bitmap->data, (cp->bitmap_size + 7) / 8);
    cp->record_count = repair_mft_record_count(vol);

    return NXFS_OK;
}

nxfs_status_t nxfs_repair_checkpoint_restore(nxfs_volume_t *vol, nxfs_repair_checkpoint_t *cp)
{
    if (!vol || !vol->bitmap || !cp || !cp->bitmap_snapshot)
        return NXFS_ERR_INVAL;

    memcpy(vol->bitmap->data, cp->bitmap_snapshot, (cp->bitmap_size + 7) / 8);
    vol->bitmap->dirty = NXFS_TRUE;

    return NXFS_OK;
}

void nxfs_repair_checkpoint_free(nxfs_repair_checkpoint_t *cp)
{
    if (cp && cp->bitmap_snapshot) {
        free(cp->bitmap_snapshot);
        cp->bitmap_snapshot = NULL;
    }
}

/* ============================================================
 * MFT Consistency Check
 * ============================================================ */

nxfs_status_t nxfs_repair_check(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    memset(report, 0, sizeof(nxfs_repair_report_t));

    uint64_t max_records = repair_mft_record_count(vol);
    if (max_records == 0)
        return NXFS_ERR_CORRUPT;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        if (rec->magic != 0x45494C46) {
            report->mft_corrupt++;
            report->total_errors++;
        }

        if (rec->bytes_used > rec->bytes_allocated ||
            rec->bytes_used < sizeof(mft_record_header_t)) {
            report->attrs_invalid++;
            report->total_errors++;
            continue;
        }

        uint16_t offset = rec->attrs_offset;
        if (offset < sizeof(mft_record_header_t) || offset >= NXFS_MFT_RECORD_SIZE) {
            report->attrs_invalid++;
            report->total_errors++;
            continue;
        }

        while (offset < rec->bytes_used && offset < NXFS_MFT_RECORD_SIZE) {
            nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
            if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR)
                break;
            if (attr->length < sizeof(nxfs_attr_header_t) ||
                offset + attr->length > (uint16_t)NXFS_MFT_RECORD_SIZE) {
                report->attrs_invalid++;
                report->total_errors++;
                break;
            }

            if (attr->non_resident) {
                uint16_t nr_offset = sizeof(nxfs_attr_header_t) +
                                     attr->name_length * sizeof(wchar_t);
                if (nr_offset + sizeof(nxfs_attr_nonres_header_t) <= attr->length) {
                    nxfs_attr_nonres_header_t *nr =
                        (nxfs_attr_nonres_header_t *)((uint8_t *)attr + nr_offset);
                    if (nr->data_size > nr->allocated_size) {
                        report->attrs_invalid++;
                        report->total_errors++;
                    }
                }
            }

            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE)
                break;
        }
    }

    if (flags & NXFS_REPAIR_VERBOSE)
        printf("MFT check: %lu corrupt, %u attrs invalid\n",
               (unsigned long)report->mft_corrupt, report->attrs_invalid);

    return report->total_errors == 0 ? NXFS_OK : NXFS_ERR_CORRUPT;
}

/* ============================================================
 * MFT Repair
 * ============================================================ */

nxfs_status_t nxfs_repair_mft(nxfs_volume_t *vol, uint32_t flags,
                               nxfs_repair_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t max_records = repair_mft_record_count(vol);
    if (max_records == 0)
        return NXFS_ERR_CORRUPT;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        if (rec->magic != 0x45494C46) {
            report->mft_corrupt++;
            if (flags & NXFS_REPAIR_AUTO_FIX) {
                rec->magic = 0x45494C46;
                if (nxfs_write_mft_record(vol, i, rec) == NXFS_OK) {
                    report->mft_fixed++;
                    report->total_fixed++;
                } else {
                    report->total_errors++;
                }
            }
            report->total_errors++;
        }
    }

    report->total_errors += report->mft_corrupt - report->mft_fixed;
    return NXFS_OK;
}

/* ============================================================
 * Index Repair
 * ============================================================ */

nxfs_status_t nxfs_repair_index(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t max_records = repair_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = NXFS_MFT_EXTEND + 1; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE) || !(rec->flags & MFT_FLAG_DIRECTORY))
            continue;

        nxfs_attr_header_t *idx_attr = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
        if (!idx_attr)
            continue;

        nxfs_index_root_header_t *root = (nxfs_index_root_header_t *)((uint8_t *)idx_attr + sizeof(nxfs_attr_header_t));
        uint8_t *data = (uint8_t *)root + sizeof(nxfs_index_root_header_t);
        uint32_t data_size = idx_attr->length - sizeof(nxfs_attr_header_t) - sizeof(nxfs_index_root_header_t);

        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= data_size) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(data + pos);
            if (ie->entry_length == 0) break;

            mft_record_header_t child_rec_buf[NXFS_MFT_RECORD_SIZE];
            if (nxfs_read_mft_record(vol, ie->file_ref, (mft_record_header_t *)child_rec_buf) != NXFS_OK) {
                report->index_corrupt++;
                ie->entry_length = 0;
                report->index_fixed++;
            }
            pos += ie->entry_length;
        }
    }

    return NXFS_OK;
}

/* ============================================================
 * Data Run Integrity Check
 * ============================================================ */

nxfs_status_t nxfs_repair_data_runs(nxfs_volume_t *vol, uint32_t flags,
                                     nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t max_records = repair_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        uint16_t offset = rec->attrs_offset;
        while (offset < NXFS_MFT_RECORD_SIZE) {
            nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
            if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR)
                break;
            if (attr->length == 0)
                break;

            if (attr->non_resident && (attr->type == ATTR_DATA || attr->type == ATTR_INDEX_ALLOC)) {
                nxfs_attr_nonres_header_t *nr =
                    (nxfs_attr_nonres_header_t *)((uint8_t *)attr + sizeof(nxfs_attr_header_t) +
                                                   attr->name_length * sizeof(wchar_t));
                uint16_t run_off = nr->data_runs_offset;
                if (run_off > 0 && run_off < attr->length) {
                    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
                    uint32_t run_count = 0;
                    const uint8_t *run_data = (const uint8_t *)attr + run_off;
                    uint32_t run_size = attr->length - run_off;

                    if (nxfs_parse_data_runs(run_data, run_size, runs, &run_count) != NXFS_OK) {
                        report->data_runs_invalid++;
                        report->total_errors++;
                    } else {
                        int64_t cl_offset = 0;
                        for (uint32_t r = 0; r < run_count; r++) {
                            cl_offset += runs[r].offset;
                            if (cl_offset < 0 || (uint64_t)cl_offset >= total_clusters) {
                                report->data_runs_invalid++;
                                report->total_errors++;
                                break;
                            }
                            if (cl_offset + (int64_t)runs[r].length > (int64_t)total_clusters) {
                                report->data_runs_invalid++;
                                report->total_errors++;
                                break;
                            }
                        }
                    }
                }
            }
            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE)
                break;
        }
    }

    return NXFS_OK;
}

/* ============================================================
 * Cross-Link Detection
 * ============================================================ */

nxfs_status_t nxfs_repair_cross_links(nxfs_volume_t *vol, uint32_t flags,
                                       nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t max_records = repair_mft_record_count(vol);

    /* Use a bitmap (1 bit per cluster) instead of an array of uint64_t
     * to avoid excessive memory use on large volumes.
     * Bitmap stores cluster owner as: bit set = owned by first MFT record
     * that claimed it; second claim = cross-link detected.
     * We use two bitmaps: ownership bitmap + conflict bitmap. */
    uint64_t bitmap_bytes = (total_clusters + 7) / 8;
    if (total_clusters > 0 && bitmap_bytes / 8 < total_clusters) {
        /* Sanity: if total_clusters is absurdly large, cap it */
        uint64_t max_reasonable = 1ULL << 40; /* 1 trillion clusters */
        if (total_clusters > max_reasonable)
            total_clusters = max_reasonable;
        bitmap_bytes = (total_clusters + 7) / 8;
    }

    uint8_t *owner_bitmap = (uint8_t *)calloc(1, bitmap_bytes);
    uint8_t *conflict_bitmap = (uint8_t *)calloc(1, bitmap_bytes);
    if (!owner_bitmap || !conflict_bitmap) {
        free(owner_bitmap);
        free(conflict_bitmap);
        return NXFS_ERR_NOMEM;
    }

    uint32_t max_refs = 4096;
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    uint64_t *refs_buf = (uint64_t *)malloc(max_refs * sizeof(uint64_t));
    if (!refs_buf) {
        free(conflict_bitmap);
        free(owner_bitmap);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        uint32_t ref_count = 0;
        repair_collect_data_clusters(rec, refs_buf, &ref_count, max_refs);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl >= total_clusters)
                continue;

            uint64_t byte_idx = cl / 8;
            uint8_t bit = (uint8_t)(1u << (cl % 8));

            if (owner_bitmap[byte_idx] & bit) {
                if (!(conflict_bitmap[byte_idx] & bit)) {
                    report->cross_links_found++;
                    report->total_errors++;
                    conflict_bitmap[byte_idx] |= bit;
                }
            } else {
                owner_bitmap[byte_idx] |= bit;
            }
        }
    }

    free(refs_buf);
    free(conflict_bitmap);
    free(owner_bitmap);

    if (flags & NXFS_REPAIR_VERBOSE && report->cross_links_found > 0)
        printf("Cross-links found: %u\n", report->cross_links_found);

    return NXFS_OK;
}

/* ============================================================
 * Orphan Detection
 * ============================================================ */

nxfs_status_t nxfs_repair_orphans(nxfs_volume_t *vol, uint32_t flags,
                                   nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t max_records = repair_mft_record_count(vol);

    uint8_t *referenced = (uint8_t *)calloc((total_clusters + 7) / 8, 1);
    if (!referenced)
        return NXFS_ERR_NOMEM;

    uint32_t max_refs = 4096;
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    uint64_t *refs_buf = (uint64_t *)malloc(max_refs * sizeof(uint64_t));
    if (!refs_buf) {
        free(referenced);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        uint32_t ref_count = 0;
        repair_collect_data_clusters(rec, refs_buf, &ref_count, max_refs);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl < total_clusters)
                referenced[cl / 8] |= (1 << (cl % 8));
        }
    }

    free(refs_buf);

    nmt_entry_t *bmp_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_entry) == NXFS_OK && bmp_entry) {
        uint32_t cluster_size = vol->volume->cluster_size;
        uint8_t *disk_bitmap = (uint8_t *)malloc(cluster_size);
        if (disk_bitmap) {
            for (uint64_t bc = 0; bc < bmp_entry->size_clusters; bc++) {
                if (nvl_read_cluster(vol->volume, bmp_entry->start_cluster + bc, disk_bitmap) != NXFS_OK)
                    continue;

                uint64_t base = bc * cluster_size * 8;
                for (uint64_t byte = 0; byte < cluster_size; byte++) {
                    uint64_t bit_base = base + byte * 8;
                    for (uint32_t bit = 0; bit < 8; bit++) {
                        uint64_t cl = bit_base + bit;
                        if (cl >= total_clusters)
                            goto done_orphan_scan;

                        if (disk_bitmap[byte] & (1 << bit)) {
                            if (!(referenced[cl / 8] & (1 << (cl % 8)))) {
                                report->orphans_found++;
                                report->total_errors++;
                            }
                        }
                    }
                }
            }
done_orphan_scan:
            free(disk_bitmap);
        }
    }

    free(referenced);

    if (flags & NXFS_REPAIR_VERBOSE && report->orphans_found > 0)
        printf("Orphans found: %u\n", report->orphans_found);

    return NXFS_OK;
}

/* ============================================================
 * Attribute Consistency Check
 * ============================================================ */

nxfs_status_t nxfs_repair_attrs(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    uint64_t max_records = repair_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        if (rec->bytes_used > rec->bytes_allocated ||
            rec->bytes_used < sizeof(mft_record_header_t)) {
            report->attrs_invalid++;
            report->total_errors++;
        }

        uint16_t offset = rec->attrs_offset;

        if (offset < sizeof(mft_record_header_t) || offset >= NXFS_MFT_RECORD_SIZE) {
            report->attrs_invalid++;
            report->total_errors++;
            continue;
        }

        while (offset < rec->bytes_used && offset < NXFS_MFT_RECORD_SIZE) {
            nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
            if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR)
                break;
            if (attr->length < sizeof(nxfs_attr_header_t) ||
                offset + attr->length > (uint16_t)NXFS_MFT_RECORD_SIZE) {
                report->attrs_invalid++;
                report->total_errors++;
                break;
            }

            if (attr->non_resident) {
                uint16_t nr_offset = sizeof(nxfs_attr_header_t) +
                                     attr->name_length * sizeof(wchar_t);
                if (nr_offset + sizeof(nxfs_attr_nonres_header_t) <= attr->length) {
                    nxfs_attr_nonres_header_t *nr =
                        (nxfs_attr_nonres_header_t *)((uint8_t *)attr + nr_offset);
                    if (nr->data_size > nr->allocated_size) {
                        report->attrs_invalid++;
                        report->total_errors++;
                    }
                }
            }

            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE)
                break;
        }
    }

    return NXFS_OK;
}

/* ============================================================
 * Bitmap Rebuild (scan ALL MFT records)
 * ============================================================ */

nxfs_status_t nxfs_repair_bitmap(nxfs_volume_t *vol, uint32_t flags,
                                  nxfs_repair_report_t *report)
{
    (void)flags;
    if (!vol || !report) return NXFS_ERR_INVAL;

    nmt_entry_t *bmp_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_entry);
    if (st != NXFS_OK || !bmp_entry)
        return NXFS_OK;

    uint32_t cluster_size = vol->volume->cluster_size;
    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t bitmap_bytes = (total_clusters + 7) / 8;
    uint64_t bitmap_clusters_needed = (bitmap_bytes + cluster_size - 1) / cluster_size;
    if (bitmap_clusters_needed == 0) bitmap_clusters_needed = 1;

    uint8_t *bitmap_buf = (uint8_t *)calloc(1, bitmap_clusters_needed * cluster_size);
    if (!bitmap_buf)
        return NXFS_ERR_NOMEM;

    /* Mark MFT area clusters as used */
    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) == NXFS_OK && mft_entry) {
        for (uint64_t c = mft_entry->start_cluster;
             c < mft_entry->start_cluster + mft_entry->size_clusters && c < total_clusters; c++) {
            bitmap_buf[c / 8] |= (1 << (c % 8));
        }
    }

    /* Mark bitmap area clusters as used */
    if (bmp_entry) {
        for (uint64_t c = bmp_entry->start_cluster;
             c < bmp_entry->start_cluster + bmp_entry->size_clusters && c < total_clusters; c++) {
            bitmap_buf[c / 8] |= (1 << (c % 8));
        }
    }

    /* Scan ALL MFT records and mark data clusters */
    uint64_t max_records = repair_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    uint32_t max_refs = 4096;
    uint64_t *refs_buf = (uint64_t *)malloc(max_refs * sizeof(uint64_t));
    if (!refs_buf) {
        free(bitmap_buf);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        uint32_t ref_count = 0;
        repair_collect_data_clusters(rec, refs_buf, &ref_count, max_refs);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl < total_clusters)
                bitmap_buf[cl / 8] |= (1 << (cl % 8));
        }
    }

    free(refs_buf);

    /* Write rebuilt bitmap to disk */
    for (uint64_t i = 0; i < bitmap_clusters_needed; i++) {
        if (nvl_write_cluster(vol->volume, bmp_entry->start_cluster + i,
                              bitmap_buf + i * cluster_size) != NXFS_OK)
            report->total_errors++;
    }

    free(bitmap_buf);
    report->bitmap_fixed++;
    return NXFS_OK;
}

/* ============================================================
 * Full Repair
 * ============================================================ */

nxfs_status_t nxfs_repair_fix(nxfs_volume_t *vol, uint32_t flags,
                               nxfs_repair_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    if (flags & NXFS_REPAIR_DRY_RUN)
        return nxfs_repair_check(vol, flags, report);

    nxfs_repair_checkpoint_t cp;
    nxfs_status_t cp_st = nxfs_repair_checkpoint_save(vol, &cp);
    if (cp_st != NXFS_OK) {
        return cp_st;
    }

    nxfs_repair_mft(vol, flags, report);
    nxfs_repair_attrs(vol, flags, report);
    nxfs_repair_data_runs(vol, flags, report);
    nxfs_repair_cross_links(vol, flags, report);
    nxfs_repair_orphans(vol, flags, report);
    nxfs_repair_index(vol, flags, report);
    nxfs_repair_bitmap(vol, flags, report);

    nxfs_repair_checkpoint_free(&cp);

    return NXFS_OK;
}

/* ============================================================
 * Defragmentation
 * ============================================================ */

nxfs_status_t nxfs_defrag_info(nxfs_volume_t *vol, const char *path, nxfs_frag_report_t *frag_report)
{
    if (!vol || !path || !frag_report)
        return NXFS_ERR_INVAL;

    memset(frag_report, 0, sizeof(nxfs_frag_report_t));

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
    if (!data_attr || !data_attr->non_resident) {
        frag_report->extent_count = data_attr ? 1 : 0;
        frag_report->total_clusters = data_attr ? 1 : 0;
        frag_report->contiguous_clusters = data_attr ? 1 : 0;
        return NXFS_OK;
    }

    nxfs_attr_nonres_header_t *nr =
        (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));

    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
    uint32_t run_count = 0;
    st = nxfs_parse_data_runs((const uint8_t *)nr + nr->data_runs_offset,
                               data_attr->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset,
                               runs, &run_count);
    if (st != NXFS_OK)
        return st;

    frag_report->extent_count = run_count;
    frag_report->total_clusters = nxfs_data_run_cluster_count(runs, run_count);

    uint64_t max_contiguous = 0;
    uint64_t current = 0;
    int64_t prev_end = -1;

    for (uint32_t i = 0; i < run_count; i++) {
        if (runs[i].offset == prev_end) {
            current += runs[i].length;
        } else {
            current = runs[i].length;
        }
        if (current > max_contiguous)
            max_contiguous = current;
        prev_end = runs[i].offset + (int64_t)runs[i].length;
    }

    frag_report->contiguous_clusters = max_contiguous;
    return NXFS_OK;
}

nxfs_status_t nxfs_defrag_file(nxfs_volume_t *vol, const char *path)
{
    if (!vol || !path)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
    if (!data_attr || !data_attr->non_resident)
        return NXFS_OK;

    nxfs_attr_nonres_header_t *nr =
        (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));

    nxfs_data_run_t old_runs[NXFS_MAX_EXTENTS];
    uint32_t old_run_count = 0;
    st = nxfs_parse_data_runs((const uint8_t *)nr + nr->data_runs_offset,
                               data_attr->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset,
                               old_runs, &old_run_count);
    if (st != NXFS_OK)
        return st;

    if (old_run_count <= 1)
        return NXFS_OK;

    uint64_t total_clusters = nxfs_data_run_cluster_count(old_runs, old_run_count);
    uint32_t cluster_size = vol->volume->cluster_size;

    nxfs_cluster_t *old_clusters = (nxfs_cluster_t *)calloc(total_clusters, sizeof(nxfs_cluster_t));
    if (!old_clusters)
        return NXFS_ERR_NOMEM;

    {
        uint64_t ci = 0;
        for (uint32_t r = 0; r < old_run_count && ci < total_clusters; r++) {
            for (uint64_t j = 0; j < old_runs[r].length && ci < total_clusters; j++) {
                old_clusters[ci] = (nxfs_cluster_t)(old_runs[r].offset + j);
                ci++;
            }
        }
    }

    nxfs_bool_t already_contiguous = NXFS_TRUE;
    for (uint64_t i = 1; i < total_clusters; i++) {
        if (old_clusters[i] != old_clusters[i - 1] + 1) {
            already_contiguous = NXFS_FALSE;
            break;
        }
    }

    if (already_contiguous) {
        free(old_clusters);
        return NXFS_OK;
    }

    nxfs_txid_t txid = 0;
    st = nxfs_journal_begin(vol, &txid);
    if (st != NXFS_OK) {
        free(old_clusters);
        return st;
    }

    uint64_t new_start = 0;
    st = nxfs_bitmap_alloc_contiguous(vol->bitmap, total_clusters, &new_start);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        free(old_clusters);
        return NXFS_ERR_NOSPACE;
    }

    void *cluster_buf = malloc(cluster_size);
    if (!cluster_buf) {
        nxfs_bitmap_free_range(vol->bitmap, new_start, total_clusters);
        nxfs_journal_commit(vol, txid);
        free(old_clusters);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < total_clusters; i++) {
        st = nvl_read_cluster(vol->volume, old_clusters[i], cluster_buf);
        if (st != NXFS_OK) {
            free(cluster_buf);
            nxfs_bitmap_free_range(vol->bitmap, new_start, total_clusters);
            nxfs_journal_commit(vol, txid);
            free(old_clusters);
            return st;
        }

        st = nvl_write_cluster(vol->volume, new_start + i, cluster_buf);
        if (st != NXFS_OK) {
            free(cluster_buf);
            nxfs_bitmap_free_range(vol->bitmap, new_start, total_clusters);
            nxfs_journal_commit(vol, txid);
            free(old_clusters);
            return st;
        }
    }

    free(cluster_buf);

    for (uint64_t i = 0; i < total_clusters; i++)
        nxfs_bitmap_free(vol->bitmap, old_clusters[i]);

    nxfs_remove_attr(rec, ATTR_DATA);

    uint8_t run_buf[256];
    memset(run_buf, 0, sizeof(run_buf));
    uint32_t run_pos = 0;
    {
        uint8_t len_bytes = 1, off_bytes = 1;
        uint64_t tmp = total_clusters;
        while (tmp > 0xFF) { len_bytes++; tmp >>= 8; }
        uint64_t abs_off = new_start;
        while (abs_off > 0x7F) { off_bytes++; abs_off >>= 8; }
        run_buf[run_pos++] = (off_bytes << 4) | len_bytes;
        for (uint8_t b = 0; b < len_bytes; b++)
            run_buf[run_pos++] = (total_clusters >> (b * 8)) & 0xFF;
        for (uint8_t b = 0; b < off_bytes; b++)
            run_buf[run_pos++] = (new_start >> (b * 8)) & 0xFF;
    }

    nxfs_attr_nonres_header_t new_nr;
    memset(&new_nr, 0, sizeof(new_nr));
    new_nr.data_size = nr->data_size;
    new_nr.allocated_size = total_clusters * cluster_size;
    new_nr.initialized_size = nr->initialized_size;
    new_nr.lowest_vcn = 0;
    new_nr.highest_vcn = total_clusters - 1;
    new_nr.data_runs_offset = sizeof(nxfs_attr_nonres_header_t);

    uint8_t attr_buf[256];
    memcpy(attr_buf, &new_nr, sizeof(new_nr));
    memcpy(attr_buf + sizeof(new_nr), run_buf, run_pos);

    st = nxfs_add_attr_nr(rec, ATTR_DATA, attr_buf, sizeof(new_nr) + run_pos);

    free(old_clusters);

    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    st = nxfs_write_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    nxfs_journal_commit(vol, txid);
    return NXFS_OK;
}
