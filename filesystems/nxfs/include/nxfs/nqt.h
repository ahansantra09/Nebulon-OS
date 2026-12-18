/*
 * nqt.h - NQT Quota Table (STEP 3.13)
 */

#ifndef NXFS_NQT_H
#define NXFS_NQT_H

#include "nxfs_types.h"

/* NQT header */
typedef struct {
    uint32_t        magic;          /* NQT_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        user_count;
    uint32_t        max_users;
    uint64_t        total_size;
    uint32_t        checksum;
    uint8_t         reserved[480];
} nqt_header_t;

/* Quota flags */
#define NQT_FLAG_HARD_LIMIT    0x01
#define NQT_FLAG_SOFT_LIMIT    0x02
#define NQT_FLAG_WARNING       0x04

/* Quota entry */
typedef struct {
    uint32_t        user_id;
    uint32_t        flags;
    uint64_t        used_bytes;
    uint64_t        hard_limit;
    uint64_t        soft_limit;
    uint64_t        warning_threshold;
    nxfs_timestamp_t last_access;
    uint8_t         reserved[24];
} nqt_entry_t;

/* NQT handle */
typedef struct {
    nqt_header_t   *header;
    nqt_entry_t    *entries;
    uint32_t        entry_count;
    nxfs_bool_t     dirty;
} nqt_handle_t;

/* NQT operations */
nxfs_status_t nqt_open(nqt_handle_t *nqt, void *data, uint32_t size);
nxfs_status_t nqt_close(nqt_handle_t *nqt);
nxfs_status_t nqt_get_quota(nqt_handle_t *nqt, uint32_t user_id, nqt_entry_t **entry);
nxfs_status_t nqt_set_quota(nqt_handle_t *nqt, uint32_t user_id,
                             uint64_t hard_limit, uint64_t soft_limit);
nxfs_status_t nqt_check_quota(nqt_handle_t *nqt, uint32_t user_id,
                                uint64_t size_needed, nxfs_bool_t *allowed);
nxfs_status_t nqt_update_usage(nqt_handle_t *nqt, uint32_t user_id, int64_t delta);
nxfs_status_t nqt_serialize(nqt_handle_t *nqt, void *buf, uint32_t *size);

#endif /* NXFS_NQT_H */
