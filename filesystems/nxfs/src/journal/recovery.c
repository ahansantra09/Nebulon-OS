/*
 * recovery.c - Crash Recovery Engine (STEP 3.10)
 *
 * Fixes applied:
 * - Hardcoded 10000 scan limit replaced with actual MFT area size calculation
 * - Stack lifetime UB in nxfs_recovery_bitmap fixed (heap allocation)
 * - Unchecked nxfs_write_mft_record returns in repair paths
 * - Cross-link detection for MFT records referencing same cluster
 * - Orphan detection for unreferenced data clusters
 * - Fixed bitwise AND magic check condition
 */

#include "nxfs/recovery.h"
#include <string.h>
#include <stdlib.h>

/* Calculate maximum number of MFT records that fit in the MFT area */
static uint64_t nxfs_mft_record_count(nxfs_volume_t *vol)
{
    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry)
        return 0;

    uint64_t mft_area_bytes = mft_entry->size_clusters * vol->volume->cluster_size;
    return mft_area_bytes / NXFS_MFT_RECORD_SIZE;
}

/* Parse non-resident data runs and collect all referenced clusters */
static nxfs_status_t nxfs_collect_data_clusters(mft_record_header_t *rec,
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

        if (attr->non_resident && attr->type == ATTR_DATA) {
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

    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_check(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    memset(report, 0, sizeof(nxfs_recovery_report_t));
    report->state = RECOVERY_CLEAN;

    if (vol->volume->header.magic != NVL_MAGIC) {
        report->state = RECOVERY_FAILED;
        report->errors_found++;
        return NXFS_ERR_CORRUPT;
    }

    if (vol->nmt) {
        if (nmt_verify(vol->nmt) != NXFS_OK) {
            report->state = RECOVERY_MFT_REPAIR;
            report->errors_found++;
        }
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_replay_journal(njn_handle_t *njn, nxfs_recovery_report_t *report)
{
    if (!njn || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_JOURNAL_REPLAY;

    nxfs_status_t st = njn_replay(njn);
    if (st == NXFS_OK)
        report->transactions_replayed++;
    else
        report->errors_found++;

    return st;
}

nxfs_status_t nxfs_recovery_repair_mft(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_MFT_REPAIR;

    uint64_t max_records = nxfs_mft_record_count(vol);
    if (max_records == 0)
        return NXFS_ERR_CORRUPT;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;

        /* Fix condition: record must have valid magic AND be in use to need repair check.
         * If magic is wrong and record is marked in-use, fix the magic. */
        if (rec->magic != 0x45494C46 && (rec->flags & MFT_FLAG_IN_USE)) {
            report->records_corrupt++;
            rec->magic = 0x45494C46;
            if (nxfs_write_mft_record(vol, i, rec) != NXFS_OK) {
                report->errors_found++;
            } else {
                report->records_repaired++;
                report->errors_fixed++;
            }
        }
    }

    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_repair_bitmap(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_BITMAP_REPAIR;

    nmt_entry_t *bmp_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_entry);
    if (st != NXFS_OK || !bmp_entry) {
        report->state = RECOVERY_COMPLETE;
        return NXFS_OK;
    }

    uint32_t cluster_size = vol->volume->cluster_size;
    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t bitmap_bytes = (total_clusters + 7) / 8;
    uint64_t bitmap_clusters_needed = (bitmap_bytes + cluster_size - 1) / cluster_size;
    if (bitmap_clusters_needed == 0) bitmap_clusters_needed = 1;

    /* Allocate a full bitmap buffer (may span multiple clusters) */
    uint64_t bitmap_buf_size = bitmap_clusters_needed * cluster_size;
    uint8_t *bitmap_buf = (uint8_t *)calloc(1, bitmap_buf_size);
    if (!bitmap_buf)
        return NXFS_ERR_NOMEM;

    /* Step 1: Mark system metadata areas as used.
     * These are the well-known regions that must always be allocated. */
    nmt_entry_t *mft_e = NULL, *mft_mir_e = NULL, *njn_e = NULL;
    nmt_find(vol->nmt, NMT_REC_MFT, &mft_e);
    nmt_find(vol->nmt, NMT_REC_MFT_MIRROR, &mft_mir_e);
    nmt_find(vol->nmt, NMT_REC_JOURNAL, &njn_e);

    /* Helper macro to mark a range of clusters as used in the bitmap */
    #define MARK_CLUSTERS_USED(start_cl, count) do { \
        for (uint64_t _i = 0; _i < (count); _i++) { \
            uint64_t _cl = (start_cl) + _i; \
            if (_cl < total_clusters) { \
                bitmap_buf[_cl / 8] |= (1 << (_cl % 8)); \
            } \
        } \
    } while(0)

    /* Mark MFT area */
    if (mft_e)
        MARK_CLUSTERS_USED(mft_e->start_cluster, mft_e->size_clusters);
    /* Mark MFT mirror */
    if (mft_mir_e)
        MARK_CLUSTERS_USED(mft_mir_e->start_cluster, mft_mir_e->size_clusters);
    /* Mark journal */
    if (njn_e)
        MARK_CLUSTERS_USED(njn_e->start_cluster, njn_e->size_clusters);
    /* Mark bitmap itself */
    MARK_CLUSTERS_USED(bmp_entry->start_cluster, bmp_entry->size_clusters);

    /* Step 2: Scan all MFT records and mark their data clusters */
    uint64_t max_records = nxfs_mft_record_count(vol);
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
        nxfs_collect_data_clusters(rec, refs_buf, &ref_count, max_refs);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl < total_clusters)
                bitmap_buf[cl / 8] |= (1 << (cl % 8));
        }
    }

    free(refs_buf);

    #undef MARK_CLUSTERS_USED

    /* Step 3: Write rebuilt bitmap to disk */
    for (uint64_t i = 0; i < bitmap_clusters_needed; i++) {
        if (nvl_write_cluster(vol->volume, bmp_entry->start_cluster + i,
                              bitmap_buf + i * cluster_size) != NXFS_OK)
            report->errors_found++;
    }

    free(bitmap_buf);
    report->bitmap_fixed++;
    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_repair_index(nxfs_volume_t *vol, nxfs_inode_t inode,
                                          nxfs_recovery_report_t *report)
{
    (void)inode;
    if (!vol || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_INDEX_REPAIR;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    if (nxfs_read_mft_record(vol, inode, rec) != NXFS_OK) {
        report->state = RECOVERY_COMPLETE;
        return NXFS_OK;
    }

    nxfs_attr_header_t *idx_attr = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!idx_attr) {
        report->state = RECOVERY_COMPLETE;
        return NXFS_OK;
    }

    nxfs_index_root_header_t *root = (nxfs_index_root_header_t *)((uint8_t *)idx_attr + sizeof(nxfs_attr_header_t));
    uint8_t *data = (uint8_t *)root + sizeof(nxfs_index_root_header_t);
    uint32_t data_size = idx_attr->length - sizeof(nxfs_attr_header_t) - sizeof(nxfs_index_root_header_t);

    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= data_size) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(data + pos);
        if (ie->entry_length == 0) break;

        uint8_t child_rec_buf[NXFS_MFT_RECORD_SIZE];
        mft_record_header_t *child_rec = (mft_record_header_t *)child_rec_buf;
        if (nxfs_read_mft_record(vol, ie->file_ref, child_rec) != NXFS_OK) {
            ie->entry_length = 0;
            report->index_fixed++;
        }

        pos += ie->entry_length;
    }

    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_cross_link(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_BITMAP_REPAIR;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;

    /* Track which cluster is owned by which MFT record.
     * Use -1 (UINT64_MAX) for unassigned, UINT64_MAX - 1 for cross-linked. */
    uint64_t *cluster_owner = (uint64_t *)calloc(total_clusters, sizeof(uint64_t));
    if (!cluster_owner)
        return NXFS_ERR_NOMEM;

    /* Initialize to "no owner" */
    for (uint64_t i = 0; i < total_clusters; i++)
        cluster_owner[i] = UINT64_MAX;

    uint64_t max_records = nxfs_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    uint32_t max_refs_per_inode = 1024;
    uint64_t *refs_buf = (uint64_t *)malloc(max_refs_per_inode * sizeof(uint64_t));
    if (!refs_buf) {
        free(cluster_owner);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        uint32_t ref_count = 0;
        nxfs_collect_data_clusters(rec, refs_buf, &ref_count, max_refs_per_inode);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl >= total_clusters)
                continue;

            if (cluster_owner[cl] == UINT64_MAX) {
                cluster_owner[cl] = i;
            } else if (cluster_owner[cl] != UINT64_MAX - 1) {
                /* Cross-link: two different MFT records reference the same cluster */
                report->bitmap_corrupt++;
                cluster_owner[cl] = UINT64_MAX - 1; /* Mark as cross-linked */
            }
        }
    }

    free(refs_buf);
    free(cluster_owner);
    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_orphan(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    report->state = RECOVERY_BITMAP_REPAIR;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;

    /* Build set of referenced clusters */
    uint8_t *referenced = (uint8_t *)calloc((total_clusters + 7) / 8, 1);
    if (!referenced)
        return NXFS_ERR_NOMEM;

    uint64_t max_records = nxfs_mft_record_count(vol);
    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    uint32_t max_refs_per_inode = 1024;
    uint64_t *refs_buf = (uint64_t *)malloc(max_refs_per_inode * sizeof(uint64_t));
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
        nxfs_collect_data_clusters(rec, refs_buf, &ref_count, max_refs_per_inode);

        for (uint32_t r = 0; r < ref_count; r++) {
            uint64_t cl = refs_buf[r];
            if (cl < total_clusters)
                referenced[cl / 8] |= (1 << (cl % 8));
        }
    }

    free(refs_buf);

    /* Scan bitmap on disk and find clusters marked used but not referenced by any MFT record */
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
                            goto done_scan;

                        if (disk_bitmap[byte] & (1 << bit)) {
                            /* Cluster marked used in bitmap */
                            if (!(referenced[cl / 8] & (1 << (cl % 8)))) {
                                report->bitmap_corrupt++;
                            }
                        }
                    }
                }
            }
done_scan:
            free(disk_bitmap);
        }
    }

    free(referenced);
    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}

nxfs_status_t nxfs_recovery_full(nxfs_volume_t *vol, nxfs_recovery_report_t *report)
{
    if (!vol || !report) return NXFS_ERR_INVAL;

    nxfs_recovery_check(vol, report);

    if (report->state == RECOVERY_MFT_REPAIR)
        nxfs_recovery_repair_mft(vol, report);

    nxfs_recovery_repair_bitmap(vol, report);
    nxfs_recovery_cross_link(vol, report);
    nxfs_recovery_orphan(vol, report);

    report->state = RECOVERY_COMPLETE;
    return NXFS_OK;
}
