/*
 * snapshot.h - COW Snapshot Manager (STEP 3.19)
 */

#ifndef NXFS_SNAPSHOT_H
#define NXFS_SNAPSHOT_H

#include "nsp.h"
#include "nxfs.h"

/* Snapshot manager handle */
typedef struct {
    nxfs_volume_t  *volume;
    nsp_handle_t   *nsp;
    nxfs_bool_t     enabled;
} nxfs_snapshot_manager_t;

/* Snapshot operations */
nxfs_status_t nxfs_snapshot_init(nxfs_snapshot_manager_t *sm, nxfs_volume_t *vol);
nxfs_status_t nxfs_snapshot_enable(nxfs_snapshot_manager_t *sm);
nxfs_status_t nxfs_snapshot_disable(nxfs_snapshot_manager_t *sm);
nxfs_status_t nxfs_snapshot_create(nxfs_snapshot_manager_t *sm, const char *name, const char *desc);
nxfs_status_t nxfs_snapshot_delete(nxfs_snapshot_manager_t *sm, const char *name);
nxfs_status_t nxfs_snapshot_list(nxfs_snapshot_manager_t *sm, char names[][64], uint32_t *count);
nxfs_status_t nxfs_snapshot_restore(nxfs_snapshot_manager_t *sm, const char *name);
nxfs_status_t nxfs_snapshot_record_change(nxfs_snapshot_manager_t *sm, nxfs_inode_t inode,
                                           uint64_t cluster);

#endif /* NXFS_SNAPSHOT_H */
