/*
 * nqt.c - NQT Quota Table (STEP 3.13)
 *
 * Production improvements:
 *  - CRC32c checksum instead of weak additive checksum
 *  - Soft limit enforcement
 *  - Entry count bounds checking
 */

#include "nxfs/nqt.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

static uint32_t nqt_calc_checksum(const nqt_header_t *hdr, const nqt_entry_t *entries, uint32_t count)
{
    uint32_t crc = 0;
    crc = nxfs_crc32c(crc, hdr, sizeof(nqt_header_t) - 4);
    if (entries && count > 0)
        crc = nxfs_crc32c(crc, entries, count * sizeof(nqt_entry_t));
    return crc;
}

nxfs_status_t nqt_open(nqt_handle_t *nqt, void *data, uint32_t size)
{
    if (!nqt || !data)
        return NXFS_ERR_INVAL;

    memset(nqt, 0, sizeof(nqt_handle_t));

    nqt->header = (nqt_header_t *)data;
    if (nqt->header->magic != NQT_MAGIC) {
        memset(data, 0, size);
        nqt->header = (nqt_header_t *)data;
        nqt->header->magic = NQT_MAGIC;
        nqt->header->version_major = 1;
        nqt->header->version_minor = 0;
        nqt->header->max_users = (size - sizeof(nqt_header_t)) / sizeof(nqt_entry_t);
    }

    nqt->entries = (nqt_entry_t *)((uint8_t *)data + sizeof(nqt_header_t));
    nqt->entry_count = nqt->header->user_count;

    return NXFS_OK;
}

nxfs_status_t nqt_close(nqt_handle_t *nqt)
{
    if (!nqt)
        return NXFS_ERR_INVAL;

    nqt->header = NULL;
    nqt->entries = NULL;
    nqt->entry_count = 0;

    return NXFS_OK;
}

nxfs_status_t nqt_get_quota(nqt_handle_t *nqt, uint32_t user_id, nqt_entry_t **entry)
{
    if (!nqt || !entry)
        return NXFS_ERR_INVAL;

    for (uint32_t i = 0; i < nqt->entry_count; i++) {
        if (nqt->entries[i].user_id == user_id) {
            *entry = &nqt->entries[i];
            return NXFS_OK;
        }
    }

    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nqt_set_quota(nqt_handle_t *nqt, uint32_t user_id,
                             uint64_t hard_limit, uint64_t soft_limit)
{
    if (!nqt)
        return NXFS_ERR_INVAL;

    if (nqt->entry_count >= nqt->header->max_users)
        return NXFS_ERR_NOSPACE;

    /* Find existing or add new */
    nqt_entry_t *entry = NULL;
    for (uint32_t i = 0; i < nqt->entry_count; i++) {
        if (nqt->entries[i].user_id == user_id) {
            entry = &nqt->entries[i];
            break;
        }
    }

    if (!entry) {
        entry = &nqt->entries[nqt->entry_count++];
        memset(entry, 0, sizeof(nqt_entry_t));
        entry->user_id = user_id;
        nqt->header->user_count = nqt->entry_count;
    }

    entry->hard_limit = hard_limit;
    entry->soft_limit = soft_limit;
    entry->flags = NQT_FLAG_HARD_LIMIT | NQT_FLAG_SOFT_LIMIT;
    nqt->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nqt_check_quota(nqt_handle_t *nqt, uint32_t user_id,
                                uint64_t size_needed, nxfs_bool_t *allowed)
{
    if (!nqt || !allowed)
        return NXFS_ERR_INVAL;

    *allowed = NXFS_TRUE;

    nqt_entry_t *entry = NULL;
    nqt_get_quota(nqt, user_id, &entry);

    if (!entry)
        return NXFS_OK;  /* No quota = unlimited */

    if ((entry->flags & NQT_FLAG_HARD_LIMIT) &&
        entry->used_bytes + size_needed > entry->hard_limit) {
        *allowed = NXFS_FALSE;
        return NXFS_OK;
    }

    if ((entry->flags & NQT_FLAG_SOFT_LIMIT) &&
        entry->used_bytes + size_needed > entry->soft_limit &&
        entry->soft_limit > 0) {
        entry->flags |= NQT_FLAG_WARNING;
    }

    return NXFS_OK;
}

nxfs_status_t nqt_update_usage(nqt_handle_t *nqt, uint32_t user_id, int64_t delta)
{
    if (!nqt)
        return NXFS_ERR_INVAL;

    nqt_entry_t *entry = NULL;
    nqt_get_quota(nqt, user_id, &entry);

    if (!entry)
        return NXFS_ERR_NOTFOUND;

    if (delta < 0 && (uint64_t)(-delta) > entry->used_bytes)
        entry->used_bytes = 0;
    else
        entry->used_bytes += delta;

    nqt->dirty = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nqt_serialize(nqt_handle_t *nqt, void *buf, uint32_t *size)
{
    if (!nqt || !buf || !size)
        return NXFS_ERR_INVAL;

    uint32_t total = sizeof(nqt_header_t) + nqt->entry_count * sizeof(nqt_entry_t);
    if (*size < total)
        return NXFS_ERR_BUFFER_TOO_SMALL;

    memcpy(buf, nqt->header, sizeof(nqt_header_t));
    memcpy((uint8_t *)buf + sizeof(nqt_header_t), nqt->entries,
           nqt->entry_count * sizeof(nqt_entry_t));

    nqt_header_t *out = (nqt_header_t *)buf;
    out->checksum = nqt_calc_checksum(out, (nqt_entry_t *)((uint8_t *)buf + sizeof(nqt_header_t)),
                                       out->user_count);

    *size = total;
    return NXFS_OK;
}
