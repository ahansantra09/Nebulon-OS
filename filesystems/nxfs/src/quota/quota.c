/*
 * quota.c - Quota Manager (STEP 3.14)
 */

#include "nxfs/quota.h"
#include <string.h>

nxfs_status_t nxfs_quota_init(nxfs_quota_manager_t *qm, nxfs_volume_t *vol)
{
    if (!qm || !vol)
        return NXFS_ERR_INVAL;

    memset(qm, 0, sizeof(nxfs_quota_manager_t));
    qm->volume = vol;
    qm->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_quota_enable(nxfs_quota_manager_t *qm)
{
    if (!qm)
        return NXFS_ERR_INVAL;
    qm->enabled = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nxfs_quota_disable(nxfs_quota_manager_t *qm)
{
    if (!qm)
        return NXFS_ERR_INVAL;
    qm->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_quota_check(nxfs_quota_manager_t *qm, uint32_t user_id,
                                uint64_t size, nxfs_bool_t *allowed)
{
    if (!qm || !allowed)
        return NXFS_ERR_INVAL;

    if (!qm->enabled || !qm->nqt) {
        *allowed = NXFS_TRUE;
        return NXFS_OK;
    }

    return nqt_check_quota(qm->nqt, user_id, size, allowed);
}

nxfs_status_t nxfs_quota_update(nxfs_quota_manager_t *qm, uint32_t user_id, int64_t delta)
{
    if (!qm)
        return NXFS_ERR_INVAL;

    if (!qm->enabled || !qm->nqt)
        return NXFS_OK;

    return nqt_update_usage(qm->nqt, user_id, delta);
}

nxfs_status_t nxfs_quota_get_usage(nxfs_quota_manager_t *qm, uint32_t user_id, uint64_t *used)
{
    if (!qm || !used)
        return NXFS_ERR_INVAL;

    if (!qm->nqt) {
        *used = 0;
        return NXFS_OK;
    }

    nqt_entry_t *entry = NULL;
    nxfs_status_t st = nqt_get_quota(qm->nqt, user_id, &entry);
    if (st == NXFS_OK && entry)
        *used = entry->used_bytes;
    else
        *used = 0;

    return NXFS_OK;
}

nxfs_status_t nxfs_quota_set_limit(nxfs_quota_manager_t *qm, uint32_t user_id,
                                    uint64_t hard, uint64_t soft)
{
    if (!qm)
        return NXFS_ERR_INVAL;

    if (!qm->nqt)
        return NXFS_ERR_NOTSUPPORTED;

    return nqt_set_quota(qm->nqt, user_id, hard, soft);
}
