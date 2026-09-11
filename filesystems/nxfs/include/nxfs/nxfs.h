/*
 * nxfs.h - NXFS Core Structures (STEP 3.6)
 *
 * Defines the core on-disk structures: MFT records,
 * attributes, extents, and the master file table.
 */

#ifndef NXFS_NXFS_H
#define NXFS_NXFS_H

#include "nxfs_types.h"
#include "nvl.h"
#include "nmt.h"
#include "bitmap.h"
#include "njn.h"
#include "cache.h"
#include "lock.h"
#include "usn.h"
#include "mutex.h"

/* MFT Record size */
#define NXFS_MFT_RECORD_SIZE    1024

/* MFT Record flags */
#define MFT_FLAG_IN_USE         0x01
#define MFT_FLAG_DIRECTORY      0x02
#define MFT_FLAG_HIDDEN         0x04
#define MFT_FLAG_SYSTEM         0x08
#define MFT_FLAG_READONLY       0x10
#define MFT_FLAG_COMPRESSED     0x20
#define MFT_FLAG_ENCRYPTED      0x40
#define MFT_FLAG_SPARSE         0x80

/* MFT record header */
typedef struct {
    uint32_t        magic;          /* "FILE" */
    uint16_t        update_seq_offset;
    uint16_t        update_seq_size;
    uint64_t        log_seq;
    uint16_t        sequence;
    uint16_t        hard_link_count;
    uint16_t        attrs_offset;
    uint16_t        flags;          /* MFT_FLAG_* */
    uint32_t        bytes_used;
    uint32_t        bytes_allocated;
    uint64_t        base_mft_record;
    uint16_t        next_attr_id;
    uint16_t        reserved;
    uint32_t        mft_record_num;
    uint32_t        checksum;       /* Optional */
} mft_record_header_t;

/* Attribute types */
typedef enum {
    ATTR_END             = 0xFFFFFFFF,
    ATTR_STANDARD_INFO   = 0x00000010,
    ATTR_FILE_NAME       = 0x00000030,
    ATTR_OBJECT_ID       = 0x00000040,
    ATTR_SECURITY_DESC   = 0x00000050,
    ATTR_VOLUME_NAME     = 0x00000060,
    ATTR_VOLUME_INFO     = 0x00000070,
    ATTR_DATA            = 0x00000080,
    ATTR_INDEX_ROOT      = 0x00000090,
    ATTR_INDEX_ALLOC     = 0x000000A0,
    ATTR_BITMAP          = 0x000000B0,
    ATTR_REPARSE_POINT   = 0x000000C0,
    ATTR_EA_INFO         = 0x000000D0,
    ATTR_EA              = 0x000000E0,
    ATTR_SPARSE          = 0x00000100,
    ATTR_END_OF_ATTR     = 0xFFFFFFFF
} nxfs_attr_type_t;

/* Attribute header */
typedef struct {
    uint32_t        type;           /* nxfs_attr_type_t */
    uint32_t        length;         /* Total length including this header */
    uint8_t         non_resident;   /* 0 = resident, 1 = non-resident */
    uint8_t         name_length;
    uint16_t        name_offset;
    uint16_t        flags;
    uint16_t        attribute_id;
} nxfs_attr_header_t;

/* Standard Information attribute */
typedef struct {
    nxfs_timestamp_t creation_time;
    nxfs_timestamp_t modification_time;
    nxfs_timestamp_t mft_change_time;
    nxfs_timestamp_t access_time;
    uint32_t        file_attributes;
    uint32_t        reserved;
} nxfs_attr_standard_info_t;

/* File Name attribute */
typedef struct {
    nxfs_inode_t    parent_directory;
    nxfs_timestamp_t creation_time;
    nxfs_timestamp_t modification_time;
    nxfs_timestamp_t mft_change_time;
    nxfs_timestamp_t access_time;
    uint64_t        file_size;
    uint64_t        allocated_size;
    uint32_t        file_attributes;
    uint32_t        ea_length;
    uint32_t        filename_length;
    uint8_t         namespace;      /* 0 = POSIX, 1 = Win32, 2 = DOS */
    wchar_t         filename[1];    /* Variable length */
} nxfs_attr_filename_t;

/* Non-resident attribute header extension */
typedef struct {
    uint64_t        lowest_vcn;
    uint64_t        highest_vcn;
    uint16_t        data_runs_offset;
    uint16_t        compression_unit;
    uint32_t        reserved;
    uint64_t        allocated_size;
    uint64_t        data_size;
    uint64_t        initialized_size;
} nxfs_attr_nonres_header_t;

/* Data run (extent) */
typedef struct {
    int64_t         offset;         /* Cluster offset (can be negative) */
    uint64_t        length;         /* Length in clusters */
} nxfs_data_run_t;

/* Index entry header */
typedef struct {
    nxfs_inode_t    file_ref;       /* MFT record number */
    uint16_t        sequence;
    uint16_t        entry_length;
    uint16_t        filename_length;
    uint16_t        reserved;
} nxfs_index_entry_header_t;

/* Index root attribute (B+ tree root) */
typedef struct {
    uint32_t        index_type;     /* 0 = small index, 1 = large index */
    uint32_t        collation_rule;
    uint32_t        index_block_size;
    uint8_t         clusters_per_index_block;
    uint8_t         reserved[3];
} nxfs_index_root_header_t;

/* Index block header */
typedef struct {
    uint32_t        magic;          /* "INDX" */
    uint16_t        update_seq_offset;
    uint16_t        update_seq_size;
    uint64_t        log_seq;
    uint64_t        index_block_vcn;
    uint32_t        index_entry_offset;
    uint32_t        index_entry_length;
    uint32_t        allocated_size;
    uint32_t        flags;          /* 1 = leaf node */
} nxfs_index_block_header_t;

/* Root directory (root MFT record index) */
#define NXFS_ROOT_DIR_MFT    5

/* Well-known MFT record numbers */
#define NXFS_MFT_MFT         0
#define NXFS_MFT_MFT_MIRROR  1
#define NXFS_MFT_LOG_FILE    2
#define NXFS_MFT_VOLUME      3
#define NXFS_MFT_ATTR_DEF    4
#define NXFS_MFT_ROOT_DIR    5
#define NXFS_MFT_BITMAP      6
#define NXFS_MFT_BOOT        7
#define NXFS_MFT_BAD_CLUSTER 8
#define NXFS_MFT_SECURITY    9
#define NXFS_MFT_UPCASE      10
#define NXFS_MFT_EXTEND      11

/* NXFS volume handle */
typedef struct {
    nvl_volume_t       *volume;
    nmt_handle_t       *nmt;
    nxfs_bitmap_t      *bitmap;        /* Cluster allocation bitmap */
    njn_handle_t       *journal;       /* Journal for crash consistency */
    nxfs_cache_t       *cache;         /* LRU cache for MFT and data clusters */
    nxfs_lock_table_t  *lock_table;    /* File lock table */
    mft_record_header_t *mft_records;
    uint64_t            mft_record_count;
    nxfs_inode_t        root_inode;
    nxfs_usn_handle_t  *usn;
    void               *quota;
    void               *scratch_cluster; /* Reusable cluster-sized buffer for MFT I/O */
    nxfs_bool_t         mounted;
    uint32_t            user_id;        /* Current user ID (default 0 = root) */
    nxfs_mutex_t        mft_mutex;      /* Protects MFT read/write and scratch_cluster */
    nxfs_mutex_t        journal_mutex;  /* Protects journal operations */
    nxfs_mutex_t        bitmap_mutex;   /* Protects bitmap allocation */
    nxfs_mutex_t        cache_mutex;    /* Protects cache operations */
} nxfs_volume_t;

/* NXFS core operations */
nxfs_status_t nxfs_mount(nxfs_volume_t *vol, nvl_volume_t *nvl);
nxfs_status_t nxfs_unmount(nxfs_volume_t *vol);
nxfs_status_t nxfs_read_mft_record(nxfs_volume_t *vol, nxfs_inode_t inode,
                                    mft_record_header_t *record);
nxfs_status_t nxfs_write_mft_record(nxfs_volume_t *vol, nxfs_inode_t inode,
                                     const mft_record_header_t *record);
nxfs_inode_t  nxfs_alloc_inode(nxfs_volume_t *vol);
void          nxfs_free_inode(nxfs_volume_t *vol, nxfs_inode_t inode);

/* Attribute helpers */
nxfs_attr_header_t *nxfs_find_attr(mft_record_header_t *record, nxfs_attr_type_t type);
nxfs_status_t nxfs_add_attr(mft_record_header_t *record, nxfs_attr_type_t type,
                             const void *data, uint32_t data_size);
nxfs_status_t nxfs_add_attr_nr(mft_record_header_t *record, nxfs_attr_type_t type,
                                const void *data, uint32_t data_size);
nxfs_status_t nxfs_remove_attr(mft_record_header_t *record, nxfs_attr_type_t type);

/* Data run helpers */
nxfs_status_t nxfs_parse_data_runs(const uint8_t *run_data, uint32_t run_size,
                                    nxfs_data_run_t *runs, uint32_t *run_count);
uint64_t nxfs_data_run_cluster_count(const nxfs_data_run_t *runs, uint32_t run_count);

/* Journal helpers - wrap mutating operations in transactions */
nxfs_status_t nxfs_journal_begin(nxfs_volume_t *vol, nxfs_txid_t *txid);
nxfs_status_t nxfs_journal_record_mft(nxfs_volume_t *vol, nxfs_txid_t txid, nxfs_inode_t inode);
nxfs_status_t nxfs_journal_record_cluster(nxfs_volume_t *vol, nxfs_txid_t txid, nxfs_cluster_t cluster);
nxfs_status_t nxfs_journal_commit(nxfs_volume_t *vol, nxfs_txid_t txid);

#endif /* NXFS_NXFS_H */
