/*
 * dir.c - Directory Operations (STEP 3.8)
 */

#include "nxfs/dir.h"
#include "nxfs/index.h"
#include <stdlib.h>
#include <string.h>

static nxfs_inode_t nxfs_dir_resolve(nxfs_volume_t *vol, const char *path);

static nxfs_inode_t nxfs_dir_lookup(nxfs_volume_t *vol, nxfs_inode_t dir_inode, const char *name)
{
    nxfs_inode_t result = 0;
    nxfs_status_t st = nxfs_btree_lookup(vol, dir_inode, name, &result);
    return (st == NXFS_OK) ? result : 0;
}

static nxfs_inode_t nxfs_dir_resolve(nxfs_volume_t *vol, const char *path)
{
    if (!vol || !path || path[0] == '\0')
        return 0;

    if (strcmp(path, "/") == 0)
        return vol->root_inode;

    const char *p = path;
    if (*p == '/') p++;

    nxfs_inode_t current = vol->root_inode;
    char component[NXFS_MAX_NAME];

    while (*p) {
        const char *slash = strchr(p, '/');
        uint32_t len;
        if (slash) {
            len = slash - p;
            if (len >= sizeof(component)) return 0;
            memcpy(component, p, len);
            component[len] = '\0';
            p = slash + 1;
        } else {
            len = strlen(p);
            if (len >= sizeof(component)) return 0;
            memcpy(component, p, len);
            component[len] = '\0';
            p += len;
        }
        if (len == 0) continue;

        current = nxfs_dir_lookup(vol, current, component);
        if (current == 0) return 0;
    }
    return current;
}

static nxfs_status_t nxfs_dir_add_entry(nxfs_volume_t *vol, nxfs_inode_t dir_inode, nxfs_inode_t file_inode)
{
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

nxfs_status_t nxfs_dir_open(nxfs_volume_t *vol, const char *path, nxfs_dir_handle_t **handle)
{
    if (!vol || !path || !handle)
        return NXFS_ERR_INVAL;

    nxfs_inode_t inode = nxfs_dir_resolve(vol, path);
    if (inode == 0)
        return NXFS_ERR_NOTDIR;

    nxfs_dir_handle_t *dh = (nxfs_dir_handle_t *)malloc(sizeof(nxfs_dir_handle_t));
    if (!dh)
        return NXFS_ERR_NOMEM;

    dh->volume = vol;
    dh->inode = inode;
    dh->position = 0;
    dh->ref_count = 1;

    *handle = dh;
    return NXFS_OK;
}

nxfs_status_t nxfs_dir_close(nxfs_dir_handle_t *handle)
{
    if (!handle) return NXFS_ERR_INVAL;
    handle->ref_count--;
    if (handle->ref_count <= 0) free(handle);
    return NXFS_OK;
}

nxfs_status_t nxfs_dir_read(nxfs_dir_handle_t *handle, nxfs_dirent_t *entry)
{
    if (!handle || !entry) return NXFS_ERR_INVAL;

    nxfs_inode_t inodes[1];
    uint32_t total = 0;
    nxfs_status_t st = nxfs_btree_read_entries(handle->volume, handle->inode,
                                               (uint32_t)handle->position,
                                               inodes, 1, &total);
    if (st != NXFS_OK)
        return st;

    if ((uint32_t)handle->position >= total)
        return NXFS_ERR_NOTFOUND;

    entry->inode = inodes[0];

    uint8_t *child_rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!child_rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *child_rec = (mft_record_header_t *)child_rec_buf;
    if (nxfs_read_mft_record(handle->volume, inodes[0], child_rec) == NXFS_OK) {
        entry->type = (child_rec->flags & MFT_FLAG_DIRECTORY) ? NXFS_FILE_DIR : NXFS_FILE_REGULAR;
        entry->attributes = child_rec->flags;

        nxfs_attr_header_t *fn_attr = nxfs_find_attr(child_rec, ATTR_FILE_NAME);
        if (fn_attr) {
            nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
            entry->size = fn->file_size;
            uint32_t name_len = fn->filename_length / sizeof(wchar_t);
            if (name_len >= sizeof(entry->name))
                name_len = sizeof(entry->name) - 1;
            for (uint32_t i = 0; i < name_len; i++)
                entry->name[i] = (char)fn->filename[i];
            entry->name[name_len] = '\0';
        } else {
            entry->name[0] = '\0';
            entry->size = 0;
        }
    } else {
        entry->type = NXFS_FILE_REGULAR;
        entry->size = 0;
        entry->name[0] = '\0';
    }
    free(child_rec_buf);

    handle->position++;
    return NXFS_OK;
}

nxfs_status_t nxfs_dir_seek(nxfs_dir_handle_t *handle, uint64_t position)
{
    if (!handle) return NXFS_ERR_INVAL;
    handle->position = position;
    return NXFS_OK;
}

nxfs_status_t nxfs_dir_create(nxfs_volume_t *vol, const char *path, uint32_t attrs)
{
    if (!vol || !path) return NXFS_ERR_INVAL;

    /* Quick existence check: resolve full path, return EXISTS if found */
    nxfs_inode_t existing = nxfs_dir_resolve(vol, path);
    if (existing != 0)
        return NXFS_ERR_EXISTS;

    /* Begin journal transaction for directory creation */
    nxfs_txid_t txid = 0;
    nxfs_journal_begin(vol, &txid);

    nxfs_inode_t inode = nxfs_alloc_inode(vol);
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
    rec->flags = MFT_FLAG_IN_USE | MFT_FLAG_DIRECTORY;
    rec->mft_record_num = inode;
    rec->attrs_offset = sizeof(mft_record_header_t);
    rec->bytes_used = sizeof(mft_record_header_t);
    rec->bytes_allocated = NXFS_MFT_RECORD_SIZE;

    nxfs_attr_standard_info_t si;
    memset(&si, 0, sizeof(si));
    si.file_attributes = attrs | NXFS_ATTR_ARCHIVE;
    nxfs_status_t st = nxfs_add_attr(rec, ATTR_STANDARD_INFO, &si, sizeof(si));
    if (st != NXFS_OK) { free(rec_buf); nxfs_journal_commit(vol, txid); return st; }

    /* Add index root attribute with space for entries (32 to fit in 1024-byte MFT record).
     * This is MANDATORY for directories — without it, btree_insert will fail with
     * ERR_CORRUPT. Fail the entire create if we can't add it. */
    uint32_t idx_size = sizeof(nxfs_index_root_header_t) + 32 * sizeof(nxfs_index_entry_header_t);
    uint8_t *idx_buf = calloc(1, idx_size);
    if (!idx_buf) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_NOMEM; }
    nxfs_index_root_header_t *root = (nxfs_index_root_header_t *)idx_buf;
    root->index_type = 0;
    root->collation_rule = 0;
    root->index_block_size = NXFS_MFT_RECORD_SIZE;
    st = nxfs_add_attr(rec, ATTR_INDEX_ROOT, idx_buf, idx_size);
    free(idx_buf);
    if (st != NXFS_OK) { free(rec_buf); nxfs_journal_commit(vol, txid); return st; }

    /* Find parent and add entry */
    const char *name = strrchr(path, '/');
    nxfs_inode_t parent = vol->root_inode;
    if (name) {
        size_t path_len = name - path;
        if (path_len > 1) {
            char parent_path[NXFS_MAX_PATH];
            if (path_len >= sizeof(parent_path)) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_INVAL; }
            memcpy(parent_path, path, path_len);
            parent_path[path_len] = '\0';
            parent = nxfs_dir_resolve(vol, parent_path);
            if (parent == 0) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_NOTFOUND; }
        }
    }

    /* Add file name attribute (after parent is resolved) */
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    uint32_t name_len = strlen(leaf);
    uint32_t fn_size = sizeof(nxfs_attr_filename_t) + (name_len + 1) * sizeof(wchar_t);
    uint8_t *fn_buf = calloc(1, fn_size);
    if (!fn_buf) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_NOMEM; }
    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)fn_buf;
    fn->parent_directory = parent;
    fn->file_attributes = attrs | NXFS_ATTR_ARCHIVE;
    fn->filename_length = name_len * sizeof(wchar_t);
    fn->namespace = 1;
    fn->file_size = 0;
    fn->allocated_size = 0;
    for (uint32_t i = 0; i < name_len; i++)
        fn->filename[i] = (wchar_t)leaf[i];
    st = nxfs_add_attr(rec, ATTR_FILE_NAME, fn_buf, fn_size);
    free(fn_buf);
    if (st != NXFS_OK) { free(rec_buf); nxfs_journal_commit(vol, txid); return st; }
    if (name) {
        size_t path_len = name - path;
        if (path_len > 1) {
            char parent_path[NXFS_MAX_PATH];
            if (path_len >= sizeof(parent_path)) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_INVAL; }
            memcpy(parent_path, path, path_len);
            parent_path[path_len] = '\0';
            parent = nxfs_dir_resolve(vol, parent_path);
            if (parent == 0) { free(rec_buf); nxfs_journal_commit(vol, txid); return NXFS_ERR_NOTFOUND; }
        }
    }

    st = nxfs_write_mft_record(vol, inode, rec);
    if (st != NXFS_OK) {
        free(rec_buf);
        nxfs_journal_commit(vol, txid);
        return st;
    }

    st = nxfs_dir_add_entry(vol, parent, inode);
    free(rec_buf);
    nxfs_journal_commit(vol, txid);
    return st;
}

nxfs_status_t nxfs_dir_delete(nxfs_volume_t *vol, const char *path)
{
    if (!nxfs_dir_is_empty(vol, path))
        return NXFS_ERR_NOTEMPTY;

    return nxfs_file_delete(vol, path);
}

nxfs_status_t nxfs_dir_rename(nxfs_volume_t *vol, const char *old_path, const char *new_path)
{
    return nxfs_file_rename(vol, old_path, new_path);
}

nxfs_bool_t nxfs_dir_is_empty(nxfs_volume_t *vol, const char *path)
{
    nxfs_dir_handle_t *dh = NULL;
    if (nxfs_dir_open(vol, path, &dh) != NXFS_OK)
        return NXFS_TRUE;

    nxfs_dirent_t entry;
    nxfs_bool_t empty = (nxfs_dir_read(dh, &entry) != NXFS_OK);

    nxfs_dir_close(dh);
    return empty;
}
