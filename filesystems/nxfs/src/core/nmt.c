/*
 * nmt.c - NMT Master Metadata Table (STEP 3.5)
 *
 * Production improvements:
 *  - CRC32c checksum instead of weak additive checksum
 *  - Entry count bounds checking
 */

#include "nxfs/nmt.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

static uint32_t nmt_calc_checksum(const nmt_header_t *hdr, const nmt_entry_t *entries, uint32_t count)
{
    uint32_t crc = 0;

    /* CRC32c over header (excluding the checksum field itself) */
    crc = nxfs_crc32c(crc, hdr, sizeof(nmt_header_t) - 4);

    /* CRC32c over entries */
    if (entries && count > 0)
        crc = nxfs_crc32c(crc, entries, count * sizeof(nmt_entry_t));

    return crc;
}

nxfs_status_t nmt_open(nmt_handle_t *nmt, nvl_volume_t *vol)
{
    if (!nmt || !vol)
        return NXFS_ERR_INVAL;

    memset(nmt, 0, sizeof(nmt_handle_t));
    nmt->volume = vol;

    /* Allocate buffer for NMT cluster */
    uint32_t cluster_size = vol->header.cluster_size;
    void *buf = malloc(cluster_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    /* Read NMT cluster */
    nxfs_status_t st = nvl_read_cluster(vol, vol->header.nmt_start, buf);
    if (st != NXFS_OK) {
        free(buf);
        return st;
    }

    nmt->header = (nmt_header_t *)buf;

    if (nmt->header->magic != NMT_MAGIC)
        return NXFS_ERR_BADMAGIC;

    /* Read entries (after header in same cluster or next) */
    nmt->entries = (nmt_entry_t *)((uint8_t *)buf + sizeof(nmt_header_t));
    nmt->entry_count = nmt->header->entry_count;

    return NXFS_OK;
}

nxfs_status_t nmt_close(nmt_handle_t *nmt)
{
    if (!nmt)
        return NXFS_ERR_INVAL;

    if (nmt->dirty)
        nmt_flush(nmt);

    free(nmt->header);
    nmt->header = NULL;
    nmt->entries = NULL;
    nmt->entry_count = 0;

    return NXFS_OK;
}

nxfs_status_t nmt_flush(nmt_handle_t *nmt)
{
    if (!nmt || !nmt->header)
        return NXFS_ERR_INVAL;

    nmt->header->entry_count = nmt->entry_count;
    nmt->header->checksum = nmt_calc_checksum(nmt->header, nmt->entries, nmt->entry_count);

    nxfs_status_t st = nvl_write_cluster(nmt->volume, nmt->volume->header.nmt_start,
                                          nmt->header);
    if (st == NXFS_OK)
        nmt->dirty = NXFS_FALSE;

    return st;
}

nxfs_status_t nmt_find(nmt_handle_t *nmt, nmt_record_type_t type, nmt_entry_t **entry)
{
    if (!nmt || !entry)
        return NXFS_ERR_INVAL;

    for (uint32_t i = 0; i < nmt->entry_count; i++) {
        if (nmt->entries[i].type == (uint32_t)type) {
            *entry = &nmt->entries[i];
            return NXFS_OK;
        }
    }

    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nmt_add(nmt_handle_t *nmt, nmt_record_type_t type, nxfs_cluster_t start,
                       uint64_t clusters, uint64_t bytes)
{
    if (!nmt || !nmt->header)
        return NXFS_ERR_INVAL;

    if (nmt->entry_count >= nmt->header->max_entries)
        return NXFS_ERR_NOSPACE;

    /* Validate input parameters */
    if (clusters == 0 || bytes == 0)
        return NXFS_ERR_INVAL;

    /* Check for duplicate type */
    for (uint32_t i = 0; i < nmt->entry_count; i++) {
        if (nmt->entries[i].type == (uint32_t)type)
            return NXFS_ERR_EXISTS;
    }

    nmt_entry_t *e = &nmt->entries[nmt->entry_count];
    e->type = (uint32_t)type;
    e->flags = NMT_FLAG_IN_USE;
    e->start_cluster = start;
    e->size_clusters = clusters;
    e->size_bytes = bytes;
    e->checksum = 0;

    nmt->entry_count++;
    nmt->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nmt_remove(nmt_handle_t *nmt, nmt_record_type_t type)
{
    if (!nmt)
        return NXFS_ERR_INVAL;

    for (uint32_t i = 0; i < nmt->entry_count; i++) {
        if (nmt->entries[i].type == (uint32_t)type) {
            /* Shift entries */
            for (uint32_t j = i; j < nmt->entry_count - 1; j++)
                nmt->entries[j] = nmt->entries[j + 1];
            nmt->entry_count--;
            nmt->dirty = NXFS_TRUE;
            return NXFS_OK;
        }
    }

    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nmt_verify(nmt_handle_t *nmt)
{
    if (!nmt || !nmt->header)
        return NXFS_ERR_INVAL;

    if (nmt->header->magic != NMT_MAGIC)
        return NXFS_ERR_BADMAGIC;

    uint32_t expected = nmt_calc_checksum(nmt->header, nmt->entries, nmt->entry_count);
    if (nmt->header->checksum != 0 && nmt->header->checksum != expected)
        return NXFS_ERR_BADCHECKSUM;

    return NXFS_OK;
}
