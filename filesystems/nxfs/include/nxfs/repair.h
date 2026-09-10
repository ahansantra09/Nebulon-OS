/*
 * repair.h - NXFS Repair Tool & Defragmentation
 */

#ifndef NXFS_REPAIR_H
#define NXFS_REPAIR_H

#include "nxfs.h"
#include "recovery.h"

/* Repair flags */
#define NXFS_REPAIR_DRY_RUN      0x01
#define NXFS_REPAIR_VERBOSE      0x02
#define NXFS_REPAIR_AUTO_FIX     0x04
#define NXFS_REPAIR_FORCE        0x08

/* Repair report */
typedef struct {
    uint64_t    mft_corrupt;
    uint64_t    mft_fixed;
    uint64_t    index_corrupt;
    uint64_t    index_fixed;
    uint64_t    bitmap_corrupt;
    uint64_t    bitmap_fixed;
    uint64_t    journal_errors;
    uint64_t    journal_fixed;
    uint32_t    cross_links_found;
    uint32_t    orphans_found;
    uint32_t    data_runs_invalid;
    uint32_t    attrs_invalid;
    uint32_t    total_errors;
    uint32_t    total_fixed;
} nxfs_repair_report_t;

/* Defragmentation report */
typedef struct {
    uint32_t    extent_count;
    uint64_t    total_clusters;
    uint64_t    contiguous_clusters;
} nxfs_frag_report_t;

/* Repair operations */
nxfs_status_t nxfs_repair_check(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_fix(nxfs_volume_t *vol, uint32_t flags,
                               nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_mft(nxfs_volume_t *vol, uint32_t flags,
                               nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_index(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_bitmap(nxfs_volume_t *vol, uint32_t flags,
                                  nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_data_runs(nxfs_volume_t *vol, uint32_t flags,
                                     nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_cross_links(nxfs_volume_t *vol, uint32_t flags,
                                       nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_orphans(nxfs_volume_t *vol, uint32_t flags,
                                   nxfs_repair_report_t *report);
nxfs_status_t nxfs_repair_attrs(nxfs_volume_t *vol, uint32_t flags,
                                 nxfs_repair_report_t *report);

/* Checkpoint for rollback */
typedef struct {
    uint8_t     *bitmap_snapshot;
    uint64_t     bitmap_size;
    uint64_t     record_count;
} nxfs_repair_checkpoint_t;

nxfs_status_t nxfs_repair_checkpoint_save(nxfs_volume_t *vol, nxfs_repair_checkpoint_t *cp);
nxfs_status_t nxfs_repair_checkpoint_restore(nxfs_volume_t *vol, nxfs_repair_checkpoint_t *cp);
void          nxfs_repair_checkpoint_free(nxfs_repair_checkpoint_t *cp);

/* Defragmentation operations */
nxfs_status_t nxfs_defrag_file(nxfs_volume_t *vol, const char *path);
nxfs_status_t nxfs_defrag_info(nxfs_volume_t *vol, const char *path, nxfs_frag_report_t *frag_report);

#endif /* NXFS_REPAIR_H */
