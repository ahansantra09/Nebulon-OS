/*
 * nacl.h - NACL Permission Database (STEP 3.11)
 *
 * Nebulon Access Control List storage.
 */

#ifndef NXFS_NACL_H
#define NXFS_NACL_H

#include "nxfs_types.h"

/* NACL header */
typedef struct {
    uint32_t        magic;          /* NACL_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        ace_count;      /* Access Control Entry count */
    uint32_t        max_aces;
    uint64_t        total_size;
    uint32_t        checksum;
    uint8_t         reserved[480];
} nacl_header_t;

/* Permission types */
typedef enum {
    NXFS_PERM_ALLOW     = 0,
    NXFS_PERM_DENY      = 1,
    NXFS_PERM_AUDIT     = 2,
    NXFS_PERM_ALARM     = 3
} nacl_perm_type_t;

/* Access mask bits */
#define NXFS_ACCESS_READ_DATA        0x0001
#define NXFS_ACCESS_WRITE_DATA       0x0002
#define NXFS_ACCESS_APPEND_DATA      0x0004
#define NXFS_ACCESS_READ_EA          0x0008
#define NXFS_ACCESS_WRITE_EA         0x0010
#define NXFS_ACCESS_EXECUTE          0x0020
#define NXFS_ACCESS_DELETE_CHILD     0x0040
#define NXFS_ACCESS_READ_ATTRIBUTES  0x0080
#define NXFS_ACCESS_WRITE_ATTRIBUTES 0x0100
#define NXFS_ACCESS_DELETE           0x0200
#define NXFS_ACCESS_READ_CONTROL     0x0400
#define NXFS_ACCESS_WRITE_DAC        0x0800
#define NXFS_ACCESS_WRITE_OWNER      0x1000
#define NXFS_ACCESS_SYNCHRONIZE      0x2000
#define NXFS_ACCESS_FULL_CONTROL     0x1FFFF

/* Access Control Entry */
typedef struct {
    uint32_t        perm_type;      /* nacl_perm_type_t */
    uint32_t        access_mask;    /* NXFS_ACCESS_* */
    uint32_t        flags;
    uint32_t        user_id;        /* 0 = owner, 1 = group, 2 = everyone */
    uint32_t        inherit_flags;
    uint8_t         reserved[12];
} nacl_ace_t;

/* NACL handle */
typedef struct {
    nacl_header_t  *header;
    nacl_ace_t     *aces;
    uint32_t        ace_count;
    nxfs_bool_t     dirty;
} nacl_handle_t;

/* NACL operations */
nxfs_status_t nacl_open(nacl_handle_t *nacl, void *data, uint32_t size);
nxfs_status_t nacl_close(nacl_handle_t *nacl);
nxfs_status_t nacl_add_ace(nacl_handle_t *nacl, nacl_perm_type_t type,
                            uint32_t access_mask, uint32_t user_id);
nxfs_status_t nacl_remove_ace(nacl_handle_t *nacl, uint32_t index);
nxfs_status_t nacl_check_permission(nacl_handle_t *nacl, uint32_t user_id,
                                     uint32_t access_mask, nxfs_bool_t *allowed);
nxfs_status_t nacl_serialize(nacl_handle_t *nacl, void *buf, uint32_t *size);

#endif /* NXFS_NACL_H */
