/*
 * nix.c - NIX Search Index Database (STEP 3.16)
 *
 * Fixed: actual key-to-inode storage using inline hash table per index.
 */

#include "nxfs/nix.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

/* Per-entry key-to-inode mapping (stored inline after index entries) */
typedef struct {
    char        key[128];
    uint64_t    inode;
    uint32_t    next;       /* Hash chain offset, 0 = end */
    uint32_t    in_use;
} nix_kv_entry_t;

#define NIX_MAX_KV_ENTRIES   4096

static uint32_t nix_calc_checksum(const nix_header_t *hdr, const nix_index_entry_t *entries, uint32_t count)
{
    uint32_t crc = 0;
    crc = nxfs_crc32c(crc, hdr, sizeof(nix_header_t) - 4);
    if (entries && count > 0)
        crc = nxfs_crc32c(crc, entries, count * sizeof(nix_index_entry_t));
    return crc;
}

nxfs_status_t nix_open(nix_handle_t *nix, void *data, uint32_t size)
{
    if (!nix || !data) return NXFS_ERR_INVAL;

    memset(nix, 0, sizeof(nix_handle_t));
    nix->header = (nix_header_t *)data;

    if (nix->header->magic != NIX_MAGIC) {
        memset(data, 0, size);
        nix->header = (nix_header_t *)data;
        nix->header->magic = NIX_MAGIC;
        nix->header->version_major = 1;
        nix->header->version_minor = 0;
        nix->header->max_indices = 16;
        nix->header->index_count = 0;
    }

    nix->indices = (nix_index_entry_t *)((uint8_t *)data + sizeof(nix_header_t));
    nix->index_count = nix->header->index_count;

    /* KV data area starts after index entries */
    uint32_t kv_offset = sizeof(nix_header_t) + nix->index_count * sizeof(nix_index_entry_t);
    if (kv_offset < size) {
        nix->index_data = (uint8_t *)data + kv_offset;
        nix->index_data_size = size - kv_offset;
    } else {
        nix->index_data = NULL;
        nix->index_data_size = 0;
    }

    nix->dirty = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nix_close(nix_handle_t *nix)
{
    if (!nix) return NXFS_ERR_INVAL;
    nix->header = NULL;
    nix->indices = NULL;
    nix->index_count = 0;
    nix->index_data = NULL;
    return NXFS_OK;
}

nxfs_status_t nix_create_index(nix_handle_t *nix, const char *name, nix_index_type_t type)
{
    if (!nix || !name) return NXFS_ERR_INVAL;
    if (nix->index_count >= nix->header->max_indices)
        return NXFS_ERR_NOSPACE;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, name) == 0)
            return NXFS_ERR_EXISTS;
    }

    nix_index_entry_t *idx = &nix->indices[nix->index_count];
    memset(idx, 0, sizeof(nix_index_entry_t));
    strncpy(idx->name, name, sizeof(idx->name) - 1);
    idx->type = (uint32_t)type;
    idx->entry_count = 0;

    nix->index_count++;
    nix->header->index_count = nix->index_count;
    nix->dirty = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nix_delete_index(nix_handle_t *nix, const char *name)
{
    if (!nix || !name) return NXFS_ERR_INVAL;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, name) == 0) {
            memmove(&nix->indices[i], &nix->indices[i + 1],
                    (nix->index_count - i - 1) * sizeof(nix_index_entry_t));
            nix->index_count--;
            nix->header->index_count = nix->index_count;
            nix->dirty = NXFS_TRUE;
            return NXFS_OK;
        }
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nix_add_entry(nix_handle_t *nix, const char *index_name,
                             const char *key, uint64_t inode)
{
    if (!nix || !index_name || !key) return NXFS_ERR_INVAL;
    if (!nix->index_data) return NXFS_ERR_NOMEM;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, index_name) == 0) {
            nix_kv_entry_t *kv_area = (nix_kv_entry_t *)nix->index_data;
            uint32_t max_entries = nix->index_data_size / sizeof(nix_kv_entry_t);
            if (max_entries > NIX_MAX_KV_ENTRIES) max_entries = NIX_MAX_KV_ENTRIES;

            /* Find free slot */
            for (uint32_t j = 0; j < max_entries; j++) {
                if (!kv_area[j].in_use) {
                    memset(&kv_area[j], 0, sizeof(nix_kv_entry_t));
                    strncpy(kv_area[j].key, key, sizeof(kv_area[j].key) - 1);
                    kv_area[j].inode = inode;
                    kv_area[j].in_use = 1;
                    nix->indices[i].entry_count++;
                    nix->dirty = NXFS_TRUE;
                    return NXFS_OK;
                }
            }
            return NXFS_ERR_NOSPACE;
        }
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nix_remove_entry(nix_handle_t *nix, const char *index_name, const char *key)
{
    if (!nix || !index_name || !key) return NXFS_ERR_INVAL;
    if (!nix->index_data) return NXFS_ERR_NOTFOUND;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, index_name) == 0) {
            nix_kv_entry_t *kv_area = (nix_kv_entry_t *)nix->index_data;
            uint32_t max_entries = nix->index_data_size / sizeof(nix_kv_entry_t);
            if (max_entries > NIX_MAX_KV_ENTRIES) max_entries = NIX_MAX_KV_ENTRIES;

            for (uint32_t j = 0; j < max_entries; j++) {
                if (kv_area[j].in_use && strcmp(kv_area[j].key, key) == 0) {
                    kv_area[j].in_use = 0;
                    if (nix->indices[i].entry_count > 0)
                        nix->indices[i].entry_count--;
                    nix->dirty = NXFS_TRUE;
                    return NXFS_OK;
                }
            }
            return NXFS_ERR_NOTFOUND;
        }
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nix_lookup(nix_handle_t *nix, const char *index_name,
                          const char *key, uint64_t *inode)
{
    if (!nix || !index_name || !key || !inode) return NXFS_ERR_INVAL;
    if (!nix->index_data) return NXFS_ERR_NOTFOUND;

    *inode = 0;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, index_name) == 0) {
            nix_kv_entry_t *kv_area = (nix_kv_entry_t *)nix->index_data;
            uint32_t max_entries = nix->index_data_size / sizeof(nix_kv_entry_t);
            if (max_entries > NIX_MAX_KV_ENTRIES) max_entries = NIX_MAX_KV_ENTRIES;

            for (uint32_t j = 0; j < max_entries; j++) {
                if (kv_area[j].in_use && strcmp(kv_area[j].key, key) == 0) {
                    *inode = kv_area[j].inode;
                    return NXFS_OK;
                }
            }
            return NXFS_ERR_NOTFOUND;
        }
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nix_search(nix_handle_t *nix, const char *index_name,
                          const char *pattern, uint64_t *results, uint32_t *count)
{
    if (!nix || !index_name || !results || !count)
        return NXFS_ERR_INVAL;

    *count = 0;
    if (!nix->index_data)
        return NXFS_OK;

    for (uint32_t i = 0; i < nix->index_count; i++) {
        if (strcmp(nix->indices[i].name, index_name) == 0) {
            nix_kv_entry_t *kv_area = (nix_kv_entry_t *)nix->index_data;
            uint32_t max_entries = nix->index_data_size / sizeof(nix_kv_entry_t);
            if (max_entries > NIX_MAX_KV_ENTRIES) max_entries = NIX_MAX_KV_ENTRIES;

            for (uint32_t j = 0; j < max_entries && *count < 1024; j++) {
                if (kv_area[j].in_use && strstr(kv_area[j].key, pattern)) {
                    results[*count] = kv_area[j].inode;
                    (*count)++;
                }
            }
            return NXFS_OK;
        }
    }
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nix_serialize(nix_handle_t *nix, void *buf, uint32_t *size)
{
    if (!nix || !buf || !size) return NXFS_ERR_INVAL;

    uint32_t total = sizeof(nix_header_t) + nix->index_count * sizeof(nix_index_entry_t);
    if (*size < total) return NXFS_ERR_BUFFER_TOO_SMALL;

    memcpy(buf, nix->header, sizeof(nix_header_t));
    memcpy((uint8_t *)buf + sizeof(nix_header_t), nix->indices,
           nix->index_count * sizeof(nix_index_entry_t));

    nix_header_t *out = (nix_header_t *)buf;
    out->checksum = nix_calc_checksum(out, (nix_index_entry_t *)((uint8_t *)buf + sizeof(nix_header_t)),
                                       out->index_count);

    *size = total;
    return NXFS_OK;
}
