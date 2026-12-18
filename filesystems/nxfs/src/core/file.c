/*
 * file.c - File Operations (STEP 3.7)
 */

#include "nxfs/file.h"
#include "nxfs/bitmap.h"
#include "nxfs/nacl.h"
#include "nxfs/compress.h"
#include "nxfs/encrypt.h"
#include "nxfs/usn.h"
#include "nxfs/quota.h"
#include "nxfs/index.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Check if MFT record indicates compressed data */
static nxfs_bool_t nxfs_file_is_compressed(mft_record_header_t *rec)
{
    return (rec->flags & MFT_FLAG_COMPRESSED) ? NXFS_TRUE : NXFS_FALSE;
}

/* Build serialized data runs from a cluster list.
 * Compresses consecutive clusters into runs, writes into run_buf.
 * Uses delta encoding: first run offset is absolute, subsequent runs are deltas.
 * Returns the number of bytes written to run_buf. */
static uint32_t nxfs_build_data_runs(const nxfs_cluster_t *clusters, uint32_t count,
                                      uint8_t *run_buf, uint32_t run_buf_size)
{
    if (!clusters || count == 0 || !run_buf || run_buf_size == 0)
        return 0;

    uint32_t run_pos = 0;
    nxfs_cluster_t prev_offset = 0;
    nxfs_cluster_t run_start = clusters[0];
    uint64_t run_len = 1;

    for (uint32_t i = 1; i < count; i++) {
        if (clusters[i] == run_start + run_len) {
            run_len++;
        } else {
            /* Encode current run */
            uint8_t len_bytes = 1, off_bytes = 1;
            uint64_t tmp = run_len;
            while (tmp > 0xFF) { len_bytes++; tmp >>= 8; }
            int64_t delta = (int64_t)run_start - (int64_t)prev_offset;
            uint64_t abs_delta = (uint64_t)delta;
            uint64_t tmp_off = abs_delta;
            while (tmp_off > 0x7F) { off_bytes++; tmp_off >>= 8; }

            if (run_pos + 1 + len_bytes + off_bytes > run_buf_size)
                return 0;

            run_buf[run_pos++] = (off_bytes << 4) | len_bytes;
            for (uint8_t b = 0; b < len_bytes; b++)
                run_buf[run_pos++] = (run_len >> (b * 8)) & 0xFF;
            for (uint8_t b = 0; b < off_bytes; b++)
                run_buf[run_pos++] = (abs_delta >> (b * 8)) & 0xFF;

            prev_offset = run_start;
            run_start = clusters[i];
            run_len = 1;
        }
    }

    /* Encode final run */
    {
        uint8_t len_bytes = 1, off_bytes = 1;
        uint64_t tmp = run_len;
        while (tmp > 0xFF) { len_bytes++; tmp >>= 8; }
        int64_t delta = (int64_t)run_start - (int64_t)prev_offset;
        uint64_t abs_delta = (uint64_t)delta;
        uint64_t tmp_off = abs_delta;
        while (tmp_off > 0x7F) { off_bytes++; tmp_off >>= 8; }

        if (run_pos + 1 + len_bytes + off_bytes > run_buf_size)
            return 0;

        run_buf[run_pos++] = (off_bytes << 4) | len_bytes;
        for (uint8_t b = 0; b < len_bytes; b++)
            run_buf[run_pos++] = (run_len >> (b * 8)) & 0xFF;
        for (uint8_t b = 0; b < off_bytes; b++)
            run_buf[run_pos++] = (abs_delta >> (b * 8)) & 0xFF;
    }

    return run_pos;
}

/* Read a data cluster, applying decompression and decryption as needed */
static nxfs_status_t nxfs_read_data_cluster(nxfs_volume_t *vol, nxfs_inode_t inode,
                                             nxfs_cluster_t cluster, void *data,
                                             nxfs_bool_t do_decompress, nxfs_bool_t do_decrypt)
{
    uint32_t cluster_size = vol->volume->cluster_size;
    nxfs_status_t st = nvl_read_cluster(vol->volume, cluster, data);
    if (st != NXFS_OK) return st;

    if (do_decompress && nxfs_is_compressed(data, cluster_size)) {
        void *decomp = malloc(cluster_size);
        if (decomp) {
            uint32_t decomp_size = nxfs_decompress_cluster(data, cluster_size, decomp, cluster_size);
            if (decomp_size > 0) {
                memcpy(data, decomp, decomp_size);
                if (decomp_size < cluster_size)
                    memset((uint8_t *)data + decomp_size, 0, cluster_size - decomp_size);
            }
            free(decomp);
        }
    }

    if (do_decrypt) {
        nxfs_decrypt_data(vol, inode, data, cluster_size);
    }

    return NXFS_OK;
}

/* Write a data cluster, applying encryption and compression as needed */
static nxfs_status_t nxfs_write_data_cluster(nxfs_volume_t *vol, nxfs_inode_t inode,
                                              nxfs_cluster_t cluster, const void *data,
                                              nxfs_bool_t do_compress, nxfs_bool_t do_encrypt)
{
    uint32_t cluster_size = vol->volume->cluster_size;
    uint32_t enc_buf_size = cluster_size + 32;
    void *buf = malloc(enc_buf_size);
    if (!buf) return NXFS_ERR_NOMEM;

    memcpy(buf, data, cluster_size);

    if (do_encrypt) {
        nxfs_encrypt_data(vol, inode, buf, cluster_size, enc_buf_size);
    }

    if (do_compress) {
        void *comp = malloc(cluster_size);
        if (comp) {
            uint32_t comp_size = nxfs_compress_cluster(buf, cluster_size, comp, cluster_size);
            if (comp_size > 0) {
                nxfs_status_t st = nvl_write_cluster(vol->volume, cluster, comp);
                free(comp);
                free(buf);
                return st;
            }
            free(comp);
        }
    }

    nxfs_status_t st = nvl_write_cluster(vol->volume, cluster, buf);
    free(buf);
    return st;
}

/* Record a USN change for the given inode */
static void nxfs_usn_record_for_inode(nxfs_volume_t *vol, nxfs_inode_t inode, uint32_t reason)
{
    if (!vol || !vol->usn) return;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    if (nxfs_read_mft_record(vol, inode, rec) != NXFS_OK) {
        free(rec_buf);
        return;
    }

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(rec, ATTR_FILE_NAME);
    if (!fn_attr) { free(rec_buf); return; }

    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    nxfs_inode_t parent = fn->parent_directory;
    uint32_t name_len = fn->filename_length / sizeof(wchar_t);

    nxfs_usn_record_change(vol->usn, inode, parent, reason, fn->filename, name_len);
    free(rec_buf);
}

/* Check access permissions for a file */
static nxfs_status_t nxfs_check_access(nxfs_volume_t *vol, nxfs_inode_t inode, uint32_t access_mask)
{
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_attr_header_t *sec_attr = nxfs_find_attr(rec, ATTR_SECURITY_DESC);
    if (!sec_attr) {
        free(rec_buf);
        return NXFS_OK;
    }

    uint32_t data_len = sec_attr->length - sizeof(nxfs_attr_header_t);
    if (data_len < sizeof(nacl_header_t)) {
        free(rec_buf);
        return NXFS_OK;
    }

    nacl_handle_t nacl;
    st = nacl_open(&nacl, (uint8_t *)sec_attr + sizeof(nxfs_attr_header_t), data_len);
    if (st != NXFS_OK) {
        free(rec_buf);
        return NXFS_OK;
    }

    if (nacl.ace_count == 0) {
        nacl_close(&nacl);
        free(rec_buf);
        return NXFS_OK;
    }

    nxfs_bool_t allowed = NXFS_TRUE;
    nacl_check_permission(&nacl, 0, access_mask, &allowed);
    nacl_close(&nacl);
    free(rec_buf);

    return allowed ? NXFS_OK : NXFS_ERR_PERMISSION;
}

#define NXFS_SYMLINK_MAX_DEPTH 10

static nxfs_inode_t nxfs_find_file_depth(nxfs_volume_t *vol, const char *path, uint32_t depth);

static nxfs_inode_t nxfs_lookup_in_dir(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                        const char *name)
{
    nxfs_inode_t result = 0;
    nxfs_status_t st = nxfs_btree_lookup(vol, dir_inode, name, &result);
    return (st == NXFS_OK) ? result : 0;
}

static nxfs_inode_t nxfs_find_file_depth(nxfs_volume_t *vol, const char *path, uint32_t depth) {
    (void)depth;
    if (strcmp(path, "/") == 0)
        return vol->root_inode;

    /* Skip leading slash */
    const char *p = path;
    if (*p == '/') p++;

    nxfs_inode_t current = vol->root_inode;
    char component[NXFS_MAX_NAME];

    while (*p) {
        /* Extract component */
        const char *slash = strchr(p, '/');
        uint32_t len;
        if (slash) {
            len = slash - p;
            if (len >= sizeof(component))
                return 0;
            memcpy(component, p, len);
            component[len] = '\0';
            p = slash + 1;
        } else {
            len = strlen(p);
            if (len >= sizeof(component))
                return 0;
            memcpy(component, p, len);
            component[len] = '\0';
            p += len;
        }

        if (len == 0)
            continue;

        current = nxfs_lookup_in_dir(vol, current, component);
        if (current == 0)
            return 0;
    }

    return current;
}
static nxfs_status_t nxfs_dir_delete_entry(nxfs_volume_t *vol, nxfs_inode_t dir_inode, const char *name)
{
    return nxfs_btree_remove(vol, dir_inode, name);
}

nxfs_inode_t nxfs_find_file(nxfs_volume_t *vol, const char *path) {
    return nxfs_find_file_depth(vol, path, NXFS_SYMLINK_MAX_DEPTH);
}

static nxfs_status_t nxfs_add_dir_entry(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                         nxfs_inode_t file_inode)
{
    /* Read the child's filename from its MFT record */
    uint8_t *child_rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!child_rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *child_rec = (mft_record_header_t *)child_rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, file_inode, child_rec);
    if (st != NXFS_OK) {
        free(child_rec_buf);
        return st;
    }

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(child_rec, ATTR_FILE_NAME);
    if (!fn_attr) {
        free(child_rec_buf);
        return NXFS_ERR_NOTFOUND;
    }

    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    uint32_t name_len = fn->filename_length / sizeof(wchar_t);
    if (name_len == 0 || name_len >= NXFS_MAX_NAME) {
        free(child_rec_buf);
        return NXFS_ERR_INVAL;
    }

    char name_buf[NXFS_MAX_NAME];
    for (uint32_t i = 0; i < name_len; i++)
        name_buf[i] = (char)fn->filename[i];
    name_buf[name_len] = '\0';

    free(child_rec_buf);
    return nxfs_btree_insert(vol, dir_inode, name_buf, file_inode);
}

static nxfs_status_t nxfs_add_dir_entry_named(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                               const char *name, nxfs_inode_t file_inode)
{
    return nxfs_btree_insert(vol, dir_inode, name, file_inode);
}

static nxfs_status_t nxfs_get_file_size(nxfs_volume_t *vol, nxfs_inode_t inode, uint64_t *size)
{
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(rec, ATTR_FILE_NAME);
    if (!fn_attr) {
        free(rec_buf);
        return NXFS_ERR_NOTFOUND;
    }

    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    *size = fn->file_size;
    free(rec_buf);
    return NXFS_OK;
}

static nxfs_status_t nxfs_set_file_size(nxfs_volume_t *vol, nxfs_inode_t inode, uint64_t size)
{
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(rec, ATTR_FILE_NAME);
    if (!fn_attr) {
        free(rec_buf);
        return NXFS_ERR_NOTFOUND;
    }

    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    fn->file_size = size;
    fn->allocated_size = (size + NXFS_CLUSTER_SIZE - 1) & ~(NXFS_CLUSTER_SIZE - 1);
    st = nxfs_write_mft_record(vol, inode, rec);
    free(rec_buf);
    return st;
}

nxfs_status_t nxfs_file_open(nxfs_volume_t *vol, const char *path,
                              uint32_t flags, nxfs_file_handle_t **handle)
{
    if (!vol || !path || !handle)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);

    if (inode == 0 && !(flags & NXFS_O_CREATE))
        return NXFS_ERR_NOTFOUND;

    if (inode == 0 && (flags & NXFS_O_CREATE)) {
        /* Check quota before creating */
        if (vol->quota) {
            nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)vol->quota;
            nxfs_bool_t allowed = NXFS_TRUE;
            nxfs_quota_check(qm, 0, 0, &allowed);
            if (!allowed)
                return NXFS_ERR_QUOTA;
        }

        /* Determine parent directory */
        nxfs_inode_t parent = vol->root_inode;
        const char *name = strrchr(path, '/');
        if (name) {
            name++;
            if (name[0] == '\0')
                return NXFS_ERR_INVAL;

            /* Find parent */
            size_t path_len = name - path;
            if (path_len > 1) {
                char parent_path[NXFS_MAX_PATH];
                if (path_len >= sizeof(parent_path))
                    return NXFS_ERR_INVAL;
                memcpy(parent_path, path, path_len - 1);
                parent_path[path_len - 1] = '\0';
                parent = nxfs_find_file(vol, parent_path);
                if (parent == 0)
                    return NXFS_ERR_NOTFOUND;
            }
        } else {
            name = path;
        }

        /* Begin journal transaction for file creation */
        nxfs_txid_t txid = 0;
        nxfs_journal_begin(vol, &txid);
        nxfs_status_t st;

        /* Create new file */
        inode = nxfs_alloc_inode(vol);
        if (inode == 0) {
            nxfs_journal_commit(vol, txid);
            return NXFS_ERR_NOSPACE;
        }

        uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
        if (!rec_buf) {
            nxfs_journal_commit(vol, txid);
            return NXFS_ERR_NOMEM;
        }
        mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
        memset(rec, 0, NXFS_MFT_RECORD_SIZE);
        rec->magic = 0x45494C46;
        rec->flags = MFT_FLAG_IN_USE;
        rec->mft_record_num = inode;
        rec->attrs_offset = sizeof(mft_record_header_t);
        rec->bytes_used = sizeof(mft_record_header_t);
        rec->bytes_allocated = NXFS_MFT_RECORD_SIZE;

        nxfs_attr_standard_info_t si;
        memset(&si, 0, sizeof(si));
        si.file_attributes = NXFS_ATTR_ARCHIVE;
        st = nxfs_add_attr(rec, ATTR_STANDARD_INFO, &si, sizeof(si));
        if (st != NXFS_OK) { free(rec_buf); nxfs_journal_commit(vol, txid); return st; }

        /* Add filename attribute with UTF-8 name stored as wide chars */
        size_t name_len = strlen(name);
        nxfs_attr_filename_t fn;
        memset(&fn, 0, sizeof(fn));
        fn.parent_directory = parent;
        fn.file_attributes = NXFS_ATTR_ARCHIVE;
        fn.filename_length = name_len * sizeof(wchar_t);

        uint8_t fn_buf[512];
        size_t fn_fixed_size = offsetof(nxfs_attr_filename_t, filename);
        memcpy(fn_buf, &fn, fn_fixed_size);
        /* Convert name to wide chars */
        wchar_t *wname = (wchar_t *)(fn_buf + fn_fixed_size);
        for (size_t i = 0; i < name_len; i++)
            wname[i] = (wchar_t)name[i];

        st = nxfs_add_attr(rec, ATTR_FILE_NAME, fn_buf,
                      fn_fixed_size + fn.filename_length);
        if (st != NXFS_OK) { free(rec_buf); nxfs_journal_commit(vol, txid); return st; }

        st = nxfs_write_mft_record(vol, inode, rec);
        if (st != NXFS_OK) {
            free(rec_buf);
            nxfs_journal_commit(vol, txid);
            return st;
        }

        /* Add entry to parent directory index */
        st = nxfs_add_dir_entry(vol, parent, inode);
        if (st != NXFS_OK) {
            free(rec_buf);
            nxfs_journal_commit(vol, txid);
            return st;
        }

        /* Record USN change for file creation */
        nxfs_usn_record_for_inode(vol, inode, USN_REASON_FILE_CREATE);

        free(rec_buf);
        /* Commit journal transaction */
        nxfs_journal_commit(vol, txid);
    }

    nxfs_file_handle_t *fh = (nxfs_file_handle_t *)malloc(sizeof(nxfs_file_handle_t));
    if (!fh)
        return NXFS_ERR_NOMEM;

    /* Check access permissions */
    uint32_t access_mask = NXFS_ACCESS_READ_DATA | NXFS_ACCESS_READ_ATTRIBUTES;
    if (flags & (NXFS_O_WRONLY | NXFS_O_RDWR))
        access_mask |= NXFS_ACCESS_WRITE_DATA | NXFS_ACCESS_WRITE_ATTRIBUTES;
    if (flags & NXFS_O_CREATE)
        access_mask |= NXFS_ACCESS_DELETE_CHILD;

    nxfs_status_t acc_st = nxfs_check_access(vol, inode, access_mask);
    if (acc_st != NXFS_OK) {
        free(fh);
        return acc_st;
    }

    fh->volume = vol;
    fh->inode = inode;
    fh->position = 0;
    fh->flags = flags;
    fh->ref_count = 1;
    fh->owner = inode;

    /* Acquire lock based on open mode */
    if (vol->lock_table) {
        uint32_t lock_type = (flags & (NXFS_O_WRONLY | NXFS_O_RDWR))
                             ? NXFS_LOCK_EXCLUSIVE : NXFS_LOCK_SHARED;
        nxfs_lock_acquire(vol->lock_table, inode, 0, 0, lock_type, inode);
    }

    *handle = fh;
    return NXFS_OK;
}

nxfs_status_t nxfs_file_close(nxfs_file_handle_t *handle)
{
    if (!handle)
        return NXFS_ERR_INVAL;

    /* Release all locks held by this owner */
    if (handle->volume->lock_table)
        nxfs_lock_release_all(handle->volume->lock_table, handle->owner);

    handle->ref_count--;
    if (handle->ref_count <= 0)
        free(handle);

    return NXFS_OK;
}

nxfs_ssize_t nxfs_file_read(nxfs_file_handle_t *handle, void *buf, nxfs_size_t count)
{
    if (!handle || !buf)
        return NXFS_ERR_INVAL;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(handle->volume, handle->inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
    if (!data_attr) {
        free(rec_buf);
        return 0;
    }

    nxfs_bool_t is_compressed = nxfs_file_is_compressed(rec);
    nxfs_bool_t is_encrypted = nxfs_is_encrypted(rec);

    if (!data_attr->non_resident) {
        /* Resident data */
        uint8_t *src = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t);
        uint32_t data_len = data_attr->length - sizeof(nxfs_attr_header_t);
        if (handle->position >= data_len) {
            free(rec_buf);
            return 0;
        }
        if (handle->position + count > data_len)
            count = data_len - handle->position;
        memcpy(buf, src + handle->position, count);
        handle->position += count;
        free(rec_buf);
        return count;
    }

    /* Non-resident: parse data runs */
    nxfs_attr_nonres_header_t *nr = (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));

    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
    uint32_t run_count = 0;
    st = nxfs_parse_data_runs((const uint8_t *)nr + nr->data_runs_offset,
                              data_attr->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset,
                              runs, &run_count);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    /* Read through data runs */
    uint64_t bytes_read = 0;
    uint64_t file_pos = handle->position;
    uint32_t cluster_size = handle->volume->volume->cluster_size;

    void *cluster_buf = malloc(cluster_size);
    if (!cluster_buf) {
        free(rec_buf);
        return NXFS_ERR_NOMEM;
    }

    uint64_t file_offset = 0;
    for (uint32_t i = 0; i < run_count && bytes_read < count; i++) {
        uint64_t run_file_end = file_offset + runs[i].length * cluster_size;

        if (file_pos >= run_file_end) {
            file_offset = run_file_end;
            continue;
        }

        for (uint64_t cl = 0; cl < runs[i].length && bytes_read < count; cl++) {
            uint64_t cl_file_offset = file_offset + cl * cluster_size;
            if (cl_file_offset + cluster_size <= file_pos)
                continue;

            uint64_t cl_start = runs[i].offset + cl;
            st = nxfs_read_data_cluster(handle->volume, handle->inode,
                                         cl_start, cluster_buf,
                                         is_compressed, is_encrypted);
            if (st != NXFS_OK) {
                free(cluster_buf);
                free(rec_buf);
                return bytes_read > 0 ? (nxfs_ssize_t)bytes_read : (nxfs_ssize_t)st;
            }

            uint32_t in_cluster = 0;
            if (file_pos > cl_file_offset)
                in_cluster = file_pos - cl_file_offset;

            uint32_t to_copy = cluster_size - in_cluster;
            if (bytes_read + to_copy > count)
                to_copy = count - bytes_read;

            memcpy((uint8_t *)buf + bytes_read, (uint8_t *)cluster_buf + in_cluster, to_copy);
            bytes_read += to_copy;
            file_pos += to_copy;
        }
        file_offset = run_file_end;
    }

    free(cluster_buf);
    free(rec_buf);
    handle->position += bytes_read;
    return bytes_read;
}

nxfs_ssize_t nxfs_file_write(nxfs_file_handle_t *handle, const void *buf, nxfs_size_t count)
{
    if (!handle || !buf)
        return NXFS_ERR_INVAL;

    if (handle->flags & NXFS_O_RDONLY)
        return NXFS_ERR_PERMISSION;

    /* Check quota before writing */
    if (handle->volume->quota) {
        nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)handle->volume->quota;
        nxfs_bool_t allowed = NXFS_TRUE;
        nxfs_quota_check(qm, 0, count, &allowed);
        if (!allowed)
            return NXFS_ERR_QUOTA;
    }

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(handle->volume, handle->inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_bool_t is_compressed = nxfs_file_is_compressed(rec);
    nxfs_bool_t is_encrypted = nxfs_is_encrypted(rec);

    nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
    uint32_t cluster_size = handle->volume->volume->cluster_size;

    if (data_attr && !data_attr->non_resident) {
        /* Resident data - check if it needs to become non-resident */
        uint32_t data_len = data_attr->length - sizeof(nxfs_attr_header_t);
        uint64_t new_end = handle->position + count;

        /* If new data exceeds resident capacity, convert to non-resident */
        if (new_end > (uint64_t)(NXFS_MFT_RECORD_SIZE - sizeof(mft_record_header_t) - 128)) {
            /* Read existing resident data */
            uint8_t *old_data = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t);
            uint32_t old_len = data_len;
            uint8_t *combined = calloc(1, new_end);
            if (!combined)
                return NXFS_ERR_NOMEM;
            if (old_len > 0)
                memcpy(combined, old_data, old_len < new_end ? old_len : new_end);
            if (handle->position < new_end)
                memcpy(combined + handle->position, buf, count);

            /* Remove resident attribute */
            nxfs_remove_attr(rec, ATTR_DATA);

            /* Create non-resident attribute */
            uint32_t total_clusters = (new_end + cluster_size - 1) / cluster_size;
            if (total_clusters == 0) total_clusters = 1;

            nxfs_cluster_t *alloc_clusters = (nxfs_cluster_t *)calloc(total_clusters, sizeof(nxfs_cluster_t));
            if (!alloc_clusters) { free(combined); return NXFS_ERR_NOMEM; }

            /* Try contiguous allocation first, fall back to individual */
            uint64_t contig_start = 0;
            st = nxfs_bitmap_alloc_contiguous(handle->volume->bitmap, total_clusters, &contig_start);
            if (st == NXFS_OK) {
                for (uint32_t i = 0; i < total_clusters; i++)
                    alloc_clusters[i] = (nxfs_cluster_t)(contig_start + i);
            } else {
                for (uint32_t i = 0; i < total_clusters; i++) {
                    uint64_t cl_idx = 0;
                    st = nxfs_bitmap_alloc(handle->volume->bitmap, &cl_idx);
                    if (st != NXFS_OK) {
                        for (uint32_t j = 0; j < i; j++)
                            nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[j]);
                        free(alloc_clusters);
                        free(combined);
                        return (st == NXFS_ERR_NOSPACE) ? NXFS_ERR_NOSPACE : (nxfs_ssize_t)st;
                    }
                    alloc_clusters[i] = (nxfs_cluster_t)cl_idx;
                }
            }

            /* Write data to allocated clusters */
            void *cluster_buf = malloc(cluster_size);
            if (!cluster_buf) {
                for (uint32_t i = 0; i < total_clusters; i++)
                    nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[i]);
                free(alloc_clusters);
                free(combined);
                return NXFS_ERR_NOMEM;
            }

            for (uint32_t i = 0; i < total_clusters; i++) {
                memset(cluster_buf, 0, cluster_size);
                uint64_t offset_in = (uint64_t)i * cluster_size;
                if (offset_in < new_end) {
                    uint32_t to_copy = cluster_size;
                    if (offset_in + to_copy > new_end)
                        to_copy = new_end - offset_in;
                    memcpy(cluster_buf, combined + offset_in, to_copy);
                }
                st = nxfs_write_data_cluster(handle->volume, handle->inode,
                                              alloc_clusters[i], cluster_buf,
                                              is_compressed, is_encrypted);
                if (st != NXFS_OK) {
                    free(cluster_buf);
                    for (uint32_t j = 0; j < total_clusters; j++)
                        nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[j]);
                    free(alloc_clusters);
                    free(combined);
                    return (nxfs_ssize_t)st;
                }
            }
            free(cluster_buf);
            free(combined);
            cluster_buf = NULL;
            combined = NULL;

            /* Build data runs using shared helper */
            uint8_t run_buf[256];
            memset(run_buf, 0, sizeof(run_buf));
            uint32_t run_pos = nxfs_build_data_runs(alloc_clusters, total_clusters,
                                                     run_buf, sizeof(run_buf));
            if (run_pos == 0) {
                for (uint32_t j = 0; j < total_clusters; j++)
                    nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[j]);
                free(alloc_clusters);
                return NXFS_ERR_CORRUPT;
            }

            /* Create non-resident data attribute */
            nxfs_attr_nonres_header_t nr;
            memset(&nr, 0, sizeof(nr));
            nr.data_size = new_end;
            nr.allocated_size = (uint64_t)total_clusters * cluster_size;
            nr.initialized_size = new_end;
            nr.lowest_vcn = 0;
            nr.highest_vcn = total_clusters - 1;
            nr.data_runs_offset = sizeof(nxfs_attr_nonres_header_t);
            if (is_compressed)
                nr.compression_unit = 1;

            uint8_t attr_buf[256];
            memcpy(attr_buf, &nr, sizeof(nr));
            memcpy(attr_buf + sizeof(nr), run_buf, run_pos);

            st = nxfs_add_attr_nr(rec, ATTR_DATA, attr_buf, sizeof(nr) + run_pos);
            free(alloc_clusters);
            if (st != NXFS_OK)
                return st;

            nxfs_write_mft_record(handle->volume, handle->inode, rec);
            nxfs_set_file_size(handle->volume, handle->inode, new_end);
            handle->position = new_end;

            /* Update quota usage */
            if (handle->volume->quota) {
                nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)handle->volume->quota;
                nxfs_quota_update(qm, 0, (int64_t)count);
            }

            /* Record USN change for data overwrite */
            nxfs_usn_record_for_inode(handle->volume, handle->inode, USN_REASON_DATA_OVERWRITE);

            return count;
        }

        /* Still fits in resident - grow inline */
        if (new_end > data_len) {
            nxfs_remove_attr(rec, ATTR_DATA);
            uint32_t new_total = sizeof(nxfs_attr_header_t) + new_end;
            uint8_t *new_buf = calloc(1, new_total);
            if (!new_buf)
                return NXFS_ERR_NOMEM;

            nxfs_attr_header_t *nh = (nxfs_attr_header_t *)new_buf;
            nh->type = ATTR_DATA;
            nh->length = new_total;
            nh->non_resident = 0;
            nh->name_length = 0;
            nh->name_offset = sizeof(nxfs_attr_header_t);
            nh->attribute_id = rec->next_attr_id++;

            st = nxfs_add_attr(rec, ATTR_DATA, new_buf + sizeof(nxfs_attr_header_t), new_end);
            free(new_buf);
            if (st != NXFS_OK)
                return st;

            data_attr = nxfs_find_attr(rec, ATTR_DATA);
        }

        uint8_t *dst = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t) + handle->position;
        memcpy(dst, buf, count);
        handle->position += count;
        st = nxfs_write_mft_record(handle->volume, handle->inode, rec);
        if (st != NXFS_OK)
            return st;
        st = nxfs_set_file_size(handle->volume, handle->inode, handle->position);
        if (st != NXFS_OK)
            return st;
        return count;
    }

    if (!data_attr) {
        /* No data attribute yet - decide resident vs non-resident based on size */
        if (handle->position + count <= 512) {
            /* Small write - create resident attribute */
            uint32_t new_end = handle->position + count;
            uint32_t new_total = sizeof(nxfs_attr_header_t) + new_end;
            uint8_t *new_buf = calloc(1, new_total);
            if (!new_buf)
                return NXFS_ERR_NOMEM;

            nxfs_attr_header_t *nh = (nxfs_attr_header_t *)new_buf;
            nh->type = ATTR_DATA;
            nh->length = new_total;
            nh->non_resident = 0;
            nh->name_length = 0;
            nh->name_offset = sizeof(nxfs_attr_header_t);
            nh->attribute_id = rec->next_attr_id++;

            st = nxfs_add_attr(rec, ATTR_DATA, new_buf + sizeof(nxfs_attr_header_t), new_end);
            free(new_buf);
            if (st != NXFS_OK)
                return st;

            data_attr = nxfs_find_attr(rec, ATTR_DATA);
            if (!data_attr)
                return NXFS_ERR_CORRUPT;

            uint8_t *dst = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t) + handle->position;
            memcpy(dst, buf, count);
            handle->position += count;
            st = nxfs_write_mft_record(handle->volume, handle->inode, rec);
            if (st != NXFS_OK)
                return st;
            st = nxfs_set_file_size(handle->volume, handle->inode, handle->position);
            if (st != NXFS_OK)
                return st;
            return count;
        }

        /* Large write - create non-resident attribute with allocated clusters */
        uint64_t new_end = handle->position + count;
        uint32_t total_clusters = (new_end + cluster_size - 1) / cluster_size;
        if (total_clusters == 0) total_clusters = 1;

        nxfs_cluster_t *alloc_clusters = (nxfs_cluster_t *)calloc(total_clusters, sizeof(nxfs_cluster_t));
        if (!alloc_clusters)
            return NXFS_ERR_NOMEM;

        /* Try contiguous allocation first, fall back to individual */
        {
            uint64_t contig_start = 0;
            st = nxfs_bitmap_alloc_contiguous(handle->volume->bitmap, total_clusters, &contig_start);
            if (st == NXFS_OK) {
                for (uint32_t i = 0; i < total_clusters; i++)
                    alloc_clusters[i] = (nxfs_cluster_t)(contig_start + i);
            } else {
                for (uint32_t i = 0; i < total_clusters; i++) {
                    uint64_t cl_idx = 0;
                    st = nxfs_bitmap_alloc(handle->volume->bitmap, &cl_idx);
                    if (st != NXFS_OK) {
                        for (uint32_t j = 0; j < i; j++)
                            nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[j]);
                        free(alloc_clusters);
                        return (st == NXFS_ERR_NOSPACE) ? NXFS_ERR_NOSPACE : (nxfs_ssize_t)st;
                    }
                    alloc_clusters[i] = (nxfs_cluster_t)cl_idx;
                }
            }
        }

        /* Write data to allocated clusters */
        void *cluster_buf = malloc(cluster_size);
        if (!cluster_buf) {
            for (uint32_t i = 0; i < total_clusters; i++)
                nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[i]);
            free(alloc_clusters);
            return NXFS_ERR_NOMEM;
        }

        uint64_t bytes_written = 0;
        for (uint32_t i = 0; i < total_clusters; i++) {
            memset(cluster_buf, 0, cluster_size);
            uint64_t offset_in = (uint64_t)i * cluster_size;
            uint32_t to_copy = cluster_size;
            if (offset_in + to_copy > handle->position + count)
                to_copy = (handle->position + count) - offset_in;
            if (to_copy > count - bytes_written)
                to_copy = count - bytes_written;
            if (to_copy > 0)
                memcpy(cluster_buf, (const uint8_t *)buf + bytes_written, to_copy);
            st = nxfs_write_data_cluster(handle->volume, handle->inode,
                                          alloc_clusters[i], cluster_buf,
                                          is_compressed, is_encrypted);
            if (st != NXFS_OK) {
                free(cluster_buf);
                for (uint32_t j = 0; j < total_clusters; j++)
                    nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[j]);
                free(alloc_clusters);
                return (nxfs_ssize_t)st;
            }
            bytes_written += to_copy;
        }
        free(cluster_buf);
        cluster_buf = NULL;

        /* Build data runs using shared helper */
        uint8_t run_buf[256];
        memset(run_buf, 0, sizeof(run_buf));
        uint32_t run_pos = nxfs_build_data_runs(alloc_clusters, total_clusters,
                                                 run_buf, sizeof(run_buf));
        if (run_pos == 0) {
            for (uint32_t i = 0; i < total_clusters; i++)
                nxfs_bitmap_free(handle->volume->bitmap, alloc_clusters[i]);
            free(alloc_clusters);
            return NXFS_ERR_CORRUPT;
        }

        /* Create non-resident data attribute */
        nxfs_attr_nonres_header_t nr;
        memset(&nr, 0, sizeof(nr));
        nr.data_size = handle->position + count;
        nr.allocated_size = (uint64_t)total_clusters * cluster_size;
        nr.initialized_size = handle->position + count;
        nr.lowest_vcn = 0;
        nr.highest_vcn = total_clusters - 1;
        nr.data_runs_offset = sizeof(nxfs_attr_nonres_header_t);
        if (is_compressed)
            nr.compression_unit = 1;

        uint8_t attr_buf[256];
        memcpy(attr_buf, &nr, sizeof(nr));
        memcpy(attr_buf + sizeof(nr), run_buf, run_pos);

        st = nxfs_add_attr_nr(rec, ATTR_DATA, attr_buf, sizeof(nr) + run_pos);
        free(alloc_clusters);
        if (st != NXFS_OK)
            return st;

        st = nxfs_write_mft_record(handle->volume, handle->inode, rec);
        if (st != NXFS_OK)
            return st;
        st = nxfs_set_file_size(handle->volume, handle->inode, handle->position + count);
        if (st != NXFS_OK)
            return st;
        handle->position += count;

        /* Update quota usage */
        if (handle->volume->quota) {
            nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)handle->volume->quota;
            nxfs_quota_update(qm, 0, (int64_t)count);
        }

        /* Record USN change for data overwrite */
        nxfs_usn_record_for_inode(handle->volume, handle->inode, USN_REASON_DATA_OVERWRITE);

        return count;
    }

    /* Non-resident subsequent write: read existing clusters, merge, write back */
    nxfs_attr_nonres_header_t *nr2 = (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));
    uint64_t old_file_size = nr2->data_size;
    uint64_t new_end = handle->position + count;
    if (new_end < old_file_size)
        new_end = old_file_size;
    uint64_t new_file_size = (handle->position + count > old_file_size) ? handle->position + count : old_file_size;

    /* Parse existing data runs */
    nxfs_data_run_t old_runs[NXFS_MAX_EXTENTS];
    uint32_t old_run_count = 0;
    st = nxfs_parse_data_runs((const uint8_t *)nr2 + nr2->data_runs_offset,
                              data_attr->length - sizeof(nxfs_attr_header_t) - nr2->data_runs_offset,
                              old_runs, &old_run_count);
    if (st != NXFS_OK)
        return st;

    uint64_t old_clusters = nxfs_data_run_cluster_count(old_runs, old_run_count);
    uint64_t new_clusters = (handle->position + count + cluster_size - 1) / cluster_size;
    if (new_clusters < old_clusters)
        new_clusters = old_clusters;
    if (new_clusters == 0) new_clusters = 1;

    nxfs_cluster_t *clusters = (nxfs_cluster_t *)calloc(new_clusters, sizeof(nxfs_cluster_t));
    if (!clusters)
        return NXFS_ERR_NOMEM;

    /* Copy existing cluster assignments */
    {
        uint64_t ci = 0;
        for (uint32_t r = 0; r < old_run_count && ci < old_clusters; r++) {
            for (uint64_t j = 0; j < old_runs[r].length && ci < old_clusters; j++) {
                clusters[ci] = (nxfs_cluster_t)(old_runs[r].offset + j);
                ci++;
            }
        }
    }

    /* Allocate new clusters for extension */
    {
        uint64_t ext_count = new_clusters - old_clusters;
        uint64_t contig_start = 0;
        st = nxfs_bitmap_alloc_contiguous(handle->volume->bitmap, ext_count, &contig_start);
        if (st == NXFS_OK) {
            for (uint64_t i = 0; i < ext_count; i++)
                clusters[old_clusters + i] = (nxfs_cluster_t)(contig_start + i);
        } else {
            for (uint64_t i = old_clusters; i < new_clusters; i++) {
                uint64_t cl_idx = 0;
                st = nxfs_bitmap_alloc(handle->volume->bitmap, &cl_idx);
                if (st != NXFS_OK) {
                    for (uint64_t j = old_clusters; j < i; j++)
                        nxfs_bitmap_free(handle->volume->bitmap, clusters[j]);
                    free(clusters);
                    return (st == NXFS_ERR_NOSPACE) ? NXFS_ERR_NOSPACE : (nxfs_ssize_t)st;
                }
                clusters[i] = (nxfs_cluster_t)cl_idx;
            }
        }
    }

    /* Read existing data from clusters into a full buffer */
    void *full_buf = calloc(1, new_clusters * cluster_size);
    if (!full_buf) {
        for (uint64_t i = old_clusters; i < new_clusters; i++)
            nxfs_bitmap_free(handle->volume->bitmap, clusters[i]);
        free(clusters);
        return NXFS_ERR_NOMEM;
    }

    void *cluster_buf = malloc(cluster_size);
    if (!cluster_buf) {
        free(full_buf);
        for (uint64_t i = old_clusters; i < new_clusters; i++)
            nxfs_bitmap_free(handle->volume->bitmap, clusters[i]);
        free(clusters);
        return NXFS_ERR_NOMEM;
    }

    for (uint64_t i = 0; i < old_clusters; i++) {
        st = nxfs_read_data_cluster(handle->volume, handle->inode,
                                     clusters[i], cluster_buf,
                                     is_compressed, is_encrypted);
        if (st == NXFS_OK)
            memcpy((uint8_t *)full_buf + i * cluster_size, cluster_buf, cluster_size);
    }

    /* Copy new data at the write position */
    memcpy((uint8_t *)full_buf + handle->position, buf, count);
    uint64_t actual_size = handle->position + count;
    if (actual_size > new_file_size)
        new_file_size = actual_size;

    /* Write all clusters back */
    for (uint64_t i = 0; i < new_clusters; i++) {
        st = nxfs_write_data_cluster(handle->volume, handle->inode,
                                      clusters[i],
                                      (uint8_t *)full_buf + i * cluster_size,
                                      is_compressed, is_encrypted);
        if (st != NXFS_OK) {
            free(cluster_buf);
            free(full_buf);
            for (uint64_t j = old_clusters; j < new_clusters; j++)
                nxfs_bitmap_free(handle->volume->bitmap, clusters[j]);
            free(clusters);
            return (nxfs_ssize_t)st;
        }
    }

    free(cluster_buf);
    free(full_buf);

    /* Remove old data attr and rebuild with new data runs */
    nxfs_remove_attr(rec, ATTR_DATA);

    uint8_t run_buf[256];
    memset(run_buf, 0, sizeof(run_buf));
    uint32_t run_pos = nxfs_build_data_runs(clusters, new_clusters,
                                             run_buf, sizeof(run_buf));
    if (run_pos == 0) {
        free(clusters);
        return NXFS_ERR_CORRUPT;
    }

    uint8_t attr_buf[256];
    nr2->data_size = new_file_size;
    nr2->allocated_size = new_clusters * cluster_size;
    nr2->initialized_size = new_file_size;
    nr2->highest_vcn = new_clusters - 1;
    nr2->data_runs_offset = sizeof(nxfs_attr_nonres_header_t);
    memcpy(attr_buf, nr2, sizeof(nxfs_attr_nonres_header_t));
    memcpy(attr_buf + sizeof(nxfs_attr_nonres_header_t), run_buf, run_pos);

    st = nxfs_add_attr_nr(rec, ATTR_DATA, attr_buf, sizeof(nxfs_attr_nonres_header_t) + run_pos);
    if (st != NXFS_OK) {
        free(clusters);
        return st;
    }
    st = nxfs_write_mft_record(handle->volume, handle->inode, rec);
    if (st != NXFS_OK) {
        free(clusters);
        return st;
    }

    st = nxfs_set_file_size(handle->volume, handle->inode, new_file_size);
    if (st != NXFS_OK) {
        free(clusters);
        return st;
    }
    handle->position += count;

    /* Update quota usage */
    if (handle->volume->quota) {
        nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)handle->volume->quota;
        nxfs_quota_update(qm, 0, (int64_t)count);
    }

    /* Record USN change for data overwrite */
    nxfs_usn_record_for_inode(handle->volume, handle->inode, USN_REASON_DATA_OVERWRITE);

    free(clusters);
    return count;
}

nxfs_status_t nxfs_file_seek(nxfs_file_handle_t *handle, int64_t offset, int whence)
{
    if (!handle)
        return NXFS_ERR_INVAL;

    switch (whence) {
        case 0: /* SEEK_SET */
            handle->position = offset;
            break;
        case 1: /* SEEK_CUR */
            handle->position += offset;
            break;
        case 2: { /* SEEK_END */
            uint64_t size = 0;
            nxfs_get_file_size(handle->volume, handle->inode, &size);
            handle->position = size + offset;
            break;
        }
        case 4: { /* SEEK_DATA */
            uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
            if (!rec_buf) return NXFS_ERR_NOMEM;
            mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
            nxfs_status_t st = nxfs_read_mft_record(handle->volume, handle->inode, rec);
            if (st != NXFS_OK) { free(rec_buf); return st; }

            nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
            if (!data_attr || !data_attr->non_resident) {
                /* Resident data - data at position 0 */
                uint64_t size = 0;
                nxfs_get_file_size(handle->volume, handle->inode, &size);
                uint64_t pos = (offset > 0) ? (uint64_t)offset : 0;
                if (pos < size) {
                    handle->position = pos;
                    free(rec_buf);
                    return NXFS_OK;
                }
                free(rec_buf);
                return NXFS_ERR_NOTFOUND;
            }

            nxfs_attr_nonres_header_t *nr = (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));
            nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
            uint32_t run_count = 0;
            st = nxfs_parse_data_runs((const uint8_t *)nr + nr->data_runs_offset,
                                      data_attr->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset,
                                      runs, &run_count);
            if (st != NXFS_OK) { free(rec_buf); return st; }

            uint32_t cluster_size = handle->volume->volume->cluster_size;
            uint64_t pos = (offset > 0) ? (uint64_t)offset : 0;
            uint64_t file_offset = 0;

            for (uint32_t i = 0; i < run_count; i++) {
                uint64_t run_end = file_offset + runs[i].length * cluster_size;
                if (pos < run_end) {
                    handle->position = (pos > file_offset) ? pos : file_offset;
                    if (handle->position >= nr->data_size) { free(rec_buf); return NXFS_ERR_NOTFOUND; }
                    free(rec_buf);
                    return NXFS_OK;
                }
                file_offset = run_end;
            }
            free(rec_buf);
            return NXFS_ERR_NOTFOUND;
        }
        case 5: { /* SEEK_HOLE */
            uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
            if (!rec_buf) return NXFS_ERR_NOMEM;
            mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
            nxfs_status_t st = nxfs_read_mft_record(handle->volume, handle->inode, rec);
            if (st != NXFS_OK) { free(rec_buf); return st; }

            uint64_t file_size = 0;
            nxfs_get_file_size(handle->volume, handle->inode, &file_size);

            nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
            if (!data_attr || !data_attr->non_resident) {
                /* Resident data - no holes */
                uint64_t pos = (offset > 0) ? (uint64_t)offset : 0;
                handle->position = (pos < file_size) ? pos : file_size;
                free(rec_buf);
                return NXFS_OK;
            }

            nxfs_attr_nonres_header_t *nr = (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));
            nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
            uint32_t run_count = 0;
            st = nxfs_parse_data_runs((const uint8_t *)nr + nr->data_runs_offset,
                                      data_attr->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset,
                                      runs, &run_count);
            if (st != NXFS_OK) { free(rec_buf); return st; }

            uint32_t cluster_size = handle->volume->volume->cluster_size;
            uint64_t pos = (offset > 0) ? (uint64_t)offset : 0;
            uint64_t file_offset = 0;

            for (uint32_t i = 0; i < run_count; i++) {
                uint64_t run_start = file_offset;
                uint64_t run_end = file_offset + runs[i].length * cluster_size;

                if (pos < run_start) {
                    handle->position = pos;
                    free(rec_buf);
                    return NXFS_OK;
                }
                if (pos < run_end)
                    pos = run_end;
                file_offset = run_end;
            }

            if (pos < file_size) {
                handle->position = pos;
            } else {
                handle->position = file_size;
            }
            free(rec_buf);
            return NXFS_OK;
        }
        default:
            return NXFS_ERR_INVAL;
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_file_truncate(nxfs_file_handle_t *handle, nxfs_size_t size)
{
    if (!handle)
        return NXFS_ERR_INVAL;

    /* Begin journal transaction for truncate */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(handle->volume, &txid);

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) {
        nxfs_journal_commit(handle->volume, txid);
        return NXFS_ERR_NOMEM;
    }
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(handle->volume, handle->inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(handle->volume, txid);
        return st;
    }

    nxfs_attr_header_t *data_attr = nxfs_find_attr(rec, ATTR_DATA);
    if (!data_attr) {
        st = nxfs_set_file_size(handle->volume, handle->inode, size);
        free(rec_buf);
        nxfs_journal_commit(handle->volume, txid);
        return st;
    }

    if (!data_attr->non_resident) {
        uint32_t old_len = data_attr->length - sizeof(nxfs_attr_header_t);
        uint8_t *old_data = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t);
        if (size < old_len) {
            nxfs_remove_attr(rec, ATTR_DATA);
            uint8_t *new_buf = calloc(1, sizeof(nxfs_attr_header_t) + size);
            if (!new_buf) {
                nxfs_journal_commit(handle->volume, txid);
                return NXFS_ERR_NOMEM;
            }
            nxfs_attr_header_t *nh = (nxfs_attr_header_t *)new_buf;
            nh->type = ATTR_DATA;
            nh->length = sizeof(nxfs_attr_header_t) + size;
            nh->non_resident = 0;
            nh->name_length = 0;
            nh->name_offset = sizeof(nxfs_attr_header_t);
            nh->attribute_id = rec->next_attr_id++;
            if (size > 0)
                memcpy(new_buf + sizeof(nxfs_attr_header_t), old_data, size);
            nxfs_add_attr(rec, ATTR_DATA, new_buf + sizeof(nxfs_attr_header_t), size);
            free(new_buf);
        }
    } else {
        nxfs_attr_nonres_header_t *nr = (nxfs_attr_nonres_header_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));
        nr->data_size = size;
        nr->initialized_size = size;
        uint32_t cluster_size = handle->volume->volume->cluster_size;
        nr->allocated_size = (size + cluster_size - 1) & ~(uint64_t)(cluster_size - 1);
    }

    st = nxfs_write_mft_record(handle->volume, handle->inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(handle->volume, txid);
        return st;
    }
    st = nxfs_set_file_size(handle->volume, handle->inode, size);
    free(rec_buf);
    nxfs_journal_commit(handle->volume, txid);
    return st;
}

nxfs_status_t nxfs_file_stat(nxfs_volume_t *vol, const char *path, nxfs_inode_t *inode)
{
    if (!vol || !path || !inode)
        return NXFS_ERR_INVAL;

    *inode = nxfs_find_file(vol, path);
    return *inode != 0 ? NXFS_OK : NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_file_delete(nxfs_volume_t *vol, const char *path)
{
    if (!vol || !path)
        return NXFS_ERR_INVAL;

    // Split path into parent and leaf name
    const char *leaf = strrchr(path, '/');
    nxfs_inode_t parent = vol->root_inode;
    if (leaf) {
        size_t parent_len = leaf - path;
        if (parent_len > 0) {
            char parent_path[NXFS_MAX_PATH];
            if (parent_len >= sizeof(parent_path))
                return NXFS_ERR_INVAL;
            memcpy(parent_path, path, parent_len);
            parent_path[parent_len] = '\0';
            parent = nxfs_find_file(vol, parent_path);
            if (parent == 0)
                return NXFS_ERR_NOTFOUND;
        }
        leaf++; // skip '/'
    } else {
        // No slash, file is in root
        leaf = path;
        parent = vol->root_inode;
    }

    // Find the file's inode
    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    /* Begin journal transaction for deletion */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    /* Record USN change for file deletion */
    nxfs_usn_record_for_inode(vol, inode, USN_REASON_FILE_DELETE);

    // Remove the filename entry from parent directory
    nxfs_status_t st = nxfs_dir_delete_entry(vol, parent, leaf);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    nxfs_free_inode(vol, inode);
    nxfs_journal_commit(vol, txid);
    return NXFS_OK;
}

nxfs_status_t nxfs_file_rename(nxfs_volume_t *vol, const char *old_path, const char *new_path)
{
    nxfs_inode_t inode = nxfs_find_file(vol, old_path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;
    nxfs_status_t st;

    /* Find parent directories */
    const char *old_leaf = strrchr(old_path, '/');
    old_leaf = old_leaf ? old_leaf + 1 : old_path;
    const char *new_leaf = strrchr(new_path, '/');
    new_leaf = new_leaf ? new_leaf + 1 : new_path;

    nxfs_inode_t old_parent = vol->root_inode;
    size_t old_parent_len = old_leaf - old_path;
    if (old_parent_len > 1) {
        char p[NXFS_MAX_PATH];
        if (old_parent_len >= sizeof(p)) return NXFS_ERR_INVAL;
        memcpy(p, old_path, old_parent_len - 1);
        p[old_parent_len - 1] = '\0';
        old_parent = nxfs_find_file(vol, p);
        if (old_parent == 0) return NXFS_ERR_NOTFOUND;
    }

    nxfs_inode_t new_parent = vol->root_inode;
    size_t new_parent_len = new_leaf - new_path;
    if (new_parent_len > 1) {
        char p[NXFS_MAX_PATH];
        if (new_parent_len >= sizeof(p)) return NXFS_ERR_INVAL;
        memcpy(p, new_path, new_parent_len - 1);
        p[new_parent_len - 1] = '\0';
        new_parent = nxfs_find_file(vol, p);
        if (new_parent == 0) return NXFS_ERR_NOTFOUND;
    }

    /* Begin journal transaction for rename */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);
    st = NXFS_OK;

    /* Record USN changes for rename */
    nxfs_usn_record_for_inode(vol, inode, USN_REASON_RENAME_OLD_NAME);

    /* Add new directory entry first, then delete old one.
     * This order prevents data loss if the destination already exists. */
    if (old_parent != new_parent || strcmp(old_leaf, new_leaf) != 0) {
        st = nxfs_add_dir_entry_named(vol, new_parent, new_leaf, inode);
        if (st != NXFS_OK) {
            nxfs_journal_commit(vol, txid);
            return st;
        }
        st = nxfs_dir_delete_entry(vol, old_parent, old_leaf);
        if (st != NXFS_OK) {
            nxfs_journal_commit(vol, txid);
            return st;
        }
    }

    /* Read current record, update filename attribute */
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) {
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOMEM;
    }
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(vol, txid);
        return st;
    }

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(rec, ATTR_FILE_NAME);
    if (!fn_attr) {
        free(rec_buf);
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOTFOUND;
    }

    /* Preserve metadata from old filename attribute before removing it */
    nxfs_attr_filename_t *old_fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    uint64_t saved_file_size = old_fn->file_size;
    uint64_t saved_allocated_size = old_fn->allocated_size;

    /* Remove old filename and add new one */
    nxfs_remove_attr(rec, ATTR_FILE_NAME);

    size_t name_len = strlen(new_leaf);

    uint8_t fn_buf[512];
    nxfs_attr_filename_t fn;
    memset(&fn, 0, sizeof(fn));
    fn.parent_directory = new_parent;
    fn.filename_length = name_len * sizeof(wchar_t);
    fn.file_size = saved_file_size;
    fn.allocated_size = saved_allocated_size;
    fn.file_attributes = NXFS_ATTR_ARCHIVE;

    size_t fn_fixed_size = offsetof(nxfs_attr_filename_t, filename);
    memcpy(fn_buf, &fn, fn_fixed_size);
    wchar_t *wname = (wchar_t *)(fn_buf + fn_fixed_size);
    for (size_t i = 0; i < name_len; i++)
        wname[i] = (wchar_t)new_leaf[i];

    nxfs_add_attr(rec, ATTR_FILE_NAME, fn_buf, fn_fixed_size + fn.filename_length);
    st = nxfs_write_mft_record(vol, inode, rec);

    /* Record USN change for new name */
    nxfs_usn_record_for_inode(vol, inode, USN_REASON_RENAME_NEW_NAME);

    free(rec_buf);
    nxfs_journal_commit(vol, txid);
    return st;
}

nxfs_status_t nxfs_link(nxfs_volume_t *vol, const char *existing_path, const char *new_path)
{
    if (!vol || !existing_path || !new_path)
        return NXFS_ERR_INVAL;

    /* Find the existing file's inode */
    nxfs_inode_t inode = nxfs_find_file(vol, existing_path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    /* Determine parent directory for new link */
    nxfs_inode_t parent = vol->root_inode;
    const char *leaf = strrchr(new_path, '/');
    leaf = leaf ? leaf + 1 : new_path;

    size_t parent_len = leaf - new_path;
    if (parent_len > 1) {
        char parent_path[NXFS_MAX_PATH];
        if (parent_len >= sizeof(parent_path))
            return NXFS_ERR_INVAL;
        memcpy(parent_path, new_path, parent_len - 1);
        parent_path[parent_len - 1] = '\0';
        parent = nxfs_find_file(vol, parent_path);
        if (parent == 0)
            return NXFS_ERR_NOTFOUND;
    }

    /* Check that new_path doesn't already exist */
    if (nxfs_find_file(vol, new_path) != 0)
        return NXFS_ERR_EXISTS;

    /* Begin journal transaction */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    /* Add directory entry for the new link */
    nxfs_status_t st = nxfs_add_dir_entry_named(vol, parent, leaf, inode);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    /* Increment hard link count in the MFT record */
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) {
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOMEM;
    }
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(vol, txid);
        return st;
    }

    rec->hard_link_count++;

    st = nxfs_write_mft_record(vol, inode, rec);

    /* Record USN change for hard link */
    nxfs_usn_record_for_inode(vol, inode, USN_REASON_HARD_LINK_CHANGE);

    free(rec_buf);
    nxfs_journal_commit(vol, txid);
    return st;
}

nxfs_status_t nxfs_unlink(nxfs_volume_t *vol, const char *path)
{
    if (!vol || !path)
        return NXFS_ERR_INVAL;

    /* Find the file's inode */
    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    /* Determine parent directory */
    const char *leaf = strrchr(path, '/');
    nxfs_inode_t parent = vol->root_inode;
    if (leaf) {
        size_t parent_len = leaf - path;
        if (parent_len > 0) {
            char parent_path[NXFS_MAX_PATH];
            if (parent_len >= sizeof(parent_path))
                return NXFS_ERR_INVAL;
            memcpy(parent_path, path, parent_len);
            parent_path[parent_len] = '\0';
            parent = nxfs_find_file(vol, parent_path);
            if (parent == 0)
                return NXFS_ERR_NOTFOUND;
        }
        leaf++;
    } else {
        leaf = path;
        parent = vol->root_inode;
    }

    /* Begin journal transaction */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    /* Record USN change for hard link removal */
    nxfs_usn_record_for_inode(vol, inode, USN_REASON_HARD_LINK_CHANGE);

    /* Remove directory entry */
    nxfs_status_t st = nxfs_dir_delete_entry(vol, parent, leaf);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    /* Decrement hard link count */
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) {
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOMEM;
    }
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(vol, txid);
        return st;
    }

    if (rec->hard_link_count > 1) {
        rec->hard_link_count--;
        st = nxfs_write_mft_record(vol, inode, rec);
    } else {
        /* Last link - free the inode */
        nxfs_free_inode(vol, inode);
        st = NXFS_OK;
    }

    free(rec_buf);
    nxfs_journal_commit(vol, txid);
    return st;
}

/* Extended Attribute on-disk entry format */
typedef struct {
    uint32_t    next_offset;    /* Offset to next EA, 0 = last */
    uint8_t     flags;          /* NXFS_EA_FLAG_NEED_EA */
    uint8_t     name_len;       /* Name length (not including null) */
    uint16_t    value_len;      /* Value length */
    /* Followed by name[name_len] + value[value_len] + padding */
} nxfs_ea_entry_t;

static nxfs_status_t nxfs_get_ea_data(nxfs_volume_t *vol, nxfs_inode_t inode,
                                        uint8_t **ea_data, uint32_t *ea_size)
{
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    nxfs_attr_header_t *ea_attr = nxfs_find_attr(rec, ATTR_EA);
    if (!ea_attr) {
        free(rec_buf);
        *ea_data = NULL;
        *ea_size = 0;
        return NXFS_OK;
    }

    uint32_t data_len = ea_attr->length - sizeof(nxfs_attr_header_t);
    *ea_data = malloc(data_len);
    if (!*ea_data) {
        free(rec_buf);
        return NXFS_ERR_NOMEM;
    }

    memcpy(*ea_data, (uint8_t *)ea_attr + sizeof(nxfs_attr_header_t), data_len);
    *ea_size = data_len;
    free(rec_buf);
    return NXFS_OK;
}

static nxfs_status_t nxfs_set_ea_data(nxfs_volume_t *vol, nxfs_inode_t inode,
                                        const uint8_t *ea_data, uint32_t ea_size)
{
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        return st;
    }

    /* Remove old EA attribute if present */
    nxfs_remove_attr(rec, ATTR_EA);

    /* Add new EA attribute if there's data */
    if (ea_data && ea_size > 0) {
        st = nxfs_add_attr(rec, ATTR_EA, ea_data, ea_size);
        if (st != NXFS_OK) {
            free(rec_buf);
            return st;
        }
    }

    st = nxfs_write_mft_record(vol, inode, rec);
    free(rec_buf);
    return st;
}

nxfs_status_t nxfs_set_ea(nxfs_volume_t *vol, const char *path, const nxfs_ea_t *ea)
{
    if (!vol || !path || !ea || ea->name_len == 0 || ea->name_len >= 64)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    uint8_t *ea_data = NULL;
    uint32_t ea_size = 0;
    nxfs_status_t st = nxfs_get_ea_data(vol, inode, &ea_data, &ea_size);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    /* Find and replace existing EA with same name */
    uint32_t new_size = ea_size;
    uint8_t *new_data = ea_data;

    /* Remove old EA if exists */
    uint32_t offset = 0;
    while (offset + sizeof(nxfs_ea_entry_t) <= ea_size) {
        nxfs_ea_entry_t *entry = (nxfs_ea_entry_t *)(ea_data + offset);
        if (entry->next_offset == 0 && offset + sizeof(nxfs_ea_entry_t) < ea_size)
            break;
        if (entry->name_len == ea->name_len &&
            memcmp(ea_data + offset + sizeof(nxfs_ea_entry_t), ea->name, ea->name_len) == 0) {
            /* Found - remove this entry */
            uint32_t entry_total = sizeof(nxfs_ea_entry_t) + entry->name_len + entry->value_len;
            entry_total = (entry_total + 3) & ~3; /* Align to 4 bytes */
            memmove(ea_data + offset, ea_data + offset + entry_total, ea_size - offset - entry_total);
            new_size -= entry_total;
            break;
        }
        if (entry->next_offset == 0)
            break;
        offset += entry->next_offset;
    }

    /* Add new EA entry */
    uint32_t entry_total = sizeof(nxfs_ea_entry_t) + ea->name_len + ea->value_len;
    entry_total = (entry_total + 3) & ~3; /* Align to 4 bytes */

    uint8_t *temp = realloc(new_data, new_size + entry_total);
    if (!temp) {
        free(new_data);
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOMEM;
    }
    new_data = temp;

    nxfs_ea_entry_t *new_entry = (nxfs_ea_entry_t *)(new_data + new_size);
    new_entry->next_offset = 0;
    new_entry->flags = ea->flags;
    new_entry->name_len = ea->name_len;
    new_entry->value_len = ea->value_len;
    memcpy(new_data + new_size + sizeof(nxfs_ea_entry_t), ea->name, ea->name_len);
    if (ea->value_len > 0 && ea->value)
        memcpy(new_data + new_size + sizeof(nxfs_ea_entry_t) + ea->name_len, ea->value, ea->value_len);

    new_size += entry_total;

    st = nxfs_set_ea_data(vol, inode, new_data, new_size);
    free(new_data);
    nxfs_journal_commit(vol, txid);
    return st;
}

nxfs_status_t nxfs_get_ea(nxfs_volume_t *vol, const char *path, const char *name, nxfs_ea_t *ea)
{
    if (!vol || !path || !name || !ea)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *ea_data = NULL;
    uint32_t ea_size = 0;
    nxfs_status_t st = nxfs_get_ea_data(vol, inode, &ea_data, &ea_size);
    if (st != NXFS_OK)
        return st;

    if (!ea_data) {
        return NXFS_ERR_NOTFOUND;
    }

    uint32_t name_len = strlen(name);
    uint32_t offset = 0;
    while (offset + sizeof(nxfs_ea_entry_t) <= ea_size) {
        nxfs_ea_entry_t *entry = (nxfs_ea_entry_t *)(ea_data + offset);
        if (entry->name_len == name_len &&
            memcmp(ea_data + offset + sizeof(nxfs_ea_entry_t), name, name_len) == 0) {
            /* Found */
            ea->name_len = entry->name_len;
            memcpy(ea->name, ea_data + offset + sizeof(nxfs_ea_entry_t), entry->name_len);
            ea->name[entry->name_len] = '\0';
            ea->flags = entry->flags;
            ea->value_len = entry->value_len;
            if (entry->value_len > 0) {
                ea->value = malloc(entry->value_len);
                if (ea->value) {
                    memcpy(ea->value, ea_data + offset + sizeof(nxfs_ea_entry_t) + entry->name_len,
                           entry->value_len);
                }
            } else {
                ea->value = NULL;
            }
            free(ea_data);
            return NXFS_OK;
        }
        if (entry->next_offset == 0)
            break;
        offset += entry->next_offset;
    }

    free(ea_data);
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_delete_ea(nxfs_volume_t *vol, const char *path, const char *name)
{
    if (!vol || !path || !name)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    uint8_t *ea_data = NULL;
    uint32_t ea_size = 0;
    nxfs_status_t st = nxfs_get_ea_data(vol, inode, &ea_data, &ea_size);
    if (st != NXFS_OK) {
        nxfs_journal_commit(vol, txid);
        return st;
    }

    if (!ea_data) {
        nxfs_journal_commit(vol, txid);
        return NXFS_ERR_NOTFOUND;
    }

    uint32_t name_len = strlen(name);
    uint32_t offset = 0;
    while (offset + sizeof(nxfs_ea_entry_t) <= ea_size) {
        nxfs_ea_entry_t *entry = (nxfs_ea_entry_t *)(ea_data + offset);
        if (entry->name_len == name_len &&
            memcmp(ea_data + offset + sizeof(nxfs_ea_entry_t), name, name_len) == 0) {
            uint32_t entry_total = sizeof(nxfs_ea_entry_t) + entry->name_len + entry->value_len;
            entry_total = (entry_total + 3) & ~3;
            memmove(ea_data + offset, ea_data + offset + entry_total, ea_size - offset - entry_total);
            ea_size -= entry_total;
            st = nxfs_set_ea_data(vol, inode, ea_data, ea_size);
            free(ea_data);
            nxfs_journal_commit(vol, txid);
            return st;
        }
        if (entry->next_offset == 0)
            break;
        offset += entry->next_offset;
    }

    free(ea_data);
    nxfs_journal_commit(vol, txid);
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_list_ea(nxfs_volume_t *vol, const char *path, char *buf, uint32_t *buf_size)
{
    if (!vol || !path || !buf || !buf_size)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *ea_data = NULL;
    uint32_t ea_size = 0;
    nxfs_status_t st = nxfs_get_ea_data(vol, inode, &ea_data, &ea_size);
    if (st != NXFS_OK)
        return st;

    if (!ea_data) {
        *buf_size = 0;
        return NXFS_OK;
    }

    uint32_t pos = 0;
    uint32_t offset = 0;
    while (offset + sizeof(nxfs_ea_entry_t) <= ea_size) {
        nxfs_ea_entry_t *entry = (nxfs_ea_entry_t *)(ea_data + offset);
        if (pos + entry->name_len + 1 > *buf_size) {
            free(ea_data);
            return NXFS_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(buf + pos, ea_data + offset + sizeof(nxfs_ea_entry_t), entry->name_len);
        pos += entry->name_len;
        buf[pos++] = '\0';
        if (entry->next_offset == 0)
            break;
        offset += entry->next_offset;
    }

    *buf_size = pos;
    free(ea_data);
    return NXFS_OK;
}

/* Alternate Data Stream operations */

/* Find a named data stream attribute in an MFT record */
static nxfs_attr_header_t *nxfs_find_stream(mft_record_header_t *record, const char *stream_name)
{
    if (!record || !stream_name)
        return NULL;

    uint16_t offset = record->attrs_offset;
    while (offset < record->bytes_used) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + offset);
        if (attr->type == ATTR_END || attr->length == 0)
            break;

        if (attr->type == ATTR_DATA && attr->name_length > 0) {
            /* Check if this is the named stream we're looking for */
            wchar_t *name = (wchar_t *)((uint8_t *)attr + attr->name_offset);
            uint32_t name_len = attr->name_length / sizeof(wchar_t);
            if (name_len == strlen(stream_name)) {
                int match = 1;
                for (uint32_t i = 0; i < name_len; i++) {
                    if (name[i] != (wchar_t)stream_name[i]) {
                        match = 0;
                        break;
                    }
                }
                if (match)
                    return attr;
            }
        }
        offset += attr->length;
    }
    return NULL;
}

nxfs_status_t nxfs_stream_open(nxfs_volume_t *vol, const char *path, const char *stream_name,
                                uint32_t flags, nxfs_file_handle_t **handle)
{
    if (!vol || !path || !stream_name || !handle)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_attr_header_t *stream_attr = nxfs_find_stream(rec, stream_name);

    if (!stream_attr && (flags & NXFS_O_CREATE)) {
        /* Create new named data stream */
        uint32_t name_len = strlen(stream_name);
        uint32_t name_size = name_len * sizeof(wchar_t);

        /* Build attribute with name */
        uint32_t total_size = sizeof(nxfs_attr_header_t) + name_size + 4;
        uint8_t *attr_buf = calloc(1, total_size);
        if (!attr_buf)
            return NXFS_ERR_NOMEM;

        nxfs_attr_header_t *ah = (nxfs_attr_header_t *)attr_buf;
        ah->type = ATTR_DATA;
        ah->length = total_size;
        ah->non_resident = 0;
        ah->name_length = name_size;
        ah->name_offset = sizeof(nxfs_attr_header_t);
        ah->attribute_id = rec->next_attr_id++;

        /* Convert stream name to wide chars */
        wchar_t *wname = (wchar_t *)(attr_buf + sizeof(nxfs_attr_header_t));
        for (uint32_t i = 0; i < name_len; i++)
            wname[i] = (wchar_t)stream_name[i];

        st = nxfs_add_attr(rec, ATTR_DATA, attr_buf + sizeof(nxfs_attr_header_t), total_size - sizeof(nxfs_attr_header_t));
        free(attr_buf);
        if (st != NXFS_OK) { free(rec_buf); return st; }

        st = nxfs_write_mft_record(vol, inode, rec);
        if (st != NXFS_OK) { free(rec_buf); return st; }

        /* Re-read to find the new attribute */
        st = nxfs_read_mft_record(vol, inode, rec);
        if (st != NXFS_OK) { free(rec_buf); return st; }
        stream_attr = nxfs_find_stream(rec, stream_name);
    }

    if (!stream_attr) { free(rec_buf); return NXFS_ERR_NOTFOUND; }

    nxfs_file_handle_t *fh = (nxfs_file_handle_t *)malloc(sizeof(nxfs_file_handle_t));
    if (!fh) { free(rec_buf); return NXFS_ERR_NOMEM; }

    fh->volume = vol;
    fh->inode = inode;
    fh->position = 0;
    fh->flags = flags;
    fh->ref_count = 1;
    fh->owner = inode;

    *handle = fh;
    free(rec_buf);
    return NXFS_OK;
}

nxfs_status_t nxfs_stream_delete(nxfs_volume_t *vol, const char *path, const char *stream_name)
{
    if (!vol || !path || !stream_name)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_attr_header_t *stream_attr = nxfs_find_stream(rec, stream_name);
    if (!stream_attr) { free(rec_buf); return NXFS_ERR_NOTFOUND; }

    /* Remove the named stream attribute by its type+name */
    /* We need to find the offset and manually remove it */
    uint16_t offset = rec->attrs_offset;
    while (offset < rec->bytes_used) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
        if (attr == stream_attr) {
            uint16_t len = attr->length;
            memmove((uint8_t *)rec + offset, (uint8_t *)rec + offset + len,
                    rec->bytes_used - offset - len);
            rec->bytes_used -= len;
            st = nxfs_write_mft_record(vol, inode, rec);
            free(rec_buf);
            return st;
        }
        if (attr->type == ATTR_END || attr->length == 0)
            break;
        offset += attr->length;
    }

    free(rec_buf);
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_stream_list(nxfs_volume_t *vol, const char *path, char *buf, uint32_t *buf_size)
{
    if (!vol || !path || !buf || !buf_size)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    uint32_t pos = 0;
    uint16_t offset = rec->attrs_offset;
    while (offset < rec->bytes_used) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)rec + offset);
        if (attr->type == ATTR_END || attr->length == 0)
            break;

        if (attr->type == ATTR_DATA && attr->name_length > 0) {
            wchar_t *name = (wchar_t *)((uint8_t *)attr + attr->name_offset);
            uint32_t name_len = attr->name_length / sizeof(wchar_t);
            if (pos + name_len + 1 > *buf_size) {
                free(rec_buf);
                return NXFS_ERR_BUFFER_TOO_SMALL;
            }
            for (uint32_t i = 0; i < name_len; i++)
                buf[pos++] = (char)name[i];
            buf[pos++] = '\0';
        }
        offset += attr->length;
    }

    *buf_size = pos;
    free(rec_buf);
    return NXFS_OK;
}

/* Reparse point operations */

nxfs_status_t nxfs_set_reparse_point(nxfs_volume_t *vol, const char *path,
                                       uint32_t tag, const void *data, uint32_t data_len)
{
    if (!vol || !path || (!data && data_len > 0))
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    /* Remove existing reparse point if any */
    nxfs_remove_attr(rec, ATTR_REPARSE_POINT);

    /* Build reparse point attribute */
    uint32_t total_size = sizeof(nxfs_reparse_point_t) + data_len;
    uint8_t *rp_buf = calloc(1, total_size);
    if (!rp_buf)
        return NXFS_ERR_NOMEM;

    nxfs_reparse_point_t *rp = (nxfs_reparse_point_t *)rp_buf;
    rp->reparse_tag = tag;
    rp->reparse_data_length = data_len;
    if (data && data_len > 0)
        memcpy(rp->reparse_data, data, data_len);

    st = nxfs_add_attr(rec, ATTR_REPARSE_POINT, rp_buf, total_size);
    free(rp_buf);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    st = nxfs_write_mft_record(vol, inode, rec);
    free(rec_buf);
    return st;
}

nxfs_status_t nxfs_get_reparse_point(nxfs_volume_t *vol, const char *path,
                                       uint32_t *tag, void *data, uint32_t *data_len)
{
    if (!vol || !path || !tag || !data_len)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    nxfs_attr_header_t *rp_attr = nxfs_find_attr(rec, ATTR_REPARSE_POINT);
    if (!rp_attr)
        return NXFS_ERR_NOTFOUND;

    nxfs_reparse_point_t *rp = (nxfs_reparse_point_t *)((uint8_t *)rp_attr + sizeof(nxfs_attr_header_t));
    *tag = rp->reparse_tag;

    uint32_t copy_len = rp->reparse_data_length;
    if (copy_len > *data_len)
        copy_len = *data_len;

    if (copy_len > 0 && data)
        memcpy(data, rp->reparse_data, copy_len);
    *data_len = rp->reparse_data_length;

    return NXFS_OK;
}

nxfs_status_t nxfs_delete_reparse_point(nxfs_volume_t *vol, const char *path)
{
    if (!vol || !path)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    st = nxfs_remove_attr(rec, ATTR_REPARSE_POINT);
    if (st != NXFS_OK)
        return st;

    return nxfs_write_mft_record(vol, inode, rec);
}

nxfs_status_t nxfs_readlink(nxfs_volume_t *vol, const char *path, char *buf, uint32_t buf_size)
{
    if (!vol || !path || !buf || buf_size == 0)
        return NXFS_ERR_INVAL;

    uint32_t tag = 0;
    uint32_t data_len = buf_size;
    nxfs_status_t st = nxfs_get_reparse_point(vol, path, &tag, buf, &data_len);
    if (st != NXFS_OK)
        return st;

    if (tag != NXFS_REPARSE_TAG_SYMLINK)
        return NXFS_ERR_INVAL;

    /* Ensure null termination */
    if (data_len < buf_size)
        buf[data_len] = '\0';
    else
        buf[buf_size - 1] = '\0';

    return NXFS_OK;
}

/* Object ID operations */

nxfs_status_t nxfs_set_object_id(nxfs_volume_t *vol, const char *path, const nxfs_uuid_t *oid)
{
    if (!vol || !path || !oid)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    nxfs_remove_attr(rec, ATTR_OBJECT_ID);
    st = nxfs_add_attr(rec, ATTR_OBJECT_ID, oid, sizeof(nxfs_uuid_t));
    if (st != NXFS_OK)
        return st;

    return nxfs_write_mft_record(vol, inode, rec);
}

nxfs_status_t nxfs_get_object_id(nxfs_volume_t *vol, const char *path, nxfs_uuid_t *oid)
{
    if (!vol || !path || !oid)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    nxfs_attr_header_t *oid_attr = nxfs_find_attr(rec, ATTR_OBJECT_ID);
    if (!oid_attr)
        return NXFS_ERR_NOTFOUND;

    memcpy(oid, (uint8_t *)oid_attr + sizeof(nxfs_attr_header_t), sizeof(nxfs_uuid_t));
    return NXFS_OK;
}

/* Sparse file operations */

nxfs_status_t nxfs_set_sparse(nxfs_volume_t *vol, const char *path, nxfs_bool_t sparse)
{
    if (!vol || !path)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    if (sparse) {
        rec->flags |= MFT_FLAG_SPARSE;
        /* Add sparse attribute if not present */
        nxfs_attr_header_t *sp_attr = nxfs_find_attr(rec, ATTR_SPARSE);
        if (!sp_attr) {
            uint64_t zero = 0;
            nxfs_add_attr(rec, ATTR_SPARSE, &zero, sizeof(zero));
        }
    } else {
        rec->flags &= ~MFT_FLAG_SPARSE;
        nxfs_remove_attr(rec, ATTR_SPARSE);
    }

    return nxfs_write_mft_record(vol, inode, rec);
}

nxfs_status_t nxfs_fsctl_query_sparse(nxfs_volume_t *vol, const char *path, nxfs_bool_t *sparse)
{
    if (!vol || !path || !sparse)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_find_file(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTFOUND;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, inode, rec);
    if (st != NXFS_OK)
        return st;

    *sparse = (rec->flags & MFT_FLAG_SPARSE) ? NXFS_TRUE : NXFS_FALSE;
    return NXFS_OK;
}
