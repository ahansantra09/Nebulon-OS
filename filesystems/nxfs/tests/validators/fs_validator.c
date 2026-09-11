/*
 * fs_validator.c - Filesystem structure validator implementation
 */

#include "fs_validator.h"
#include "../framework/test.h"
#include <string.h>
#include <stdlib.h>

int fs_validate(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    memset(report, 0, sizeof(*report));

    fs_validate_mft(vol, report);
    fs_validate_bitmap(vol, report);
    fs_validate_directories(vol, report);
    fs_validate_no_cross_links(vol, report);
    fs_validate_no_orphans(vol, report);
    fs_validate_journal(vol, report);

    return (int)report->total_errors;
}

int fs_validate_bitmap(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    if (!vol || !vol->bitmap || !vol->volume) {
        report->bitmap_errors++;
        report->total_errors++;
        return -1;
    }

    nmt_entry_t *bmp_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_entry) != NXFS_OK || !bmp_entry) {
        report->bitmap_errors++;
        report->total_errors++;
        return -1;
    }

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint32_t cluster_size = vol->volume->cluster_size;

    /* Read the bitmap and check for obvious corruption */
    uint8_t *disk_bitmap = (uint8_t *)malloc(cluster_size);
    if (!disk_bitmap) return -1;

    uint64_t used_count = 0;
    uint64_t free_count = 0;

    for (uint64_t bc = 0; bc < bmp_entry->size_clusters; bc++) {
        if (nvl_read_cluster(vol->volume, bmp_entry->start_cluster + bc, disk_bitmap) != NXFS_OK) {
            report->bitmap_errors++;
            report->total_errors++;
            continue;
        }

        uint64_t base = bc * cluster_size * 8;
        for (uint64_t byte = 0; byte < cluster_size; byte++) {
            uint64_t bit_base = base + byte * 8;
            for (uint32_t bit = 0; bit < 8; bit++) {
                uint64_t cl = bit_base + bit;
                if (cl >= total_clusters) goto done_bitmap;
                if (disk_bitmap[byte] & (1 << bit))
                    used_count++;
                else
                    free_count++;
            }
        }
    }
done_bitmap:
    free(disk_bitmap);

    LOG_DEBUG("Bitmap: %lu used, %lu free, %lu total",
              (unsigned long)used_count, (unsigned long)free_count,
              (unsigned long)total_clusters);

    return 0;
}

int fs_validate_mft(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    if (!vol || !vol->volume) return -1;

    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry) {
        report->mft_corrupt++;
        report->total_errors++;
        return -1;
    }

    uint64_t mft_area_bytes = mft_entry->size_clusters * vol->volume->cluster_size;
    uint64_t max_records = mft_area_bytes / NXFS_MFT_RECORD_SIZE;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;

        report->mft_records_scanned++;

        /* Validate magic */
        if (rec->magic != 0x45494C46) {
            report->mft_corrupt++;
            report->total_errors++;
            continue;
        }

        /* Validate bytes_used */
        if (rec->bytes_used > rec->bytes_allocated ||
            rec->bytes_used < sizeof(mft_record_header_t)) {
            report->attrs_invalid++;
            report->total_errors++;
            continue;
        }

        /* Walk attributes */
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

            /* Validate non-resident attributes */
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
                    if (nr->data_runs_offset >= attr->length) {
                        report->data_runs_invalid++;
                        report->total_errors++;
                    }
                }
            }

            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE) break;
        }
    }

    LOG_DEBUG("MFT: %lu records scanned, %lu corrupt, %lu attrs invalid",
              (unsigned long)report->mft_records_scanned,
              (unsigned long)report->mft_corrupt,
              (unsigned long)report->attrs_invalid);

    return 0;
}

int fs_validate_directories(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    if (!vol) return -1;

    /* Scan all MFT records looking for directories */
    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry)
        return -1;

    uint64_t mft_area_bytes = mft_entry->size_clusters * vol->volume->cluster_size;
    uint64_t max_records = mft_area_bytes / NXFS_MFT_RECORD_SIZE;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    uint64_t dirs_found = 0;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE))
            continue;
        if (!(rec->flags & MFT_FLAG_DIRECTORY))
            continue;

        dirs_found++;

        /* Check for INDEX_ROOT attribute */
        nxfs_attr_header_t *idx_attr = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
        if (!idx_attr)
            continue;

        /* Validate index entries */
        if (idx_attr->length < sizeof(nxfs_attr_header_t) + sizeof(nxfs_index_root_header_t)) {
            report->index_errors++;
            report->total_errors++;
            continue;
        }

        nxfs_index_root_header_t *root = (nxfs_index_root_header_t *)
            ((uint8_t *)idx_attr + sizeof(nxfs_attr_header_t));
        uint8_t *data = (uint8_t *)root + sizeof(nxfs_index_root_header_t);
        uint32_t data_size = idx_attr->length - sizeof(nxfs_attr_header_t) -
                            sizeof(nxfs_index_root_header_t);

        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= data_size) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(data + pos);
            if (ie->entry_length == 0) break;
            if (ie->entry_length < sizeof(nxfs_index_entry_header_t) ||
                pos + ie->entry_length > data_size) {
                report->index_errors++;
                report->total_errors++;
                break;
            }
            pos += ie->entry_length;
        }
    }

    LOG_DEBUG("Directories: %lu found, %lu index errors",
              (unsigned long)dirs_found, (unsigned long)report->index_errors);

    return 0;
}

int fs_validate_no_cross_links(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    if (!vol || !vol->volume) return -1;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint64_t bitmap_bytes = (total_clusters + 7) / 8;

    uint8_t *owner = (uint8_t *)calloc(1, bitmap_bytes);
    uint8_t *conflict = (uint8_t *)calloc(1, bitmap_bytes);
    if (!owner || !conflict) {
        free(owner);
        free(conflict);
        return -1;
    }

    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry) {
        free(conflict);
        free(owner);
        return -1;
    }

    uint64_t mft_area_bytes = mft_entry->size_clusters * vol->volume->cluster_size;
    uint64_t max_records = mft_area_bytes / NXFS_MFT_RECORD_SIZE;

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
            if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR) break;
            if (attr->length == 0) break;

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

                    if (nxfs_parse_data_runs(run_data, run_size, runs, &run_count) == NXFS_OK) {
                        int64_t cl_offset = 0;
                        for (uint32_t r = 0; r < run_count; r++) {
                            cl_offset += runs[r].offset;
                            for (uint64_t c = 0; c < runs[r].length; c++) {
                                uint64_t cl = (uint64_t)cl_offset + c;
                                if (cl >= total_clusters) continue;
                                uint64_t byte_idx = cl / 8;
                                uint8_t bit = (uint8_t)(1u << (cl % 8));
                                if (owner[byte_idx] & bit) {
                                    if (!(conflict[byte_idx] & bit)) {
                                        report->cross_links++;
                                        report->total_errors++;
                                        conflict[byte_idx] |= bit;
                                    }
                                } else {
                                    owner[byte_idx] |= bit;
                                }
                            }
                        }
                    }
                }
            }
            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE) break;
        }
    }

    free(conflict);
    free(owner);

    LOG_DEBUG("Cross-links: %lu found", (unsigned long)report->cross_links);
    return 0;
}

int fs_validate_no_orphans(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    /* Orphan detection: clusters marked used in bitmap but not referenced by any MFT record */
    if (!vol || !vol->volume || !vol->bitmap) return 0;

    /* Simplified: check that total used in bitmap matches total referenced by MFT */
    uint64_t bitmap_used = 0;
    uint64_t mft_referenced = 0;

    /* Count bitmap used clusters */
    nmt_entry_t *bmp_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_entry) != NXFS_OK || !bmp_entry)
        return -1;

    uint64_t total_clusters = vol->volume->header.data_start + vol->volume->header.data_size;
    uint32_t cluster_size = vol->volume->cluster_size;
    uint8_t *disk_bitmap = (uint8_t *)malloc(cluster_size);
    if (!disk_bitmap) return -1;

    for (uint64_t bc = 0; bc < bmp_entry->size_clusters; bc++) {
        if (nvl_read_cluster(vol->volume, bmp_entry->start_cluster + bc, disk_bitmap) != NXFS_OK)
            continue;
        uint64_t base = bc * cluster_size * 8;
        for (uint64_t byte = 0; byte < cluster_size; byte++) {
            for (uint32_t bit = 0; bit < 8; bit++) {
                uint64_t cl = base + byte * 8 + bit;
                if (cl >= total_clusters) goto done_orphan;
                if (disk_bitmap[byte] & (1 << bit))
                    bitmap_used++;
            }
        }
    }
done_orphan:
    free(disk_bitmap);

    /* Count MFT referenced clusters */
    nmt_entry_t *mft_entry = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry) != NXFS_OK || !mft_entry) {
        report->orphans = (bitmap_used > mft_referenced) ? (bitmap_used - mft_referenced) : 0;
        return 0;
    }

    uint64_t mft_area_bytes = mft_entry->size_clusters * cluster_size;
    uint64_t max_records = mft_area_bytes / NXFS_MFT_RECORD_SIZE;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    /* Add system area clusters */
    mft_referenced += mft_entry->size_clusters;
    nmt_entry_t *bmp_e = NULL;
    if (nmt_find(vol->nmt, NMT_REC_BITMAP, &bmp_e) == NXFS_OK && bmp_e)
        mft_referenced += bmp_e->size_clusters;
    nmt_entry_t *mir_e = NULL;
    if (nmt_find(vol->nmt, NMT_REC_MFT_MIRROR, &mir_e) == NXFS_OK && mir_e)
        mft_referenced += mir_e->size_clusters;

    for (uint64_t i = 0; i < max_records; i++) {
        if (nxfs_read_mft_record(vol, i, rec) != NXFS_OK) continue;
        if (!(rec->flags & MFT_FLAG_IN_USE)) continue;

        uint16_t offset = rec->attrs_offset;
        while (offset < NXFS_MFT_RECORD_SIZE) {
            nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
            if (attr->type == ATTR_END || attr->type == ATTR_END_OF_ATTR) break;
            if (attr->length == 0) break;

            if (attr->non_resident && (attr->type == ATTR_DATA || attr->type == ATTR_INDEX_ALLOC)) {
                nxfs_attr_nonres_header_t *nr =
                    (nxfs_attr_nonres_header_t *)((uint8_t *)attr + sizeof(nxfs_attr_header_t) +
                                                   attr->name_length * sizeof(wchar_t));
                uint16_t run_off = nr->data_runs_offset;
                if (run_off > 0 && run_off < attr->length) {
                    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
                    uint32_t run_count = 0;
                    if (nxfs_parse_data_runs((const uint8_t *)attr + run_off,
                                              attr->length - run_off,
                                              runs, &run_count) == NXFS_OK) {
                        for (uint32_t r = 0; r < run_count; r++)
                            mft_referenced += runs[r].length;
                    }
                }
            }
            offset += attr->length;
            if (offset >= NXFS_MFT_RECORD_SIZE) break;
        }
    }

    if (bitmap_used > mft_referenced) {
        report->orphans = bitmap_used - mft_referenced;
        report->total_errors += report->orphans;
    }

    LOG_DEBUG("Orphans: %lu (bitmap=%lu, mft_ref=%lu)",
              (unsigned long)report->orphans,
              (unsigned long)bitmap_used,
              (unsigned long)mft_referenced);

    return 0;
}

int fs_validate_journal(nxfs_volume_t *vol, fs_validate_report_t *report)
{
    if (!vol || !vol->journal) return 0;

    njn_header_t *hdr = vol->journal->header;
    if (hdr->magic != NJN_MAGIC) {
        report->journal_errors++;
        report->total_errors++;
        LOG_ERROR("Journal magic mismatch");
        return -1;
    }

    /* Verify committed_txid <= next_txid */
    if (hdr->committed_txid > hdr->next_txid) {
        report->journal_errors++;
        report->total_errors++;
        LOG_ERROR("Journal committed_txid > next_txid");
    }

    /* Verify head/tail offsets are within data area */
    if (hdr->head_offset > vol->journal->data_area_size) {
        report->journal_errors++;
        report->total_errors++;
        LOG_ERROR("Journal head_offset out of range");
    }
    if (hdr->tail_offset > vol->journal->data_area_size) {
        report->journal_errors++;
        report->total_errors++;
        LOG_ERROR("Journal tail_offset out of range");
    }

    LOG_DEBUG("Journal: txid=%lu committed=%lu head=%lu tail=%lu",
              (unsigned long)hdr->next_txid,
              (unsigned long)hdr->committed_txid,
              (unsigned long)hdr->head_offset,
              (unsigned long)hdr->tail_offset);

    return 0;
}

void fs_validate_print_report(const fs_validate_report_t *report)
{
    fprintf(stderr, "\n  Filesystem Validation Report:\n");
    fprintf(stderr, "  MFT records scanned: %lu\n", (unsigned long)report->mft_records_scanned);
    fprintf(stderr, "  MFT corrupt:         %lu\n", (unsigned long)report->mft_corrupt);
    fprintf(stderr, "  Attrs invalid:       %lu\n", (unsigned long)report->attrs_invalid);
    fprintf(stderr, "  Data runs invalid:   %lu\n", (unsigned long)report->data_runs_invalid);
    fprintf(stderr, "  Cross-links:         %lu\n", (unsigned long)report->cross_links);
    fprintf(stderr, "  Orphans:             %lu\n", (unsigned long)report->orphans);
    fprintf(stderr, "  Bitmap errors:       %lu\n", (unsigned long)report->bitmap_errors);
    fprintf(stderr, "  Directory errors:    %lu\n", (unsigned long)report->directory_errors);
    fprintf(stderr, "  Index errors:        %lu\n", (unsigned long)report->index_errors);
    fprintf(stderr, "  Journal errors:      %lu\n", (unsigned long)report->journal_errors);
    fprintf(stderr, "  Total errors:        %lu\n", (unsigned long)report->total_errors);
}

uint64_t fs_validate_total_errors(const fs_validate_report_t *report)
{
    return report->total_errors;
}
