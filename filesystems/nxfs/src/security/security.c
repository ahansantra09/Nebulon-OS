/*
 * security.c - Security Descriptor Engine (STEP 3.12)
 */

#include "nxfs/security.h"
#include <string.h>
#include <stdlib.h>

nxfs_status_t nxfs_security_create(nxfs_security_handle_t *sec, uint32_t owner, uint32_t group)
{
    if (!sec)
        return NXFS_ERR_INVAL;

    memset(sec, 0, sizeof(nxfs_security_handle_t));

    sec->buffer_size = sizeof(nxfs_security_desc_t) + 256;
    sec->buffer = malloc(sec->buffer_size);
    if (!sec->buffer)
        return NXFS_ERR_NOMEM;

    sec->desc = (nxfs_security_desc_t *)sec->buffer;
    sec->desc->revision = 1;
    sec->desc->control = NXFS_SD_SELF_RELATIVE;
    sec->owner_id = owner;
    sec->group_id = group;

    return NXFS_OK;
}

nxfs_status_t nxfs_security_open(nxfs_security_handle_t *sec, void *data, uint32_t size)
{
    if (!sec || !data)
        return NXFS_ERR_INVAL;

    memset(sec, 0, sizeof(nxfs_security_handle_t));

    sec->buffer = data;
    sec->buffer_size = size;
    sec->desc = (nxfs_security_desc_t *)data;

    if (sec->desc->revision != 1)
        return NXFS_ERR_BADVERSION;

    /* Parse DACL if present */
    if (sec->desc->control & NXFS_SD_DACL_PRESENT) {
        sec->dacl = (nacl_handle_t *)malloc(sizeof(nacl_handle_t));
        if (sec->dacl) {
            void *dacl_data = (uint8_t *)data + sec->desc->dacl_offset;
            nacl_open(sec->dacl, dacl_data, size - sec->desc->dacl_offset);
        }
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_security_close(nxfs_security_handle_t *sec)
{
    if (!sec)
        return NXFS_ERR_INVAL;

    if (sec->dacl) {
        nacl_close(sec->dacl);
        free(sec->dacl);
        sec->dacl = NULL;
    }

    if (sec->sacl) {
        nacl_close(sec->sacl);
        free(sec->sacl);
        sec->sacl = NULL;
    }

    sec->desc = NULL;
    sec->buffer = NULL;

    return NXFS_OK;
}

nxfs_status_t nxfs_security_check_access(nxfs_security_handle_t *sec, uint32_t user_id,
                                          uint32_t access_mask, nxfs_bool_t *allowed)
{
    if (!sec || !allowed)
        return NXFS_ERR_INVAL;

    if (!sec->dacl) {
        /* No DACL = everyone has access */
        *allowed = NXFS_TRUE;
        return NXFS_OK;
    }

    return nacl_check_permission(sec->dacl, user_id, access_mask, allowed);
}

nxfs_status_t nxfs_security_serialize(nxfs_security_handle_t *sec, void *buf, uint32_t *size)
{
    if (!sec || !buf || !size)
        return NXFS_ERR_INVAL;

    uint32_t total = sizeof(nxfs_security_desc_t);
    uint32_t dacl_size = 0;
    uint32_t sacl_size = 0;

    if (sec->dacl) {
        nacl_serialize(sec->dacl, (uint8_t *)buf + total, &dacl_size);
        sec->desc->dacl_offset = total;
        sec->desc->control |= NXFS_SD_DACL_PRESENT;
        total += dacl_size;
    }

    if (sec->sacl) {
        nacl_serialize(sec->sacl, (uint8_t *)buf + total, &sacl_size);
        sec->desc->sacl_offset = total;
        sec->desc->control |= NXFS_SD_SACL_PRESENT;
        total += sacl_size;
    }

    if (total > *size)
        return NXFS_ERR_BUFFER_TOO_SMALL;

    sec->desc->owner_offset = sec->dacl ? sec->desc->dacl_offset : 0;
    sec->desc->group_offset = 0;

    memcpy(buf, sec->desc, sizeof(nxfs_security_desc_t));
    *size = total;

    return NXFS_OK;
}
