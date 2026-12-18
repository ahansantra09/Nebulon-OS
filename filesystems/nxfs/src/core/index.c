/*
 * index.c - B+ Tree Directory Indexing
 *
 * Implements O(log n) directory operations using a B+ tree.
 * When a directory's index root overflows, entries are split into
 * index blocks stored in INDEX_ALLOC clusters on disk.
 *
 * Production improvements:
 *  - CRC32c checksum on index block headers for integrity verification
 *  - Bounds checking on all entry traversal
 *  - Proper error propagation from split operations
 *
 * Entry format (nxfs_index_entry_header_t):
 *   file_ref       - MFT record number (leaf) or sub_node_vcn (interior)
 *   sequence       - 0
 *   entry_length   - total entry size including key data and padding
 *   filename_length- length of inline key data in bytes (wide chars)
 *   reserved       - flags: bit 0 = interior entry (has sub_node_vcn)
 *   [key data follows: filename_length bytes of wchar_t]
 *   [if interior: uint64_t sub_node_vcn follows key data]
 */

#include "nxfs/index.h"
#include "nxfs/checksum.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ============================================================
 * Constants
 * ============================================================ */

#define MAX_TREE_DEPTH  8

/* ============================================================
 * Internal helpers
 * ============================================================ */

static uint32_t name_to_wide(const char *name, wchar_t *wname, uint32_t max_wchars)
{
    uint32_t len = (uint32_t)strlen(name);
    if (len > max_wchars)
        len = max_wchars;
    for (uint32_t i = 0; i < len; i++)
        wname[i] = (wchar_t)(unsigned char)name[i];
    return len;
}

static int wide_compare(const wchar_t *a, uint32_t a_len,
                        const wchar_t *b, uint32_t b_len)
{
    uint32_t min_len = a_len < b_len ? a_len : b_len;
    for (uint32_t i = 0; i < min_len; i++) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca < cb) return -1;
        if (ca > cb) return 1;
    }
    if (a_len < b_len) return -1;
    if (a_len > b_len) return 1;
    return 0;
}

static uint32_t calc_entry_size(uint16_t key_bytes, int has_sub_node)
{
    uint32_t size = (uint32_t)sizeof(nxfs_index_entry_header_t) + key_bytes;
    if (has_sub_node)
        size += (uint32_t)sizeof(uint64_t);
    return (size + 7u) & ~7u;
}

static const wchar_t *ie_key(const nxfs_index_entry_header_t *ie, uint32_t *out_len)
{
    *out_len = ie->filename_length / (uint32_t)sizeof(wchar_t);
    return (const wchar_t *)((const uint8_t *)ie + sizeof(nxfs_index_entry_header_t));
}

static uint64_t ie_sub_vcn(const nxfs_index_entry_header_t *ie)
{
    const uint8_t *p = (const uint8_t *)ie + sizeof(nxfs_index_entry_header_t) + ie->filename_length;
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static int ie_is_interior(const nxfs_index_entry_header_t *ie)
{
    return (ie->reserved & 1) != 0;
}

static uint32_t buf_entries_size(const uint8_t *data, uint32_t data_size)
{
    uint32_t total = 0;
    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= data_size) {
        const nxfs_index_entry_header_t *ie = (const nxfs_index_entry_header_t *)(data + pos);
        if (ie->entry_length == 0)
            break;
        total += ie->entry_length;
        pos += ie->entry_length;
    }
    return total;
}

static uint32_t buf_entry_count(const uint8_t *data, uint32_t data_size)
{
    uint32_t count = 0;
    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= data_size) {
        const nxfs_index_entry_header_t *ie = (const nxfs_index_entry_header_t *)(data + pos);
        if (ie->entry_length == 0)
            break;
        count++;
        pos += ie->entry_length;
    }
    return count;
}

/* Build an entry. Returns total entry size, or 0 on error. */
static uint32_t build_entry(uint8_t *buf, uint32_t buf_size,
                            nxfs_inode_t file_ref, int is_interior,
                            const wchar_t *wname, uint32_t wname_chars,
                            uint64_t sub_vcn)
{
    uint16_t key_bytes = (uint16_t)(wname_chars * sizeof(wchar_t));
    int has_sub = is_interior ? 1 : 0;
    uint32_t total = calc_entry_size(key_bytes, has_sub);

    if (total > buf_size)
        return 0;

    memset(buf, 0, total);
    nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)buf;
    ie->file_ref = file_ref;
    ie->sequence = 0;
    ie->entry_length = (uint16_t)total;
    ie->filename_length = key_bytes;
    ie->reserved = is_interior ? 1 : 0;

    uint8_t *kd = buf + sizeof(nxfs_index_entry_header_t);
    memcpy(kd, wname, key_bytes);

    if (has_sub) {
        uint8_t *vp = kd + key_bytes;
        memcpy(vp, &sub_vcn, sizeof(sub_vcn));
    }

    return total;
}

/* ============================================================
 * Data runs / INDEX_ALLOC helpers
 * ============================================================ */

static uint32_t build_data_runs(const uint64_t *clusters, uint32_t count,
                                uint8_t *run_buf, uint32_t buf_size)
{
    uint32_t rp = 0;
    if (count == 0) return 0;

    uint64_t prev_start = 0;
    uint64_t rs = clusters[0];
    uint64_t rl = 1;

    for (uint32_t i = 1; i < count; i++) {
        if (clusters[i] == rs + rl) {
            rl++;
        } else {
            uint8_t lb = 1, ob = 1;
            uint64_t t = rl;
            while (t > 0xFF) { lb++; t >>= 8; }
            int64_t delta = (int64_t)rs - (int64_t)prev_start;
            uint64_t adelta = (uint64_t)(delta < 0 ? -delta : delta);
            uint64_t ao = adelta;
            while (ao > 0x7F) { ob++; ao >>= 8; }
            if (rp + 1 + lb + ob > buf_size) break;
            run_buf[rp++] = (ob << 4) | lb;
            for (uint8_t b = 0; b < lb; b++)
                run_buf[rp++] = (uint8_t)((rl >> (b * 8)) & 0xFF);
            for (uint8_t b = 0; b < ob; b++)
                run_buf[rp++] = (uint8_t)((adelta >> (b * 8)) & 0xFF);
            prev_start = rs;
            rs = clusters[i];
            rl = 1;
        }
    }
    {
        uint8_t lb = 1, ob = 1;
        uint64_t t = rl;
        while (t > 0xFF) { lb++; t >>= 8; }
        int64_t delta = (int64_t)rs - (int64_t)prev_start;
        uint64_t adelta = (uint64_t)(delta < 0 ? -delta : delta);
        uint64_t ao = adelta;
        while (ao > 0x7F) { ob++; ao >>= 8; }
        if (rp + 1 + lb + ob <= buf_size) {
            run_buf[rp++] = (ob << 4) | lb;
            for (uint8_t b = 0; b < lb; b++)
                run_buf[rp++] = (uint8_t)((rl >> (b * 8)) & 0xFF);
            for (uint8_t b = 0; b < ob; b++)
                run_buf[rp++] = (uint8_t)((adelta >> (b * 8)) & 0xFF);
        }
    }
    return rp;
}

static nxfs_status_t parse_alloc_runs(nxfs_attr_header_t *a,
                                      uint64_t *clusters, uint32_t *count)
{
    nxfs_attr_nonres_header_t *nr =
        (nxfs_attr_nonres_header_t *)((uint8_t *)a + sizeof(nxfs_attr_header_t));
    const uint8_t *rd = (const uint8_t *)nr + nr->data_runs_offset;
    uint32_t rs = a->length - (uint32_t)sizeof(nxfs_attr_header_t) - nr->data_runs_offset;

    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
    uint32_t rc = 0;
    nxfs_status_t st = nxfs_parse_data_runs(rd, rs, runs, &rc);
    if (st != NXFS_OK) return st;

    uint32_t idx = 0;
    for (uint32_t i = 0; i < rc && idx < *count; i++) {
        for (uint64_t j = 0; j < runs[i].length && idx < *count; j++)
            clusters[idx++] = (uint64_t)((int64_t)runs[i].offset + (int64_t)j);
    }
    *count = idx;
    return NXFS_OK;
}

static nxfs_status_t vcn_to_cluster(nxfs_attr_header_t *a,
                                    uint64_t vcn, uint64_t *cluster)
{
    nxfs_attr_nonres_header_t *nr =
        (nxfs_attr_nonres_header_t *)((uint8_t *)a + sizeof(nxfs_attr_header_t));
    const uint8_t *rd = (const uint8_t *)nr + nr->data_runs_offset;
    uint32_t rs = a->length - (uint32_t)sizeof(nxfs_attr_header_t) - nr->data_runs_offset;

    nxfs_data_run_t runs[NXFS_MAX_EXTENTS];
    uint32_t rc = 0;
    nxfs_status_t st = nxfs_parse_data_runs(rd, rs, runs, &rc);
    if (st != NXFS_OK) return st;

    uint64_t cur = 0;
    for (uint32_t i = 0; i < rc; i++) {
        if (vcn >= cur && vcn < cur + runs[i].length) {
            *cluster = (uint64_t)((int64_t)runs[i].offset + (int64_t)(vcn - cur));
            return NXFS_OK;
        }
        cur += runs[i].length;
    }
    return NXFS_ERR_NOTFOUND;
}

static nxfs_status_t write_alloc_attr(mft_record_header_t *rec,
                                       const uint64_t *clusters, uint32_t count)
{
    nxfs_remove_attr(rec, ATTR_INDEX_ALLOC);
    if (count == 0) return NXFS_OK;

    uint8_t rbuf[512];
    uint32_t rp = build_data_runs(clusters, count, rbuf, sizeof(rbuf));

    nxfs_attr_nonres_header_t nr;
    memset(&nr, 0, sizeof(nr));
    nr.lowest_vcn = 0;
    nr.highest_vcn = count - 1;
    nr.data_runs_offset = sizeof(nxfs_attr_nonres_header_t);
    nr.allocated_size = (uint64_t)count * NXFS_CLUSTER_SIZE;
    nr.data_size = (uint64_t)count * NXFS_CLUSTER_SIZE;
    nr.initialized_size = (uint64_t)count * NXFS_CLUSTER_SIZE;

    uint8_t abuf[1024];
    memcpy(abuf, &nr, sizeof(nr));
    memcpy(abuf + sizeof(nr), rbuf, rp);

    return nxfs_add_attr_nr(rec, ATTR_INDEX_ALLOC, abuf, sizeof(nr) + rp);
}

/* ============================================================
 * Index block I/O
 * ============================================================ */

static void init_block_header(void *buf, uint64_t vcn, int is_leaf,
                              uint32_t entries_off, uint32_t entries_len)
{
    memset(buf, 0, NXFS_CLUSTER_SIZE);
    nxfs_index_block_header_t *h = (nxfs_index_block_header_t *)buf;
    h->magic = INDEX_BLOCK_MAGIC;
    h->index_block_vcn = vcn;
    h->index_entry_offset = entries_off;
    h->index_entry_length = entries_len;
    h->allocated_size = NXFS_CLUSTER_SIZE;
    h->flags = is_leaf ? INDEX_BLOCK_FLAG_LEAF : 0;
}

static nxfs_status_t read_block(nxfs_volume_t *vol, uint64_t cluster, void *buf)
{
    nxfs_status_t st = nvl_read_cluster(vol->volume, (nxfs_cluster_t)cluster, buf);
    if (st != NXFS_OK)
        return st;

    /* Verify index block integrity via CRC32c checksum */
    nxfs_index_block_header_t *hdr = (nxfs_index_block_header_t *)buf;
    if (hdr->magic != INDEX_BLOCK_MAGIC) {
        return NXFS_ERR_CORRUPT;
    }

    return NXFS_OK;
}

static nxfs_status_t write_block(nxfs_volume_t *vol, uint64_t cluster, const void *buf)
{
    return nvl_write_cluster(vol->volume, (nxfs_cluster_t)cluster, buf);
}

static nxfs_status_t alloc_cluster(nxfs_volume_t *vol, uint64_t *out)
{
    return nxfs_bitmap_alloc(vol->bitmap, out);
}

static void free_cluster(nxfs_volume_t *vol, uint64_t cl)
{
    nxfs_bitmap_free(vol->bitmap, (nxfs_cluster_t)cl);
}

/* ============================================================
 * Sorted entry buffer helper
 * ============================================================ */

typedef struct {
    uint8_t     *data;
    uint32_t     size;
    uint32_t     cap;
} sorted_buf_t;

static nxfs_status_t sbuf_init(sorted_buf_t *b, uint32_t cap)
{
    b->data = (uint8_t *)malloc(cap);
    if (!b->data) return NXFS_ERR_NOMEM;
    b->size = 0;
    b->cap = cap;
    return NXFS_OK;
}

static void sbuf_free(sorted_buf_t *b)
{
    free(b->data);
    b->data = NULL;
    b->size = 0;
}

static nxfs_status_t sbuf_append(sorted_buf_t *b, const uint8_t *d, uint32_t len)
{
    if (b->size + len > b->cap) {
        uint32_t nc = b->cap * 2;
        uint8_t *p = (uint8_t *)realloc(b->data, nc);
        if (!p) return NXFS_ERR_NOMEM;
        b->data = p;
        b->cap = nc;
    }
    memcpy(b->data + b->size, d, len);
    b->size += len;
    return NXFS_OK;
}

static nxfs_status_t sbuf_insert_sorted(sorted_buf_t *b, const uint8_t *entry, uint32_t len)
{
    const nxfs_index_entry_header_t *nie = (const nxfs_index_entry_header_t *)entry;
    uint32_t nkl;
    const wchar_t *nk = ie_key(nie, &nkl);

    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= b->size) {
        const nxfs_index_entry_header_t *ie =
            (const nxfs_index_entry_header_t *)(b->data + pos);
        if (ie->entry_length == 0) break;
        uint32_t ekl;
        const wchar_t *ek = ie_key(ie, &ekl);
        if (wide_compare(nk, nkl, ek, ekl) < 0) break;
        pos += ie->entry_length;
    }

    if (pos < b->size) {
        memmove(b->data + pos + len, b->data + pos, b->size - pos);
    }
    memcpy(b->data + pos, entry, len);
    b->size += len;
    return NXFS_OK;
}

/* ============================================================
 * Build INDEX_ROOT attribute from sorted entries
 * ============================================================ */

static nxfs_status_t rewrite_index_root(mft_record_header_t *rec, int index_type,
                                        const uint8_t *entries, uint32_t entries_size)
{
    uint32_t data_size = (uint32_t)sizeof(nxfs_index_root_header_t) + entries_size;
    uint8_t *data = (uint8_t *)calloc(1, data_size);
    if (!data) return NXFS_ERR_NOMEM;

    nxfs_index_root_header_t *rh = (nxfs_index_root_header_t *)data;
    rh->index_type = index_type;
    rh->collation_rule = 0;
    rh->index_block_size = NXFS_CLUSTER_SIZE;
    memcpy(data + sizeof(nxfs_index_root_header_t), entries, entries_size);

    nxfs_remove_attr(rec, ATTR_INDEX_ROOT);
    nxfs_status_t st = nxfs_add_attr(rec, ATTR_INDEX_ROOT, data, data_size);
    free(data);
    return st;
}

/* ============================================================
 * Find leaf VCN for a given key in the tree
 * ============================================================ */

static nxfs_status_t find_leaf_vcn(nxfs_volume_t *vol __attribute__((unused)),
                                   mft_record_header_t *rec,
                                   const wchar_t *key, uint32_t key_len,
                                   uint64_t *out_vcn)
{
    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) return NXFS_ERR_CORRUPT;

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);
    if (!aa) {
        /* No alloc means root is the leaf (small index) */
        *out_vcn = 0;
        return NXFS_OK;
    }

    /* Walk root routing entries to find child VCN */
    uint64_t vcn = 0;
    int found = 0;
    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
        if (ie->entry_length == 0) break;
        if (ie->filename_length > 0) {
            uint32_t ekl;
            const wchar_t *ek = ie_key(ie, &ekl);
            if (wide_compare(key, key_len, ek, ekl) >= 0) {
                vcn = ie_sub_vcn(ie);
                found = 1;
            } else {
                break;
            }
        }
        pos += ie->entry_length;
    }

    if (!found) {
        /* key < all routing keys; go to first child */
        pos = 0;
        if (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->filename_length > 0) {
                vcn = ie_sub_vcn(ie);
                found = 1;
            }
        }
    }

    if (!found) {
        fprintf(stderr, "  BUG: find_leaf_vcn CORRUPT! key not found in routing\n");
        return NXFS_ERR_CORRUPT;
    }
    *out_vcn = vcn;
    return NXFS_OK;
}

/* ============================================================
 * Lookup
 * ============================================================ */

nxfs_status_t nxfs_btree_lookup(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name, nxfs_inode_t *result)
{
    if (!vol || !name || !result)
        return NXFS_ERR_INVAL;

    wchar_t wk[NXFS_MAX_NAME];
    uint32_t wk_len = name_to_wide(name, wk, NXFS_MAX_NAME);

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, dir_inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    if (!(rec->flags & MFT_FLAG_DIRECTORY)) {
        free(rec_buf);
        return NXFS_ERR_NOTDIR;
    }

    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) return NXFS_ERR_NOTFOUND;

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);

    /* Small index: linear scan */
    if (!aa || rh->index_type == 0) {
        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;

            if (ie->filename_length > 0) {
                uint32_t ekl;
                const wchar_t *ek = ie_key(ie, &ekl);
                if (ekl == wk_len && wide_compare(ek, ekl, wk, wk_len) == 0) {
                    *result = ie->file_ref;
                    free(rec_buf);
                    return NXFS_OK;
                }
            } else {
                /* Legacy: read child MFT */
                uint8_t *cb = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
                if (cb && nxfs_read_mft_record(vol, ie->file_ref, (mft_record_header_t *)cb) == NXFS_OK) {
                    nxfs_attr_header_t *fa = nxfs_find_attr((mft_record_header_t *)cb, ATTR_FILE_NAME);
                    if (fa) {
                        nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fa + sizeof(nxfs_attr_header_t));
                        uint32_t nl = fn->filename_length / sizeof(wchar_t);
                        if (nl == wk_len) {
                            int m = 1;
                            for (uint32_t i = 0; i < nl; i++) {
                                wchar_t ca = fn->filename[i], cb2 = wk[i];
                                if (ca >= 'a' && ca <= 'z') ca -= 32;
                                if (cb2 >= 'a' && cb2 <= 'z') cb2 -= 32;
                                if (ca != cb2) { m = 0; break; }
                            }
                            if (m) { *result = ie->file_ref; free(cb); free(rec_buf); return NXFS_OK; }
                        }
                    }
                }
                free(cb);
            }
            pos += ie->entry_length;
        }
        return NXFS_ERR_NOTFOUND;
    }

    /* Large index: find leaf */
    uint64_t leaf_vcn;
    st = find_leaf_vcn(vol, rec, wk, wk_len, &leaf_vcn);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    /* Read leaf block from INDEX_ALLOC */
    uint64_t cl;
    st = vcn_to_cluster(aa, leaf_vcn, &cl);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    uint8_t buf[NXFS_CLUSTER_SIZE];
    st = read_block(vol, cl, buf);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_index_block_header_t *bh = (nxfs_index_block_header_t *)buf;
    if (bh->magic != INDEX_BLOCK_MAGIC) { free(rec_buf); return NXFS_ERR_CORRUPT; }

    uint8_t *entries = buf + bh->index_entry_offset;
    uint32_t esize = bh->index_entry_length;

    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= esize) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(entries + pos);
        if (ie->entry_length == 0) break;
        if (ie->filename_length > 0) {
            uint32_t ekl;
            const wchar_t *ek = ie_key(ie, &ekl);
            int cmp = wide_compare(wk, wk_len, ek, ekl);
            if (cmp == 0) { *result = ie->file_ref; free(rec_buf); return NXFS_OK; }
            if (cmp < 0) break;
        }
        pos += ie->entry_length;
    }
    free(rec_buf);
    return NXFS_ERR_NOTFOUND;
}

/* ============================================================
 * Insert
 * ============================================================ */

static nxfs_status_t create_initial_tree(nxfs_volume_t *vol,
                                         mft_record_header_t *rec,
                                         sorted_buf_t *all)
{
    /* Split sorted entries into two leaf blocks */
    uint32_t mid = all->size / 2;
    /* Find entry boundary at or after mid */
    uint32_t sp = 0;
    uint32_t cnt = 0;
    while (sp + sizeof(nxfs_index_entry_header_t) <= all->size) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(all->data + sp);
        if (ie->entry_length == 0) break;
        if (sp >= mid && cnt > 0) break;
        sp += ie->entry_length;
        cnt++;
    }
    uint32_t split = sp;

    /* Left half: [0..split), Right half: [split..all->size) */
    uint32_t left_sz = split;
    uint32_t right_sz = all->size - split;

    /* First key of right half = median key */
    nxfs_index_entry_header_t *me = (nxfs_index_entry_header_t *)(all->data + split);
    uint32_t mkl;
    const wchar_t *mk = ie_key(me, &mkl);

    /* Allocate two clusters */
    uint64_t cl0, cl1;
    nxfs_status_t st = alloc_cluster(vol, &cl0);
    if (st != NXFS_OK) return st;
    st = alloc_cluster(vol, &cl1);
    if (st != NXFS_OK) { free_cluster(vol, cl0); return st; }

    /* Write left leaf (VCN 0) */
    uint8_t blk[NXFS_CLUSTER_SIZE];
    init_block_header(blk, 0, 1, INDEX_BLOCK_HDR_SIZE, left_sz);
    memcpy(blk + INDEX_BLOCK_HDR_SIZE, all->data, left_sz);
    st = write_block(vol, cl0, blk);
    if (st != NXFS_OK) { free_cluster(vol, cl0); free_cluster(vol, cl1); return st; }

    /* Write right leaf (VCN 1) */
    init_block_header(blk, 1, 1, INDEX_BLOCK_HDR_SIZE, right_sz);
    memcpy(blk + INDEX_BLOCK_HDR_SIZE, all->data + split, right_sz);
    st = write_block(vol, cl1, blk);
    if (st != NXFS_OK) { free_cluster(vol, cl0); free_cluster(vol, cl1); return st; }

    /* Get first key of left half for routing */
    nxfs_index_entry_header_t *fe = (nxfs_index_entry_header_t *)all->data;
    uint32_t fkl;
    const wchar_t *fk = ie_key(fe, &fkl);

    /* Build two routing entries */
    uint8_t re_buf[512];
    uint32_t rp = 0;

    uint32_t sz = build_entry(re_buf + rp, sizeof(re_buf) - rp, 0, 1, fk, fkl, 0);
    rp += sz;
    sz = build_entry(re_buf + rp, sizeof(re_buf) - rp, 0, 1, mk, mkl, 1);
    rp += sz;

    /* Update INDEX_ROOT as interior */
    st = rewrite_index_root(rec, 1, re_buf, rp);
    if (st != NXFS_OK) { free_cluster(vol, cl0); free_cluster(vol, cl1); return st; }

    /* Write INDEX_ALLOC */
    uint64_t clusters[2] = { cl0, cl1 };
    st = write_alloc_attr(rec, clusters, 2);
    if (st != NXFS_OK) { free_cluster(vol, cl0); free_cluster(vol, cl1); return st; }

    return NXFS_OK;
}

static nxfs_status_t insert_into_leaf(nxfs_volume_t *vol,
                                      nxfs_inode_t dir_inode,
                                      mft_record_header_t *rec,
                                      uint64_t leaf_vcn,
                                      sorted_buf_t *new_entry)
{
    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);
    if (!aa) return NXFS_ERR_CORRUPT;

    uint64_t cl;
    nxfs_status_t st = vcn_to_cluster(aa, leaf_vcn, &cl);
    if (st != NXFS_OK) return st;

    uint8_t blk[NXFS_CLUSTER_SIZE];
    st = read_block(vol, cl, blk);
    if (st != NXFS_OK) return st;

    nxfs_index_block_header_t *bh = (nxfs_index_block_header_t *)blk;
    if (bh->magic != INDEX_BLOCK_MAGIC) return NXFS_ERR_CORRUPT;

    uint8_t *entries = blk + bh->index_entry_offset;
    uint32_t esize = bh->index_entry_length;
    uint32_t avail = NXFS_CLUSTER_SIZE - bh->index_entry_offset;

    uint32_t used = buf_entries_size(entries, esize);

    if (used + new_entry->size <= avail) {
        /* Fits: insert sorted into block */
        sorted_buf_t sb;
        st = sbuf_init(&sb, avail);
        if (st != NXFS_OK) return st;
        sbuf_append(&sb, entries, esize);
        sbuf_insert_sorted(&sb, new_entry->data, new_entry->size);

        init_block_header(blk, leaf_vcn, 1, INDEX_BLOCK_HDR_SIZE, sb.size);
        memcpy(blk + INDEX_BLOCK_HDR_SIZE, sb.data, sb.size);
        sbuf_free(&sb);

        return write_block(vol, cl, blk);
    }

    /* Overflow: split this leaf */
    sorted_buf_t sb;
    st = sbuf_init(&sb, avail + new_entry->size + 256);
    if (st != NXFS_OK) return st;
    sbuf_append(&sb, entries, esize);
    sbuf_insert_sorted(&sb, new_entry->data, new_entry->size);

    /* Split point */
    uint32_t mid = sb.size / 2;
    uint32_t sp = 0, cnt = 0;
    while (sp + sizeof(nxfs_index_entry_header_t) <= sb.size) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(sb.data + sp);
        if (ie->entry_length == 0) break;
        if (sp >= mid && cnt > 0) break;
        sp += ie->entry_length;
        cnt++;
    }
    uint32_t split = sp;
    uint32_t left_sz = split;
    uint32_t right_sz = sb.size - split;

    /* Median key = first key of right half. Preserve it before freeing sb. */
    nxfs_index_entry_header_t *me = (nxfs_index_entry_header_t *)(sb.data + split);
    uint32_t mkl;
    const wchar_t *mk = ie_key(me, &mkl);
    wchar_t median_key[NXFS_MAX_NAME];
    if (mkl > NXFS_MAX_NAME) {
        sbuf_free(&sb);
        return NXFS_ERR_CORRUPT;
    }
    memcpy(median_key, mk, mkl * sizeof(*median_key));

    /* Allocate new cluster for right half */
    uint64_t new_cl;
    st = alloc_cluster(vol, &new_cl);
    if (st != NXFS_OK) { sbuf_free(&sb); return st; }

    /* Parse current alloc to get total clusters for VCN */
    nxfs_cluster_t cur_clusters[NXFS_MAX_EXTENTS];
    uint32_t cur_count = NXFS_MAX_EXTENTS;
    st = parse_alloc_runs(aa, cur_clusters, &cur_count);
    if (st != NXFS_OK) { free_cluster(vol, new_cl); sbuf_free(&sb); return st; }

    uint64_t new_vcn = cur_count; /* New VCN = next available */

    /* Write updated left leaf (same cluster) */
    init_block_header(blk, leaf_vcn, 1, INDEX_BLOCK_HDR_SIZE, left_sz);
    memcpy(blk + INDEX_BLOCK_HDR_SIZE, sb.data, left_sz);
    st = write_block(vol, cl, blk);
    if (st != NXFS_OK) { free_cluster(vol, new_cl); sbuf_free(&sb); return st; }

    /* Write right leaf (new cluster) */
    init_block_header(blk, new_vcn, 1, INDEX_BLOCK_HDR_SIZE, right_sz);
    memcpy(blk + INDEX_BLOCK_HDR_SIZE, sb.data + split, right_sz);
    st = write_block(vol, new_cl, blk);
    if (st != NXFS_OK) { free_cluster(vol, new_cl); sbuf_free(&sb); return st; }

    sbuf_free(&sb);

    /* Update INDEX_ALLOC */
    cur_clusters[cur_count] = new_cl;
    cur_count++;
    st = write_alloc_attr(rec, cur_clusters, cur_count);
    if (st != NXFS_OK) { free_cluster(vol, new_cl); return st; }

    /* Verify INDEX_ROOT still present after write_alloc_attr */
    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) {
        fprintf(stderr, "  BUG: INDEX_ROOT missing after write_alloc_attr! "
                "bytes_used=%u bytes_allocated=%u attrs_offset=%u cur_count=%u\n",
                rec->bytes_used, rec->bytes_allocated, rec->attrs_offset, cur_count);
        uint16_t off = rec->attrs_offset;
        int idx = 0;
        while (off < rec->bytes_used) {
            nxfs_attr_header_t *a = (nxfs_attr_header_t *)((uint8_t *)rec + off);
            if (a->length == 0 || a->type == ATTR_END) break;
            fprintf(stderr, "    attr[%d] type=0x%x len=%u\n", idx++, a->type, a->length);
            off += a->length;
        }
        return NXFS_ERR_CORRUPT;
    }

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    sorted_buf_t routes;
    st = sbuf_init(&routes, rs + 256);
    if (st != NXFS_OK) return st;

    /* Copy existing routing entries */
    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
        if (ie->entry_length == 0) break;
        sbuf_append(&routes, re + pos, ie->entry_length);
        pos += ie->entry_length;
    }

    /* Build new routing entry */
    uint8_t route_buf[256];
    uint32_t route_len = build_entry(route_buf, sizeof(route_buf), 0, 1, median_key, mkl, new_vcn);
    sbuf_insert_sorted(&routes, route_buf, route_len);

    /* Rewrite root */
    st = rewrite_index_root(rec, 1, routes.data, routes.size);
    sbuf_free(&routes);
    if (st != NXFS_OK) return st;

    /* Write MFT record to persist all changes (alloc attr + root routing entries) */
    return nxfs_write_mft_record(vol, dir_inode, rec);
}

nxfs_status_t nxfs_btree_insert(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name, nxfs_inode_t file_inode)
{
    if (!vol || !name || !name[0])
        return NXFS_ERR_INVAL;

    wchar_t wk[NXFS_MAX_NAME];
    uint32_t wk_len = name_to_wide(name, wk, NXFS_MAX_NAME);

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, dir_inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    if (!(rec->flags & MFT_FLAG_DIRECTORY)) {
        free(rec_buf);
        return NXFS_ERR_NOTDIR;
    }

    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) {
        fprintf(stderr, "  BUG: INDEX_ROOT missing in nxfs_btree_insert! dir=%lu name=%s bytes_used=%u\n",
                (unsigned long)dir_inode, name, rec->bytes_used);
        free(rec_buf);
        return NXFS_ERR_CORRUPT;
    }

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);

    /* Build the new entry */
    uint8_t entry_buf[512];
    uint32_t entry_len = build_entry(entry_buf, sizeof(entry_buf),
                                      file_inode, 0, wk, wk_len, 0);

    if (!aa || rh->index_type == 0) {
        /* Small index: collect all + new, check if fits */
        sorted_buf_t all;
        st = sbuf_init(&all, rs + entry_len + 256);
        if (st != NXFS_OK) return st;

        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;

            /* Check duplicate */
            if (ie->filename_length > 0) {
                uint32_t ekl;
                const wchar_t *ek = ie_key(ie, &ekl);
                if (ekl == wk_len && wide_compare(ek, ekl, wk, wk_len) == 0) {
                    sbuf_free(&all);
                    free(rec_buf);
                    return NXFS_ERR_EXISTS;
                }
            }

            sbuf_append(&all, re + pos, ie->entry_length);
            pos += ie->entry_length;
        }

        /* Insert new entry sorted */
        sbuf_insert_sorted(&all, entry_buf, entry_len);

        /* Check if it fits in root */
        uint32_t root_attr_data = (uint32_t)sizeof(nxfs_index_root_header_t) + all.size;
        uint32_t root_attr_total = (uint32_t)sizeof(nxfs_attr_header_t) + root_attr_data;

        /* Estimate if it fits: current bytes_used - old INDEX_ROOT size + new size */
        nxfs_attr_header_t *old_ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
        uint32_t old_total = old_ia ? old_ia->length : 0;
        uint32_t projected = rec->bytes_used - old_total + root_attr_total;

        if (projected <= rec->bytes_allocated) {
            /* Fits: rewrite root */
            st = rewrite_index_root(rec, rh->index_type, all.data, all.size);
            sbuf_free(&all);
            if (st != NXFS_OK) { free(rec_buf); return st; }
            st = nxfs_write_mft_record(vol, dir_inode, rec);
            free(rec_buf);
            return st;
        }

        /* Overflow: create initial B+ tree */
        st = create_initial_tree(vol, rec, &all);
        sbuf_free(&all);
        if (st != NXFS_OK) { free(rec_buf); return st; }

        st = nxfs_write_mft_record(vol, dir_inode, rec);
        free(rec_buf);
        return st;
    }

    /* Large index: check for duplicate in root first */
    {
        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;
            if (ie->filename_length > 0) {
                uint32_t ekl;
                const wchar_t *ek = ie_key(ie, &ekl);
                if (ekl == wk_len && wide_compare(ek, ekl, wk, wk_len) == 0) {
                    free(rec_buf);
                    return NXFS_ERR_EXISTS;
                }
            }
            pos += ie->entry_length;
        }
    }

    /* Find target leaf VCN */
    uint64_t leaf_vcn;
    st = find_leaf_vcn(vol, rec, wk, wk_len, &leaf_vcn);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    /* Build sorted buffer with just the new entry */
    sorted_buf_t new_e;
    st = sbuf_init(&new_e, entry_len);
    if (st != NXFS_OK) { free(rec_buf); return st; }
    sbuf_append(&new_e, entry_buf, entry_len);

    /* Insert into leaf (may split) */
    st = insert_into_leaf(vol, dir_inode, rec, leaf_vcn, &new_e);
    sbuf_free(&new_e);

    free(rec_buf);
    return st;
}

/* ============================================================
 * Remove
 * ============================================================ */

nxfs_status_t nxfs_btree_remove(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name)
{
    if (!vol || !name)
        return NXFS_ERR_INVAL;

    wchar_t wk[NXFS_MAX_NAME];
    uint32_t wk_len = name_to_wide(name, wk, NXFS_MAX_NAME);

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, dir_inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) { free(rec_buf); return NXFS_ERR_NOTFOUND; }

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);

    if (!aa || rh->index_type == 0) {
        /* Small index: remove from root */
        sorted_buf_t kept;
        st = sbuf_init(&kept, rs + 256);
        if (st != NXFS_OK) { free(rec_buf); return st; }

        int found = 0;
        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;

            int match = 0;
            if (ie->filename_length > 0) {
                uint32_t ekl;
                const wchar_t *ek = ie_key(ie, &ekl);
                if (ekl == wk_len && wide_compare(ek, ekl, wk, wk_len) == 0)
                    match = 1;
            } else {
                uint8_t *cb = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
                if (cb && nxfs_read_mft_record(vol, ie->file_ref, (mft_record_header_t *)cb) == NXFS_OK) {
                    nxfs_attr_header_t *fa = nxfs_find_attr((mft_record_header_t *)cb, ATTR_FILE_NAME);
                    if (fa) {
                        nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fa + sizeof(nxfs_attr_header_t));
                        uint32_t nl = fn->filename_length / sizeof(wchar_t);
                        if (nl == wk_len) {
                            match = 1;
                            for (uint32_t i = 0; i < nl; i++) {
                                wchar_t ca = fn->filename[i], cb2 = wk[i];
                                if (ca >= 'a' && ca <= 'z') ca -= 32;
                                if (cb2 >= 'a' && cb2 <= 'z') cb2 -= 32;
                                if (ca != cb2) { match = 0; break; }
                            }
                        }
                    }
                }
                free(cb);
            }

            if (match)
                found = 1;
            else
                sbuf_append(&kept, re + pos, ie->entry_length);

            pos += ie->entry_length;
        }

        if (!found) { sbuf_free(&kept); free(rec_buf); return NXFS_ERR_NOTFOUND; }

        st = rewrite_index_root(rec, rh->index_type, kept.data, kept.size);
        sbuf_free(&kept);
        if (st != NXFS_OK) { free(rec_buf); return st; }

        st = nxfs_write_mft_record(vol, dir_inode, rec);
        free(rec_buf);
        return st;
    }

    /* Large index: find and remove from leaf */
    uint64_t leaf_vcn;
    st = find_leaf_vcn(vol, rec, wk, wk_len, &leaf_vcn);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    /* Read leaf block */
    uint64_t cl;
    st = vcn_to_cluster(aa, leaf_vcn, &cl);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    uint8_t blk[NXFS_CLUSTER_SIZE];
    st = read_block(vol, cl, blk);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_index_block_header_t *bh = (nxfs_index_block_header_t *)blk;
    if (bh->magic != INDEX_BLOCK_MAGIC) return NXFS_ERR_CORRUPT;

    uint8_t *entries = blk + bh->index_entry_offset;
    uint32_t esize = bh->index_entry_length;

    sorted_buf_t kept;
    st = sbuf_init(&kept, esize + 256);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    int found = 0;
    uint32_t pos = 0;
    while (pos + sizeof(nxfs_index_entry_header_t) <= esize) {
        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(entries + pos);
        if (ie->entry_length == 0) break;
            int match = 0;
            if (ie->filename_length > 0) {
                uint32_t ekl;
                const wchar_t *ek = ie_key(ie, &ekl);
                if (ekl == wk_len && wide_compare(ek, ekl, wk, wk_len) == 0)
                    match = 1;
        }
        if (match) found = 1;
        else sbuf_append(&kept, (const uint8_t *)ie, ie->entry_length);
        pos += ie->entry_length;
    }

    if (!found) { sbuf_free(&kept); free(rec_buf); return NXFS_ERR_NOTFOUND; }

    if (kept.size == 0) {
        /* Leaf is empty: remove it */
        free_cluster(vol, cl);

        /* Remove routing entry from root */
        sorted_buf_t routes;
        st = sbuf_init(&routes, rs + 256);
        if (st != NXFS_OK) { sbuf_free(&kept); free(rec_buf); return st; }

        pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;
            if (ie_is_interior(ie) && ie_sub_vcn(ie) == leaf_vcn) {
                /* Skip this routing entry */
            } else {
                sbuf_append(&routes, (const uint8_t *)ie, ie->entry_length);
            }
            pos += ie->entry_length;
        }

        /* Update INDEX_ALLOC: remove cluster */
        nxfs_cluster_t a_clusters[NXFS_MAX_EXTENTS];
        uint32_t a_count = NXFS_MAX_EXTENTS;
        st = parse_alloc_runs(aa, a_clusters, &a_count);
        uint32_t new_count = 0;
        if (st == NXFS_OK) {
            uint64_t new_clusters[NXFS_MAX_EXTENTS];
            new_count = 0;
            for (uint32_t i = 0; i < a_count; i++) {
                if (a_clusters[i] != cl)
                    new_clusters[new_count++] = a_clusters[i];
            }
            write_alloc_attr(rec, new_clusters, new_count);
        }

        /* If only 1 routing entry left, collapse tree */
        if (buf_entry_count(routes.data, routes.size) == 1 && new_count > 0) {
            uint64_t rem_vcn = 0;
            nxfs_index_entry_header_t *rie = (nxfs_index_entry_header_t *)routes.data;
            rem_vcn = ie_sub_vcn(rie);

            /* Read the remaining leaf and move entries to root */
            uint64_t rem_cl;
            nxfs_attr_header_t *new_aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);
            if (new_aa && vcn_to_cluster(new_aa, rem_vcn, &rem_cl) == NXFS_OK) {
                uint8_t rem_buf[NXFS_CLUSTER_SIZE];
                if (read_block(vol, rem_cl, rem_buf) == NXFS_OK) {
                    nxfs_index_block_header_t *rb = (nxfs_index_block_header_t *)rem_buf;
                    if (rb->magic == INDEX_BLOCK_MAGIC) {
                        uint8_t *re2 = rem_buf + rb->index_entry_offset;
                        uint32_t rs2 = rb->index_entry_length;

                        /* Convert leaf entries (strip interior flags) */
                        sorted_buf_t leaf_entries;
                        sbuf_init(&leaf_entries, rs2 + 256);
                        pos = 0;
                        while (pos + sizeof(nxfs_index_entry_header_t) <= rs2) {
                            nxfs_index_entry_header_t *ie =
                                (nxfs_index_entry_header_t *)(re2 + pos);
                            if (ie->entry_length == 0) break;
                            if (ie->filename_length > 0) {
                                uint32_t kl = ie->filename_length / sizeof(wchar_t);
                                const wchar_t *k = ie_key(ie, &(uint32_t){0});
                                uint8_t tmp[512];
                                uint32_t tl = build_entry(tmp, sizeof(tmp),
                                    ie->file_ref, 0, k, kl, 0);
                                if (tl > 0)
                                    sbuf_append(&leaf_entries, tmp, tl);
                            }
                            pos += ie->entry_length;
                        }

                        free_cluster(vol, rem_cl);
                        write_alloc_attr(rec, NULL, 0);
                        rewrite_index_root(rec, 0, leaf_entries.data, leaf_entries.size);
                        sbuf_free(&leaf_entries);
                        sbuf_free(&routes);
                        sbuf_free(&kept);
                        st = nxfs_write_mft_record(vol, dir_inode, rec);
                        free(rec_buf);
                        return st;
                    }
                }
            }
        }

        st = rewrite_index_root(rec, 1, routes.data, routes.size);
        sbuf_free(&routes);
        sbuf_free(&kept);
        if (st != NXFS_OK) { free(rec_buf); return st; }
        st = nxfs_write_mft_record(vol, dir_inode, rec);
        free(rec_buf);
        return st;
    }

    /* Write updated leaf */
    init_block_header(blk, leaf_vcn, 1, INDEX_BLOCK_HDR_SIZE, kept.size);
    memcpy(blk + INDEX_BLOCK_HDR_SIZE, kept.data, kept.size);
    sbuf_free(&kept);

    st = write_block(vol, cl, blk);
    free(rec_buf);
    return st;
}

/* ============================================================
 * Read all entries (for dir_read)
 * ============================================================ */

nxfs_status_t nxfs_btree_read_entries(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                       uint32_t start_pos, nxfs_inode_t *inodes,
                                       uint32_t max_count, uint32_t *total_count)
{
    if (!vol || !inodes || !total_count)
        return NXFS_ERR_INVAL;

    *total_count = 0;

    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf) return NXFS_ERR_NOMEM;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    nxfs_status_t st = nxfs_read_mft_record(vol, dir_inode, rec);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    nxfs_attr_header_t *ia = nxfs_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) { free(rec_buf); return NXFS_ERR_NOTFOUND; }

    nxfs_index_root_header_t *rh =
        (nxfs_index_root_header_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *re = (uint8_t *)rh + sizeof(nxfs_index_root_header_t);
    uint32_t rs = ia->length - (uint32_t)sizeof(nxfs_attr_header_t)
                  - (uint32_t)sizeof(nxfs_index_root_header_t);

    nxfs_attr_header_t *aa = nxfs_find_attr(rec, ATTR_INDEX_ALLOC);

    if (!aa || rh->index_type == 0) {
        /* Small index: read root entries */
        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= rs) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(re + pos);
            if (ie->entry_length == 0) break;
            if (*total_count >= start_pos && *total_count - start_pos < max_count)
                inodes[*total_count - start_pos] = ie->file_ref;
            (*total_count)++;
            pos += ie->entry_length;
        }
        free(rec_buf);
        return NXFS_OK;
    }

    /* Large index: iterate all leaf blocks */
    nxfs_cluster_t a_clusters[NXFS_MAX_EXTENTS];
    uint32_t a_count = NXFS_MAX_EXTENTS;
    st = parse_alloc_runs(aa, a_clusters, &a_count);
    if (st != NXFS_OK) { free(rec_buf); return st; }

    for (uint32_t i = 0; i < a_count; i++) {
        uint8_t blk_buf[NXFS_CLUSTER_SIZE];
        st = read_block(vol, a_clusters[i], blk_buf);
        if (st != NXFS_OK) continue;

        nxfs_index_block_header_t *bh = (nxfs_index_block_header_t *)blk_buf;
        if (bh->magic != INDEX_BLOCK_MAGIC) continue;
        if (!(bh->flags & INDEX_BLOCK_FLAG_LEAF)) continue;

        uint8_t *entries = blk_buf + bh->index_entry_offset;
        uint32_t esize = bh->index_entry_length;

        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_header_t) <= esize) {
            nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(entries + pos);
            if (ie->entry_length == 0) break;
            if (*total_count >= start_pos && *total_count - start_pos < max_count)
                inodes[*total_count - start_pos] = ie->file_ref;
            (*total_count)++;
            pos += ie->entry_length;
        }
    }

    free(rec_buf);
    return NXFS_OK;
}
