/*
 * snapshot.c - COW Snapshot Manager (STEP 3.19)
 *
 * Copy-on-Write snapshot implementation. Snapshots record the base txid
 * and maintain a COW log. Before writing a cluster that belongs to a
 * snapshot, the original content is saved to a COW area and logged.
 * Restore replays the COW log in reverse.
 */

#include "nxfs/snapshot.h"
#include "nxfs/bitmap.h"
#include <string.h>
#include <stdlib.h>

#define SNAP_COW_INODE  12
#define MAX_SNAPSHOTS   8

/* In-memory COW log entry for the snapshot manager */
typedef struct {
    uint64_t    original_cluster;
    uint64_t    cow_cluster;
    uint64_t    inode;
    uint32_t    flags;
} snap_cow_log_t;

/* Snapshot manager context stored in snapshot manager */
struct nxfs_snapshot_cow_ctx {
    nxfs_snapshot_manager_t *sm;
};

nxfs_status_t nxfs_snapshot_init(nxfs_snapshot_manager_t *sm, nxfs_volume_t *vol)
{
    if (!sm || !vol) return NXFS_ERR_INVAL;
    memset(sm, 0, sizeof(nxfs_snapshot_manager_t));
    sm->volume = vol;
    sm->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_snapshot_enable(nxfs_snapshot_manager_t *sm)
{
    if (!sm) return NXFS_ERR_INVAL;
    sm->enabled = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nxfs_snapshot_disable(nxfs_snapshot_manager_t *sm)
{
    if (!sm) return NXFS_ERR_INVAL;
    sm->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_snapshot_create(nxfs_snapshot_manager_t *sm, const char *name, const char *desc)
{
    if (!sm || !name) return NXFS_ERR_INVAL;
    if (!sm->enabled) return NXFS_ERR_NOTSUPPORTED;
    if (!sm->nsp) return NXFS_ERR_INVAL;

    nsp_header_t *hdr = sm->nsp->header;

    /* Record the current transaction ID as the snapshot base */
    hdr->base_txid = sm->volume->journal ? sm->volume->journal->header->next_txid : 0;

    /* Check for COW log overflow before creating */
    if (hdr->cow_log_capacity == 0)
        return NXFS_ERR_NOMEM;

    /* Create the snapshot in the NSP */
    nxfs_status_t st = nsp_create_snapshot(sm->nsp, name, desc);
    if (st != NXFS_OK)
        return st;

    return NXFS_OK;
}

nxfs_status_t nxfs_snapshot_delete(nxfs_snapshot_manager_t *sm, const char *name)
{
    if (!sm || !name) return NXFS_ERR_INVAL;
    if (!sm->nsp) return NXFS_ERR_INVAL;

    /* Free all COW clusters allocated for this snapshot */
    for (uint32_t i = 0; i < sm->nsp->cow_count; i++) {
        nsp_cow_entry_t *entry = &sm->nsp->cow_entries[i];
        if (entry->cow_cluster != 0 && sm->volume->bitmap) {
            nxfs_bitmap_free(sm->volume->bitmap, entry->cow_cluster);
        }
    }

    return nsp_delete_snapshot(sm->nsp, name);
}

nxfs_status_t nxfs_snapshot_list(nxfs_snapshot_manager_t *sm, char names[][64], uint32_t *count)
{
    if (!sm || !names || !count) return NXFS_ERR_INVAL;
    if (!sm->nsp) return NXFS_ERR_INVAL;
    return nsp_list_snapshots(sm->nsp, names, count);
}

nxfs_status_t nxfs_snapshot_restore(nxfs_snapshot_manager_t *sm, const char *name)
{
    if (!sm || !name) return NXFS_ERR_INVAL;
    if (!sm->nsp) return NXFS_ERR_INVAL;

    /* Verify the snapshot name matches */
    if (strcmp(sm->nsp->header->name, name) != 0)
        return NXFS_ERR_NOTFOUND;

    if (!(sm->nsp->header->flags & NSP_FLAG_ACTIVE))
        return NXFS_ERR_NOTFOUND;

    /* Replay COW log in reverse to restore original cluster contents */
    uint8_t *cluster_buf = (uint8_t *)malloc(NXFS_CLUSTER_SIZE);
    if (!cluster_buf)
        return NXFS_ERR_NOMEM;

    for (int32_t i = (int32_t)sm->nsp->cow_count - 1; i >= 0; i--) {
        nsp_cow_entry_t *entry = &sm->nsp->cow_entries[i];

        if (!(entry->flags & NSP_COW_FLAG_DIRTY))
            continue;

        if (entry->original_cluster == 0 || entry->cow_cluster == 0)
            continue;

        /* Read the original (saved) content from the COW cluster */
        nxfs_status_t st = nvl_read_cluster(sm->volume->volume,
                                             entry->cow_cluster, cluster_buf);
        if (st != NXFS_OK)
            continue;

        /* Write it back to the original cluster location */
        st = nvl_write_cluster(sm->volume->volume,
                                entry->original_cluster, cluster_buf);
        if (st != NXFS_OK)
            continue;

        /* Free the COW cluster */
        if (sm->volume->bitmap)
            nxfs_bitmap_free(sm->volume->bitmap, entry->cow_cluster);

        /* Mark entry as no longer dirty */
        entry->flags &= ~NSP_COW_FLAG_DIRTY;
    }

    free(cluster_buf);

    /* Reset COW log after restore */
    sm->nsp->cow_count = 0;
    sm->nsp->header->cow_log_count = 0;

    /* Reset root inode to force re-read */
    sm->volume->root_inode = NXFS_ROOT_DIR_MFT;

    return NXFS_OK;
}

nxfs_status_t nxfs_snapshot_record_change(nxfs_snapshot_manager_t *sm, nxfs_inode_t inode,
                                           uint64_t cluster)
{
    if (!sm) return NXFS_ERR_INVAL;
    if (!sm->enabled) return NXFS_OK;
    if (!sm->nsp) return NXFS_ERR_INVAL;
    if (!sm->nsp->header) return NXFS_ERR_INVAL;

    /* Only record changes if there's an active snapshot */
    if (!(sm->nsp->header->flags & NSP_FLAG_ACTIVE))
        return NXFS_OK;

    /* Check if this cluster is already in the COW log */
    nsp_cow_entry_t *existing = NULL;
    if (nsp_find_cow_entry(sm->nsp, cluster, &existing) == NXFS_OK) {
        return NXFS_OK;  /* Already COW'd */
    }

    /* Allocate a new cluster for the COW copy */
    uint64_t cow_cluster = 0;
    if (sm->volume->bitmap) {
        nxfs_status_t st = nxfs_bitmap_alloc(sm->volume->bitmap, &cow_cluster);
        if (st != NXFS_OK)
            return st;
    }

    /* Read the current cluster content and save it to the COW cluster */
    uint8_t *cluster_buf = (uint8_t *)malloc(NXFS_CLUSTER_SIZE);
    if (!cluster_buf)
        return NXFS_ERR_NOMEM;

    memset(cluster_buf, 0, NXFS_CLUSTER_SIZE);
    nvl_read_cluster(sm->volume->volume, cluster, cluster_buf);
    nvl_write_cluster(sm->volume->volume, cow_cluster, cluster_buf);
    free(cluster_buf);

    /* Add the COW entry */
    nxfs_status_t st = nsp_add_cow_entry(sm->nsp, cluster, cow_cluster, inode);

    /* Flush the NSP to disk */
    if (st == NXFS_OK && sm->volume->volume) {
        nvl_write_cluster(sm->volume->volume, SNAP_COW_INODE, sm->nsp->data);
    }

    return st;
}
