/*
 * security.h - Security Descriptor Engine (STEP 3.12)
 */

#ifndef NXFS_SECURITY_H
#define NXFS_SECURITY_H

#include "nacl.h"

/* Security descriptor */
typedef struct {
    uint32_t        revision;
    uint32_t        control;
    uint32_t        owner_offset;
    uint32_t        group_offset;
    uint32_t        sacl_offset;
    uint32_t        dacl_offset;
} nxfs_security_desc_t;

/* Security descriptor control flags */
#define NXFS_SD_OWNER_DEFAULTED     0x0001
#define NXFS_SD_GROUP_DEFAULTED     0x0002
#define NXFS_SD_DACL_DEFAULTED      0x0004
#define NXFS_SD_DACL_PRESENT        0x0008
#define NXFS_SD_DACL_AUTO_INHERIT   0x0010
#define NXFS_SD_SACL_DEFAULTED      0x0020
#define NXFS_SD_SACL_PRESENT        0x0040
#define NXFS_SD_SACL_AUTO_INHERIT   0x0080
#define NXFS_SD_DACL_PROTECTED      0x0100
#define NXFS_SD_SACL_PROTECTED      0x0200
#define NXFS_SD_SELF_RELATIVE       0x8000

/* Security descriptor handle */
typedef struct {
    nxfs_security_desc_t *desc;
    nacl_handle_t        *dacl;
    nacl_handle_t        *sacl;
    uint32_t              owner_id;
    uint32_t              group_id;
    void                 *buffer;
    uint32_t              buffer_size;
} nxfs_security_handle_t;

/* Security operations */
nxfs_status_t nxfs_security_create(nxfs_security_handle_t *sec, uint32_t owner, uint32_t group);
nxfs_status_t nxfs_security_open(nxfs_security_handle_t *sec, void *data, uint32_t size);
nxfs_status_t nxfs_security_close(nxfs_security_handle_t *sec);
nxfs_status_t nxfs_security_check_access(nxfs_security_handle_t *sec, uint32_t user_id,
                                          uint32_t access_mask, nxfs_bool_t *allowed);
nxfs_status_t nxfs_security_serialize(nxfs_security_handle_t *sec, void *buf, uint32_t *size);

#endif /* NXFS_SECURITY_H */
