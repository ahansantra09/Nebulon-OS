/*
 * fs_validator.h - Filesystem structure validator
 *
 * Performs deep validation of all on-disk structures:
 * MFT records, attributes, data runs, bitmap, directories,
 * journal consistency, and cross-references.
 */

#ifndef NXFS_FS_VALIDATOR_H
#define NXFS_FS_VALIDATOR_H

#include "nxfs/nxfs.h"
#include "nxfs/bitmap.h"
#include "nxfs/nmt.h"

typedef struct {
    uint64_t    mft_records_scanned;
    uint64_t    mft_corrupt;
    uint64_t    attrs_invalid;
    uint64_t    data_runs_invalid;
    uint64_t    data_runs_out_of_range;
    uint64_t    cross_links;
    uint64_t    orphans;
    uint64_t    bitmap_errors;
    uint64_t    directory_errors;
    uint64_t    index_errors;
    uint64_t    journal_errors;
    uint64_t    total_errors;
} fs_validate_report_t;

/* Full filesystem validation */
int fs_validate(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate bitmap consistency (every cluster referenced by MFT is marked used) */
int fs_validate_bitmap(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate all MFT records and their attributes */
int fs_validate_mft(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate directory indexes */
int fs_validate_directories(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate no cross-linked clusters */
int fs_validate_no_cross_links(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate no orphan clusters */
int fs_validate_no_orphans(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Validate journal consistency */
int fs_validate_journal(nxfs_volume_t *vol, fs_validate_report_t *report);

/* Print validation report */
void fs_validate_print_report(const fs_validate_report_t *report);

/* Returns total_errors */
uint64_t fs_validate_total_errors(const fs_validate_report_t *report);

#endif /* NXFS_FS_VALIDATOR_H */
