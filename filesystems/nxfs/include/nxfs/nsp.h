/*
 * nsp.h - NSP Snapshot Format (STEP 3.18)
 *
 * COW-based snapshot format supporting multiple chained snapshots.
 */

#ifndef NXFS_NSP_H
#define NXFS_NSP_H

#include "nxfs_types.h"

/* NSP header */
typedef struct {
    uint32_t        magic;          /* NSP_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        flags;
    nxfs_uuid_t     snapshot_uuid;
    char            name[64];
    char            description[256];
    nxfs_timestamp_t creation_time;
    nxfs_timestamp_t modified_time;
    uint64_t        base_txid;      /* Transaction ID at snapshot time */
    uint64_t        cow_log_offset; /* Offset to COW log entries */
    uint64_t        cow_log_count;  /* Number of COW entries */
    uint64_t        cow_log_capacity; /* Max COW entries that fit */
    uint64_t        data_size;
    uint32_t        checksum;
    uint8_t         reserved[376];
} nsp_header_t;

/* Snapshot flags */
#define NSP_FLAG_ACTIVE      0x01
#define NSP_FLAG_READ_ONLY   0x02
#define NSP_FLAG_SYSTEM      0x04

/* COW entry: records that original_cluster was saved to cow_cluster */
typedef struct {
    uint64_t        original_cluster;   /* Cluster number in the live volume */
    uint64_t        cow_cluster;        /* Cluster number in the COW area */
    uint64_t        inode;              /* Inode that owns this cluster */
    uint32_t        flags;              /* NSP_COW_FLAG_* */
    uint32_t        reserved;
} nsp_cow_entry_t;

/* COW entry flags */
#define NSP_COW_FLAG_DIRTY   0x01   /* Entry has been written (needs restore) */

/* Legacy snapshot entry (kept for binary compat) */
typedef struct {
    uint64_t        inode;
    uint64_t        cluster;
    uint32_t        flags;
    uint32_t        reserved;
} nsp_entry_t;

/* NSP handle */
typedef struct {
    nsp_header_t   *header;
    nsp_cow_entry_t *cow_entries;
    uint32_t        cow_count;
    void           *data;
    uint64_t        data_size;
    nxfs_bool_t     dirty;
} nsp_handle_t;

/* NSP operations */
nxfs_status_t nsp_open(nsp_handle_t *nsp, void *data, uint32_t size);
nxfs_status_t nsp_close(nsp_handle_t *nsp);
nxfs_status_t nsp_create_snapshot(nsp_handle_t *nsp, const char *name, const char *desc);
nxfs_status_t nsp_delete_snapshot(nsp_handle_t *nsp, const char *name);
nxfs_status_t nsp_list_snapshots(nsp_handle_t *nsp, char names[][64], uint32_t *count);
nxfs_status_t nsp_record_change(nsp_handle_t *nsp, nxfs_inode_t inode, uint64_t cluster);
nxfs_status_t nsp_add_cow_entry(nsp_handle_t *nsp, uint64_t original_cluster,
                                 uint64_t cow_cluster, nxfs_inode_t inode);
nxfs_status_t nsp_find_cow_entry(nsp_handle_t *nsp, uint64_t original_cluster,
                                  nsp_cow_entry_t **out);
nxfs_status_t nsp_serialize(nsp_handle_t *nsp, void *buf, uint32_t *size);

#endif /* NXFS_NSP_H */
