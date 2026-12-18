/*
 * indexing.c - Indexing Engine (STEP 3.17)
 */

#include "nxfs/indexing.h"
#include <string.h>

nxfs_status_t nxfs_indexing_init(nxfs_indexing_engine_t *engine, nxfs_volume_t *vol)
{
    if (!engine || !vol) return NXFS_ERR_INVAL;
    memset(engine, 0, sizeof(nxfs_indexing_engine_t));
    engine->volume = vol;
    engine->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_indexing_enable(nxfs_indexing_engine_t *engine)
{
    if (!engine) return NXFS_ERR_INVAL;
    engine->enabled = NXFS_TRUE;
    return NXFS_OK;
}

nxfs_status_t nxfs_indexing_disable(nxfs_indexing_engine_t *engine)
{
    if (!engine) return NXFS_ERR_INVAL;
    engine->enabled = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nxfs_indexing_index_file(nxfs_indexing_engine_t *engine, nxfs_inode_t inode)
{
    if (!engine || !engine->enabled) return NXFS_ERR_INVAL;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(engine->volume, inode, rec);
    if (st != NXFS_OK) return st;

    nxfs_attr_header_t *fn_attr = nxfs_find_attr(rec, ATTR_FILE_NAME);
    if (fn_attr) {
        nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
        char name_buf[NXFS_MAX_NAME];
        uint32_t name_len = fn->filename_length / sizeof(wchar_t);
        if (name_len >= sizeof(name_buf))
            name_len = sizeof(name_buf) - 1;
        for (uint32_t i = 0; i < name_len; i++)
            name_buf[i] = (char)fn->filename[i];
        name_buf[name_len] = '\0';

        if (engine->nix)
            nix_add_entry(engine->nix, "filename", name_buf, inode);
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_indexing_remove_file(nxfs_indexing_engine_t *engine, nxfs_inode_t inode)
{
    (void)inode;
    if (!engine || !engine->enabled) return NXFS_ERR_INVAL;
    return NXFS_OK;
}

nxfs_status_t nxfs_indexing_search(nxfs_indexing_engine_t *engine, const char *pattern,
                                    uint64_t *results, uint32_t *count)
{
    if (!engine || !engine->enabled || !pattern || !results || !count)
        return NXFS_ERR_INVAL;

    *count = 0;

    if (!engine->nix)
        return NXFS_OK;

    return nix_search(engine->nix, "filename", pattern, results, count);
}

nxfs_status_t nxfs_indexing_rebuild(nxfs_indexing_engine_t *engine)
{
    if (!engine || !engine->enabled) return NXFS_ERR_INVAL;

    uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    for (nxfs_inode_t i = 0; i < 10000; i++) {
        if (nxfs_read_mft_record(engine->volume, i, rec) == NXFS_OK) {
            if (rec->flags & MFT_FLAG_IN_USE) {
                nxfs_indexing_index_file(engine, i);
            }
        }
    }

    return NXFS_OK;
}
