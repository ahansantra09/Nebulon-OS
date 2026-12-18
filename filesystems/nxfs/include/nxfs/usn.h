/*
 * usn.h - USN Change Journal (STEP 3.13)
 *
 * Tracks all file changes for incremental backup.
 */

#ifndef NXFS_USN_H
#define NXFS_USN_H

#include "nxfs_types.h"

/* USN reason flags */
#define USN_REASON_DATA_OVERWRITE    0x00000001
#define USN_REASON_EA_CHANGE         0x00000002
#define USN_REASON_SECURITY_CHANGE   0x00000004
#define USN_REASON_RENAME_OLD_NAME   0x00000008
#define USN_REASON_RENAME_NEW_NAME   0x00000010
#define USN_REASON_INDEXABLE_CHANGE   0x00000020
#define USN_REASON_LINK              0x00000040
#define USN_REASON_UNLINK            0x00000080
#define USN_REASON_STREAM_CHANGE     0x00000100
#define USN_REASON_TRANSACTED_CHANGE 0x00000200
#define USN_REASON_INTEGRITY_CHANGE  0x00000400
#define USN_REASON_DESIRED_CHANGE    0x00000800
#define USN_REASON_REPARSE_POINT_CHANGE 0x00001000
#define USN_REASON_COMPRESSION_CHANGE   0x00002000
#define USN_REASON_ENCRYPTION_CHANGE    0x00004000
#define USN_REASON_SPARSE_FILE_CHANGE   0x00008000
#define USN_REASON_HARD_LINK_CHANGE     0x00010000
#define USN_REASON_FILE_CREATE          0x00020000
#define USN_REASON_FILE_DELETE          0x00040000
#define USN_REASON_CLOSE               0x80000000

/* USN record */
typedef struct {
    uint32_t    record_length;
    uint32_t    major_version;
    uint32_t    minor_version;
    nxfs_inode_t file_ref;
    nxfs_inode_t parent_ref;
    uint64_t    usn;
    nxfs_timestamp_t timestamp;
    uint32_t    reason;
    uint32_t    source_info;
    uint32_t    file_attributes;
    uint16_t    file_name_length;
    wchar_t     file_name[1];  /* Variable length */
} nxfs_usn_record_t;

/* USN journal header */
typedef struct {
    uint32_t    magic;
    uint32_t    version;
    uint64_t    next_usn;
    uint32_t    record_count;
    uint32_t    max_records;
    uint32_t    flags;
    uint32_t    reserved;
} nxfs_usn_header_t;

#define USN_MAGIC 0x55534E4A  /* "USNJ" */

/* USN handle */
typedef struct {
    nxfs_usn_header_t  *header;
    void               *buffer;
    uint32_t            buffer_size;
    uint64_t            next_usn;
} nxfs_usn_handle_t;

/* USN operations */
nxfs_status_t nxfs_usn_open(nxfs_usn_handle_t *usn, void *data, uint32_t size);
nxfs_status_t nxfs_usn_close(nxfs_usn_handle_t *usn);
nxfs_status_t nxfs_usn_record_change(nxfs_usn_handle_t *usn, nxfs_inode_t file_ref,
                                      nxfs_inode_t parent_ref, uint32_t reason,
                                      const wchar_t *file_name, uint32_t name_len);
nxfs_status_t nxfs_usn_read_record(nxfs_usn_handle_t *usn, nxfs_usn_record_t **record,
                                    uint32_t *offset_inout);
void          nxfs_usn_reset(nxfs_usn_handle_t *usn);

#endif /* NXFS_USN_H */
