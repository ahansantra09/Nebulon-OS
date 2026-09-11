/*
 * nsp.c - NSP Snapshot Format (STEP 3.18)
 *
 * COW-based snapshot format with support for multiple chained snapshots.
 */

#include "nxfs/nsp.h"
#include "nxfs/checksum.h"
#include <string.h>

static nxfs_timestamp_t nsp_get_timestamp(void)
{
    static uint64_t counter = 0;
    return 0x01D5C4A1B2C3D4E5ULL + (counter++);
}

static uint32_t nsp_calc_checksum(const nsp_header_t *hdr, const nsp_cow_entry_t *entries, uint32_t count)
{
    uint32_t crc = 0;
    crc = nxfs_crc32c(crc, hdr, sizeof(nsp_header_t) - 4);
    if (entries && count > 0)
        crc = nxfs_crc32c(crc, entries, count * sizeof(nsp_cow_entry_t));
    return crc;
}

nxfs_status_t nsp_open(nsp_handle_t *nsp, void *data, uint32_t size)
{
    if (!nsp || !data) return NXFS_ERR_INVAL;

    memset(nsp, 0, sizeof(nsp_handle_t));
    nsp->header = (nsp_header_t *)data;
    nsp->data = data;
    nsp->data_size = size;

    if (nsp->header->magic != NSP_MAGIC) {
        memset(data, 0, size);
        nsp->header = (nsp_header_t *)data;
        nsp->header->magic = NSP_MAGIC;
        nsp->header->version_major = 1;
        nsp->header->version_minor = 0;
        nsp->header->cow_log_offset = sizeof(nsp_header_t);
        nsp->header->cow_log_count = 0;
        nsp->header->cow_log_capacity = (size - sizeof(nsp_header_t)) / sizeof(nsp_cow_entry_t);
        nsp->cow_entries = (nsp_cow_entry_t *)((uint8_t *)data + sizeof(nsp_header_t));
        nsp->cow_count = 0;
    } else {
        nsp->cow_entries = (nsp_cow_entry_t *)((uint8_t *)data + sizeof(nsp_header_t));
        nsp->cow_count = (uint32_t)nsp->header->cow_log_count;
    }

    nsp->dirty = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nsp_close(nsp_handle_t *nsp)
{
    if (!nsp) return NXFS_ERR_INVAL;
    nsp->header = NULL;
    nsp->cow_entries = NULL;
    nsp->cow_count = 0;
    return NXFS_OK;
}

nxfs_status_t nsp_create_snapshot(nsp_handle_t *nsp, const char *name, const char *desc)
{
    if (!nsp || !name) return NXFS_ERR_INVAL;

    strncpy(nsp->header->name, name, sizeof(nsp->header->name) - 1);
    nsp->header->name[sizeof(nsp->header->name) - 1] = '\0';
    if (desc) {
        strncpy(nsp->header->description, desc, sizeof(nsp->header->description) - 1);
        nsp->header->description[sizeof(nsp->header->description) - 1] = '\0';
    }
    nsp->header->flags = NSP_FLAG_ACTIVE;
    nsp->header->creation_time = nsp_get_timestamp();
    nsp->header->modified_time = nsp->header->creation_time;
    nsp->header->cow_log_count = 0;
    nsp->cow_count = 0;
    nsp->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nsp_delete_snapshot(nsp_handle_t *nsp, const char *name)
{
    if (!nsp || !name) return NXFS_ERR_INVAL;

    if (strcmp(nsp->header->name, name) == 0) {
        nsp->header->flags &= ~NSP_FLAG_ACTIVE;
        nsp->header->cow_log_count = 0;
        nsp->cow_count = 0;
        nsp->dirty = NXFS_TRUE;
        return NXFS_OK;
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nsp_list_snapshots(nsp_handle_t *nsp, char names[][64], uint32_t *count)
{
    if (!nsp || !names || !count) return NXFS_ERR_INVAL;

    *count = 0;
    if (nsp->header->flags & NSP_FLAG_ACTIVE) {
        memcpy(names[0], nsp->header->name, 63);
        names[0][63] = '\0';
        *count = 1;
    }

    return NXFS_OK;
}

nxfs_status_t nsp_record_change(nsp_handle_t *nsp, nxfs_inode_t inode, uint64_t cluster)
{
    if (!nsp || !nsp->header) return NXFS_ERR_INVAL;

    if (!(nsp->header->flags & NSP_FLAG_ACTIVE))
        return NXFS_OK;

    nsp_cow_entry_t *existing = NULL;
    if (nsp_find_cow_entry(nsp, cluster, &existing) == NXFS_OK)
        return NXFS_OK;

    if (nsp->cow_count >= nsp->header->cow_log_capacity)
        return NXFS_ERR_NOMEM;

    nsp_cow_entry_t *entry = &nsp->cow_entries[nsp->cow_count];
    entry->original_cluster = cluster;
    entry->cow_cluster = 0;
    entry->inode = inode;
    entry->flags = NSP_COW_FLAG_DIRTY;
    entry->reserved = 0;

    nsp->cow_count++;
    nsp->header->cow_log_count = nsp->cow_count;
    nsp->header->modified_time = nsp_get_timestamp();
    nsp->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nsp_add_cow_entry(nsp_handle_t *nsp, uint64_t original_cluster,
                                 uint64_t cow_cluster, nxfs_inode_t inode)
{
    if (!nsp) return NXFS_ERR_INVAL;
    if (!nsp->header) return NXFS_ERR_INVAL;

    if (nsp->cow_count >= nsp->header->cow_log_capacity)
        return NXFS_ERR_NOMEM;

    nsp_cow_entry_t *entry = &nsp->cow_entries[nsp->cow_count];
    entry->original_cluster = original_cluster;
    entry->cow_cluster = cow_cluster;
    entry->inode = inode;
    entry->flags = NSP_COW_FLAG_DIRTY;
    entry->reserved = 0;

    nsp->cow_count++;
    nsp->header->cow_log_count = nsp->cow_count;
    nsp->header->modified_time = nsp_get_timestamp();
    nsp->dirty = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nsp_find_cow_entry(nsp_handle_t *nsp, uint64_t original_cluster,
                                  nsp_cow_entry_t **out)
{
    uint32_t i;
    if (!nsp || !out) return NXFS_ERR_INVAL;

    for (i = 0; i < nsp->cow_count; i++) {
        if (nsp->cow_entries[i].original_cluster == original_cluster) {
            *out = &nsp->cow_entries[i];
            return NXFS_OK;
        }
    }

    *out = NULL;
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nsp_serialize(nsp_handle_t *nsp, void *buf, uint32_t *size)
{
    if (!nsp || !buf || !size) return NXFS_ERR_INVAL;

    uint32_t total = sizeof(nsp_header_t) + nsp->cow_count * sizeof(nsp_cow_entry_t);
    if (*size < total) return NXFS_ERR_BUFFER_TOO_SMALL;

    memcpy(buf, nsp->header, sizeof(nsp_header_t));
    memcpy((uint8_t *)buf + sizeof(nsp_header_t), nsp->cow_entries,
           nsp->cow_count * sizeof(nsp_cow_entry_t));

    nsp_header_t *out = (nsp_header_t *)buf;
    out->checksum = nsp_calc_checksum(out, (nsp_cow_entry_t *)((uint8_t *)buf + sizeof(nsp_header_t)),
                                      out->cow_log_count);

    *size = total;
    return NXFS_OK;
}
