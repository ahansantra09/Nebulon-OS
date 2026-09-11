/*
 * recovery.h - Crash Recovery Engine (STEP 3.10)
 */

#ifndef NXFS_RECOVERY_H
#define NXFS_RECOVERY_H

#include "nxfs.h"
#include "njn.h"

/* Recovery state */
typedef enum {
    RECOVERY_CLEAN = 0,
    RECOVERY_JOURNAL_REPLAY,
    RECOVERY_MFT_REPAIR,
    RECOVERY_BITMAP_REPAIR,
    RECOVERY_INDEX_REPAIR,
    RECOVERY_COMPLETE,
    RECOVERY_FAILED
} nxfs_recovery_state_t;

/* Recovery report */
typedef struct {
    nxfs_recovery_state_t state;
    uint64_t    transactions_replayed;
    uint64_t    records_repaired;
    uint64_t    records_corrupt;
    uint64_t    mft_corrupt;
    uint64_t    mft_fixed;
    uint64_t    index_corrupt;
    uint64_t    index_fixed;
    uint64_t    bitmap_corrupt;
    uint64_t    bitmap_fixed;
    uint64_t    journal_errors;
    uint64_t    journal_fixed;
    uint32_t    errors_found;
    uint32_t    errors_fixed;
    uint32_t    total_errors;
    uint32_t    total_fixed;
} nxfs_recovery_report_t;

/* Recovery operations */
nxfs_status_t nxfs_recovery_check(nxfs_volume_t *vol, nxfs_recovery_report_t *report);
nxfs_status_t nxfs_recovery_replay_journal(njn_handle_t *njn, nxfs_recovery_report_t *report);
nxfs_status_t nxfs_recovery_repair_mft(nxfs_volume_t *vol, nxfs_recovery_report_t *report);
nxfs_status_t nxfs_recovery_repair_bitmap(nxfs_volume_t *vol, nxfs_recovery_report_t *report);
nxfs_status_t nxfs_recovery_repair_index(nxfs_volume_t *vol, nxfs_inode_t inode,
                                          nxfs_recovery_report_t *report);
nxfs_status_t nxfs_recovery_full(nxfs_volume_t *vol, nxfs_recovery_report_t *report);

#endif /* NXFS_RECOVERY_H */
