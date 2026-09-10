/*
 * nacl.c - NACL Permission Database (STEP 3.11)
 */

#include "nxfs/nacl.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

static uint32_t nacl_calc_checksum(const nacl_header_t *hdr, const nacl_ace_t *aces, uint32_t count)
{
    uint32_t crc = 0;
    crc = nxfs_crc32c(crc, hdr, sizeof(nacl_header_t) - 4);
    if (aces && count > 0)
        crc = nxfs_crc32c(crc, aces, count * sizeof(nacl_ace_t));
    return crc;
}

nxfs_status_t nacl_open(nacl_handle_t *nacl, void *data, uint32_t size)
{
    if (!nacl || !data)
        return NXFS_ERR_INVAL;

    memset(nacl, 0, sizeof(nacl_handle_t));

    nacl->header = (nacl_header_t *)data;
    if (nacl->header->magic != NACL_MAGIC) {
        /* Initialize new NACL */
        memset(data, 0, size);
        nacl->header = (nacl_header_t *)data;
        nacl->header->magic = NACL_MAGIC;
        nacl->header->version_major = 1;
        nacl->header->version_minor = 0;
        nacl->header->max_aces = (size - sizeof(nacl_header_t)) / sizeof(nacl_ace_t);
    }

    nacl->aces = (nacl_ace_t *)((uint8_t *)data + sizeof(nacl_header_t));
    nacl->ace_count = nacl->header->ace_count;

    return NXFS_OK;
}

nxfs_status_t nacl_close(nacl_handle_t *nacl)
{
    if (!nacl)
        return NXFS_ERR_INVAL;

    nacl->header = NULL;
    nacl->aces = NULL;
    nacl->ace_count = 0;

    return NXFS_OK;
}

nxfs_status_t nacl_add_ace(nacl_handle_t *nacl, nacl_perm_type_t type,
                            uint32_t access_mask, uint32_t user_id)
{
    if (!nacl)
        return NXFS_ERR_INVAL;

    if (nacl->ace_count >= nacl->header->max_aces)
        return NXFS_ERR_NOSPACE;

    nacl_ace_t *ace = &nacl->aces[nacl->ace_count];
    ace->perm_type = (uint32_t)type;
    ace->access_mask = access_mask;
    ace->user_id = user_id;
    ace->flags = 0;
    ace->inherit_flags = 0;

    nacl->ace_count++;
    nacl->header->ace_count = nacl->ace_count;
    nacl->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nacl_remove_ace(nacl_handle_t *nacl, uint32_t index)
{
    if (!nacl || index >= nacl->ace_count)
        return NXFS_ERR_INVAL;

    for (uint32_t i = index; i < nacl->ace_count - 1; i++)
        nacl->aces[i] = nacl->aces[i + 1];

    nacl->ace_count--;
    nacl->header->ace_count = nacl->ace_count;
    nacl->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nacl_check_permission(nacl_handle_t *nacl, uint32_t user_id,
                                     uint32_t access_mask, nxfs_bool_t *allowed)
{
    if (!nacl || !allowed)
        return NXFS_ERR_INVAL;

    *allowed = NXFS_FALSE;

    /* Check ACEs in order */
    for (uint32_t i = 0; i < nacl->ace_count; i++) {
        nacl_ace_t *ace = &nacl->aces[i];

        if (ace->user_id == user_id || ace->user_id == 0xFFFFFFFF) {
            if (ace->access_mask & access_mask) {
                if (ace->perm_type == NXFS_PERM_ALLOW) {
                    *allowed = NXFS_TRUE;
                } else if (ace->perm_type == NXFS_PERM_DENY) {
                    *allowed = NXFS_FALSE;
                    return NXFS_OK;
                }
            }
        }
    }

    return NXFS_OK;
}

nxfs_status_t nacl_serialize(nacl_handle_t *nacl, void *buf, uint32_t *size)
{
    if (!nacl || !buf || !size)
        return NXFS_ERR_INVAL;

    uint32_t total = sizeof(nacl_header_t) + nacl->ace_count * sizeof(nacl_ace_t);
    if (*size < total)
        return NXFS_ERR_BUFFER_TOO_SMALL;

    memcpy(buf, nacl->header, sizeof(nacl_header_t));
    memcpy((uint8_t *)buf + sizeof(nacl_header_t), nacl->aces,
           nacl->ace_count * sizeof(nacl_ace_t));

    nacl_header_t *out = (nacl_header_t *)buf;
    out->checksum = nacl_calc_checksum(out, (nacl_ace_t *)((uint8_t *)buf + sizeof(nacl_header_t)),
                                       out->ace_count);

    *size = total;
    return NXFS_OK;
}
