/*
 * quota.h - Quota Manager (STEP 3.14)
 */

#ifndef NXFS_QUOTA_H
#define NXFS_QUOTA_H

#include "nqt.h"
#include "nxfs.h"

/* Quota manager handle */
typedef struct {
    nxfs_volume_t  *volume;
    nqt_handle_t   *nqt;
    void           *nqt_data;
    nxfs_bool_t     enabled;
} nxfs_quota_manager_t;

/* Quota operations */
nxfs_status_t nxfs_quota_init(nxfs_quota_manager_t *qm, nxfs_volume_t *vol);
nxfs_status_t nxfs_quota_enable(nxfs_quota_manager_t *qm);
nxfs_status_t nxfs_quota_disable(nxfs_quota_manager_t *qm);
nxfs_status_t nxfs_quota_check(nxfs_quota_manager_t *qm, uint32_t user_id,
                                uint64_t size, nxfs_bool_t *allowed);
nxfs_status_t nxfs_quota_update(nxfs_quota_manager_t *qm, uint32_t user_id, int64_t delta);
nxfs_status_t nxfs_quota_get_usage(nxfs_quota_manager_t *qm, uint32_t user_id, uint64_t *used);
nxfs_status_t nxfs_quota_set_limit(nxfs_quota_manager_t *qm, uint32_t user_id,
                                    uint64_t hard, uint64_t soft);

#endif /* NXFS_QUOTA_H */
