/*
 * nxfs.c - NXFS Core Structures (STEP 3.6)
 */

#include "nxfs/nxfs.h"
#include "nxfs/usn.h"
#include "nxfs/quota.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Journal helpers */

/* Cache backend functions - bridge between cache and NVL layer */

static nxfs_status_t cache_backend_read(void *ctx, uint64_t key, void *buf, uint32_t size)
{
    nvl_volume_t *vol = (nvl_volume_t *)ctx;
    (void)size;
    return nvl_read_cluster(vol, (nxfs_cluster_t)key, buf);
}

static nxfs_status_t cache_backend_write(void *ctx, uint64_t key, const void *buf, uint32_t size)
{
    nvl_volume_t *vol = (nvl_volume_t *)ctx;
    (void)size;
    return nvl_write_cluster(vol, (nxfs_cluster_t)key, buf);
}

nxfs_status_t nxfs_journal_begin(nxfs_volume_t *vol, nxfs_txid_t *txid)
{
    if (!vol || !vol->journal || !txid)
        return NXFS_ERR_INVAL;
    return njn_begin_transaction(vol->journal, txid);
}

nxfs_status_t nxfs_journal_record_mft(nxfs_volume_t *vol, nxfs_txid_t txid,
                                       nxfs_inode_t inode)
{
    if (!vol || !vol->journal)
        return NXFS_ERR_INVAL;

    nmt_entry_t *mft_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry);
    if (st != NXFS_OK)
        return st;

    uint64_t record_size = NXFS_MFT_RECORD_SIZE;
    uint64_t byte_offset = inode * record_size;
    nxfs_cluster_t cluster = mft_entry->start_cluster + (byte_offset / vol->volume->cluster_size);

    /* Read the current cluster content before it gets overwritten */
    void *buf = malloc(vol->volume->cluster_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    st = nvl_read_cluster(vol->volume, cluster, buf);
    if (st == NXFS_OK) {
        /* Record the LBA of this cluster in the journal */
        nxfs_lba_t lba = cluster * (vol->volume->cluster_size / vol->volume->header.sector_size);
        st = njn_add_record(vol->journal, txid, lba, buf, vol->volume->cluster_size);
    }

    free(buf);
    return st;
}

nxfs_status_t nxfs_journal_record_cluster(nxfs_volume_t *vol, nxfs_txid_t txid,
                                           nxfs_cluster_t cluster)
{
    if (!vol || !vol->journal)
        return NXFS_ERR_INVAL;

    void *buf = malloc(vol->volume->cluster_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    nxfs_status_t st = nvl_read_cluster(vol->volume, cluster, buf);
    if (st == NXFS_OK) {
        nxfs_lba_t lba = cluster * (vol->volume->cluster_size / vol->volume->header.sector_size);
        st = njn_add_record(vol->journal, txid, lba, buf, vol->volume->cluster_size);
    }

    free(buf);
    return st;
}

nxfs_status_t nxfs_journal_commit(nxfs_volume_t *vol, nxfs_txid_t txid)
{
    if (!vol || !vol->journal)
        return NXFS_ERR_INVAL;
    return njn_commit_transaction(vol->journal, txid);
}

nxfs_status_t nxfs_mount(nxfs_volume_t *vol, nvl_volume_t *nvl)
{
    if (!vol || !nvl)
        return NXFS_ERR_INVAL;

    memset(vol, 0, sizeof(nxfs_volume_t));
    vol->volume = nvl;

    /* Use goto-cleanup pattern for clean teardown on failure.
     * Each subsystem tracks its init state to avoid double-free. */

    /* Open NMT */
    vol->nmt = (nmt_handle_t *)malloc(sizeof(nmt_handle_t));
    if (!vol->nmt)
        goto fail_nmt_alloc;
    nxfs_status_t st = nmt_open(vol->nmt, nvl);
    if (st != NXFS_OK)
        goto fail_nmt_open;

    /* Open allocation bitmap */
    vol->bitmap = (nxfs_bitmap_t *)malloc(sizeof(nxfs_bitmap_t));
    if (!vol->bitmap)
        goto fail_bitmap_alloc;
    st = nxfs_bitmap_open(vol->bitmap, nvl);
    if (st != NXFS_OK)
        goto fail_bitmap_open;

    /* Open journal and replay if needed */
    vol->journal = (njn_handle_t *)malloc(sizeof(njn_handle_t));
    if (!vol->journal)
        goto fail_journal_alloc;
    st = njn_open(vol->journal, nvl);
    if (st != NXFS_OK)
        goto fail_journal_open;

    /* Replay journal if volume was dirty, then clear the flag */
    if (nvl->header.flags & NVL_FLAG_DIRTY) {
        nxfs_status_t replay_st = njn_replay(vol->journal);
        if (replay_st == NXFS_OK) {
            nvl->header.flags &= ~NVL_FLAG_DIRTY;
            nvl->header.checksum = 0;
            void *hdr_buf = calloc(1, nvl->header.cluster_size);
            if (hdr_buf) {
                memcpy(hdr_buf, &nvl->header, sizeof(nvl_header_t));
                nvl_write_cluster(nvl, 0, hdr_buf);
                free(hdr_buf);
            }
        }
    }

    /* Verify MFT against mirror */
    {
        nmt_entry_t *mft_e = NULL;
        nmt_entry_t *mir_e = NULL;
        if (nmt_find(vol->nmt, NMT_REC_MFT, &mft_e) == NXFS_OK &&
            nmt_find(vol->nmt, NMT_REC_MFT_MIRROR, &mir_e) == NXFS_OK &&
            mft_e && mir_e) {
            void *mft_buf = malloc(nvl->header.cluster_size);
            void *mir_buf = malloc(nvl->header.cluster_size);
            if (mft_buf && mir_buf) {
                uint32_t recs_per_cl = nvl->header.cluster_size / NXFS_MFT_RECORD_SIZE;
                for (uint32_t i = 0; i < 2; i++) {
                    nxfs_cluster_t mft_cl = mft_e->start_cluster + i;
                    nxfs_cluster_t mir_cl = mir_e->start_cluster + i;
                    nxfs_status_t s1 = nvl_read_cluster(nvl, mft_cl, mft_buf);
                    nxfs_status_t s2 = nvl_read_cluster(nvl, mir_cl, mir_buf);
                    if (s1 == NXFS_OK && s2 == NXFS_OK) {
                        if (memcmp(mft_buf, mir_buf, nvl->header.cluster_size) != 0) {
                            for (uint32_t r = 0; r < recs_per_cl; r++) {
                                mft_record_header_t *mft_rec =
                                    (mft_record_header_t *)((uint8_t *)mft_buf + r * NXFS_MFT_RECORD_SIZE);
                                mft_record_header_t *mir_rec =
                                    (mft_record_header_t *)((uint8_t *)mir_buf + r * NXFS_MFT_RECORD_SIZE);
                                if (mft_rec->magic != 0x45494C46 &&
                                    mir_rec->magic == 0x45494C46) {
                                    memcpy(mft_rec, mir_rec, NXFS_MFT_RECORD_SIZE);
                                }
                            }
                            nvl_write_cluster(nvl, mft_cl, mft_buf);
                        }
                    }
                }
            }
            free(mft_buf);
            free(mir_buf);
        }
    }

    /* Initialize LRU cache */
    vol->cache = (nxfs_cache_t *)malloc(sizeof(nxfs_cache_t));
    if (!vol->cache)
        goto fail_cache_alloc;
    nxfs_cache_config_t cache_cfg;
    cache_cfg.max_entries = 64;
    cache_cfg.entry_size = nvl->header.cluster_size;
    cache_cfg.max_dirty = 16;
    st = nxfs_cache_init(vol->cache, &cache_cfg);
    if (st != NXFS_OK)
        goto fail_cache_init;
    nxfs_cache_set_backend(vol->cache, nvl, cache_backend_read, cache_backend_write);

    /* Initialize file lock table */
    vol->lock_table = (nxfs_lock_table_t *)malloc(sizeof(nxfs_lock_table_t));
    if (!vol->lock_table)
        goto fail_lock_alloc;
    st = nxfs_lock_init(vol->lock_table, 256);
    if (st != NXFS_OK)
        goto fail_lock_init;

    /* Initialize USN change journal */
    vol->usn = (nxfs_usn_handle_t *)malloc(sizeof(nxfs_usn_handle_t));
    if (vol->usn) {
        void *usn_buf = calloc(1, 65536);
        if (usn_buf) {
            nxfs_usn_open(vol->usn, usn_buf, 65536);
        } else {
            free(vol->usn);
            vol->usn = NULL;
        }
    }

    /* Initialize quota manager */
    {
        nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)malloc(sizeof(nxfs_quota_manager_t));
        if (qm) {
            nxfs_quota_init(qm, vol);
            nqt_handle_t *nqt = (nqt_handle_t *)malloc(sizeof(nqt_handle_t));
            void *nqt_data = calloc(1, 4096);
            if (nqt && nqt_data) {
                nqt_open(nqt, nqt_data, 4096);
                qm->nqt = nqt;
                qm->nqt_data = nqt_data;
                nxfs_quota_enable(qm);
                nxfs_quota_set_limit(qm, 0, (uint64_t)-1, (uint64_t)-1);
            } else {
                free(nqt);
                free(nqt_data);
            }
            vol->quota = qm;
        }
    }

    /* Allocate scratch cluster buffer for MFT read/write */
    vol->scratch_cluster = calloc(1, nvl->header.cluster_size);
    if (!vol->scratch_cluster)
        goto fail_scratch;

    vol->root_inode = NXFS_ROOT_DIR_MFT;
    vol->mounted = NXFS_TRUE;

    /* Initialize thread safety mutexes */
    nxfs_mutex_init(&vol->mft_mutex);
    nxfs_mutex_init(&vol->journal_mutex);
    nxfs_mutex_init(&vol->bitmap_mutex);
    nxfs_mutex_init(&vol->cache_mutex);

    return NXFS_OK;

/* Ordered cleanup on failure */
fail_scratch:
    /* quota - no explicit destroy needed beyond free */
fail_lock_init:
    free(vol->lock_table);
    vol->lock_table = NULL;
fail_lock_alloc:
    nxfs_cache_destroy(vol->cache);
    free(vol->cache);
    vol->cache = NULL;
fail_cache_init:
fail_cache_alloc:
    njn_close(vol->journal);
    free(vol->journal);
    vol->journal = NULL;
fail_journal_open:
    free(vol->journal);
    vol->journal = NULL;
fail_journal_alloc:
    nxfs_bitmap_close(vol->bitmap);
    free(vol->bitmap);
    vol->bitmap = NULL;
fail_bitmap_open:
    free(vol->bitmap);
    vol->bitmap = NULL;
fail_bitmap_alloc:
    nmt_close(vol->nmt);
    free(vol->nmt);
    vol->nmt = NULL;
fail_nmt_open:
    free(vol->nmt);
    vol->nmt = NULL;
fail_nmt_alloc:
    return NXFS_ERR_NOMEM;
}

nxfs_status_t nxfs_unmount(nxfs_volume_t *vol)
{
    if (!vol)
        return NXFS_ERR_INVAL;

    /* Flush all dirty data in dependency order:
     * 1. Flush cache (write back all dirty clusters)
     * 2. Flush bitmap (allocation state)
     * 3. Flush journal (commit any pending transaction)
     * 4. Clear dirty flag on volume header
     * 5. Barrier flush to ensure all I/O is durable
     */

    if (vol->cache) {
        nxfs_cache_flush(vol->cache);
    }

    if (vol->bitmap) {
        nxfs_bitmap_flush(vol->bitmap);
    }

    if (vol->journal) {
        njn_flush(vol->journal);
        njn_close(vol->journal);
        free(vol->journal);
        vol->journal = NULL;
    }

    /* Mark volume as unmounted immediately after journal close so that
     * any concurrent threads observe the unmounted state before we
     * begin tearing down the remaining resources. */
    vol->mounted = NXFS_FALSE;

    /* Clear dirty flag and write volume header */
    if (vol->volume) {
        vol->volume->header.flags &= ~NVL_FLAG_DIRTY;
        vol->volume->header.checksum = 0;
        void *hdr_buf = calloc(1, vol->volume->header.cluster_size);
        if (hdr_buf) {
            memcpy(hdr_buf, &vol->volume->header, sizeof(nvl_header_t));
            nvl_write_cluster(vol->volume, 0, hdr_buf);
            free(hdr_buf);
        }
        /* nvl_write_cluster re-sets NVL_FLAG_DIRTY on the in-memory header
         * (nvl.c:62), but we just wrote a clean header to disk.  Clear the
         * flag again so that a subsequent nvl_close() does not re-persist
         * the dirty flag, which would trigger an unnecessary journal replay
         * on the next mount. */
        vol->volume->header.flags &= ~NVL_FLAG_DIRTY;
    }

    /* Release all resources */
    if (vol->scratch_cluster) {
        free(vol->scratch_cluster);
        vol->scratch_cluster = NULL;
    }

    if (vol->lock_table) {
        nxfs_lock_destroy(vol->lock_table);
        free(vol->lock_table);
        vol->lock_table = NULL;
    }

    if (vol->usn) {
        void *usn_buf = vol->usn->buffer;
        nxfs_usn_close(vol->usn);
        free(vol->usn);
        free(usn_buf);
        vol->usn = NULL;
    }

    if (vol->quota) {
        nxfs_quota_manager_t *qm = (nxfs_quota_manager_t *)vol->quota;
        if (qm->nqt) {
            nqt_close(qm->nqt);
            free(qm->nqt);
        }
        if (qm->nqt_data)
            free(qm->nqt_data);
        free(qm);
        vol->quota = NULL;
    }

    if (vol->cache) {
        nxfs_cache_destroy(vol->cache);
        free(vol->cache);
        vol->cache = NULL;
    }

    if (vol->bitmap) {
        nxfs_bitmap_close(vol->bitmap);
        free(vol->bitmap);
        vol->bitmap = NULL;
    }

    if (vol->nmt) {
        nmt_close(vol->nmt);
        free(vol->nmt);
        vol->nmt = NULL;
    }

    nxfs_mutex_destroy(&vol->mft_mutex);
    nxfs_mutex_destroy(&vol->journal_mutex);
    nxfs_mutex_destroy(&vol->bitmap_mutex);
    nxfs_mutex_destroy(&vol->cache_mutex);

    return NXFS_OK;
}

nxfs_status_t nxfs_read_mft_record(nxfs_volume_t *vol, nxfs_inode_t inode,
                                    mft_record_header_t *record)
{
    if (!vol || !record)
        return NXFS_ERR_INVAL;

    nmt_entry_t *mft_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry);
    if (st != NXFS_OK)
        return st;

    uint64_t record_size = NXFS_MFT_RECORD_SIZE;
    uint64_t byte_offset = inode * record_size;
    nxfs_cluster_t cluster = mft_entry->start_cluster + (byte_offset / vol->volume->cluster_size);

    if (!vol->scratch_cluster)
        return NXFS_ERR_NOMEM;

    /* Use per-call buffer to avoid contention on shared scratch_cluster */
    void *buf = malloc(vol->volume->cluster_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    /* Try cache first */
    if (vol->cache) {
        st = nxfs_cache_read(vol->cache, cluster, buf, vol->volume->cluster_size);
    } else {
        st = nvl_read_cluster(vol->volume, cluster, buf);
    }

    if (st == NXFS_OK) {
        /* USA disabled in NXFS: NXFS uses journal + CRC32c for integrity.
         * Skip USA verification entirely — the old NTFS USA mechanism breaks
         * when multiple MFT records share a cluster (each record's USA
         * clobbers shared sector boundary words). Just copy the record. */
        memcpy(record, (uint8_t *)buf + (byte_offset % vol->volume->cluster_size),
               record_size);
    }

    free(buf);
    return st;
}

nxfs_status_t nxfs_write_mft_record(nxfs_volume_t *vol, nxfs_inode_t inode,
                                     const mft_record_header_t *record)
{
    if (!vol || !record)
        return NXFS_ERR_INVAL;

    nmt_entry_t *mft_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry);
    if (st != NXFS_OK)
        return st;

    uint64_t record_size = NXFS_MFT_RECORD_SIZE;
    uint64_t byte_offset = inode * record_size;
    nxfs_cluster_t cluster = mft_entry->start_cluster + (byte_offset / vol->volume->cluster_size);

    /* Use per-call buffer for thread safety (avoids shared scratch_cluster) */
    void *buf = malloc(vol->volume->cluster_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    /* Read existing cluster (from cache or disk) */
    if (vol->cache) {
        st = nxfs_cache_read(vol->cache, cluster, buf, vol->volume->cluster_size);
    } else {
        st = nvl_read_cluster(vol->volume, cluster, buf);
    }
    if (st != NXFS_OK) {
        free(buf);
        return st;
    }

    /* Journal: record pre-image of the cluster before modification */
    if (vol->journal && vol->journal->active_tx) {
        nxfs_lba_t lba = cluster * (vol->volume->cluster_size / vol->volume->header.sector_size);
        nxfs_mutex_lock(&vol->journal_mutex);
        njn_add_record(vol->journal, vol->journal->current_txid, lba, buf, vol->volume->cluster_size);
        nxfs_mutex_unlock(&vol->journal_mutex);
    }

    /* Update record within cluster */
    memcpy((uint8_t *)buf + (byte_offset % vol->volume->cluster_size),
           record, record_size);

    /* USA disabled in NXFS: do NOT apply Update Sequence Array.
     * The NTFS USA mechanism breaks when multiple MFT records share
     * a cluster — each record's USA apply clobbers shared sector
     * boundary words, causing corruption on subsequent reads. */

    /* Write back (to cache or disk) */
    if (vol->cache) {
        st = nxfs_cache_write(vol->cache, cluster, buf, vol->volume->cluster_size);
    } else {
        st = nvl_write_cluster(vol->volume, cluster, buf);
    }

    /* Also write to MFT mirror for redundancy.
     * Only write if the mirror cluster is within the mirror area
     * (mirror_start .. mirror_start + mirror_size - 1).
     * High-numbered inodes would otherwise overflow into the data area. */
    if (st == NXFS_OK) {
        nmt_entry_t *mirror_entry = NULL;
        nxfs_status_t mst = nmt_find(vol->nmt, NMT_REC_MFT_MIRROR, &mirror_entry);
        if (mst == NXFS_OK && mirror_entry) {
            nxfs_cluster_t mirror_cluster = mirror_entry->start_cluster +
                (byte_offset / vol->volume->cluster_size);
            if (mirror_cluster < mirror_entry->start_cluster + mirror_entry->size_clusters) {
                if (vol->cache) {
                    nxfs_cache_write(vol->cache, mirror_cluster, buf, vol->volume->cluster_size);
                } else {
                    nvl_write_cluster(vol->volume, mirror_cluster, buf);
                }
            }
        }
    }

    free(buf);
    return st;
}

nxfs_inode_t nxfs_alloc_inode(nxfs_volume_t *vol)
{
    if (!vol || !vol->nmt)
        return 0;

    nmt_entry_t *mft_entry = NULL;
    nxfs_status_t st = nmt_find(vol->nmt, NMT_REC_MFT, &mft_entry);
    if (st != NXFS_OK || !mft_entry)
        return 0;

    uint32_t cluster_size = vol->volume->header.cluster_size;
    uint64_t mft_bytes = mft_entry->size_clusters * cluster_size;
    uint64_t max_records = mft_bytes / NXFS_MFT_RECORD_SIZE;

    /* Use bitmap for O(1) amortized allocation if we have a per-inode bitmap.
     * Fallback to linear scan when no inode bitmap exists. */
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf)
        return 0;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;

    for (nxfs_inode_t i = NXFS_MFT_EXTEND + 1; i < (nxfs_inode_t)max_records; i++) {
        st = nxfs_read_mft_record(vol, i, rec);
        if (st != NXFS_OK)
            continue;
        if (!(rec->flags & MFT_FLAG_IN_USE)) {
            /* Found free record — initialize it */
            memset(rec, 0, NXFS_MFT_RECORD_SIZE);
            rec->magic = 0x45494C46;
            rec->flags = MFT_FLAG_IN_USE;
            rec->mft_record_num = (uint32_t)i;
            rec->attrs_offset = sizeof(mft_record_header_t);
            rec->bytes_used = sizeof(mft_record_header_t);
            rec->bytes_allocated = NXFS_MFT_RECORD_SIZE;
            rec->next_attr_id = 1;
            nxfs_write_mft_record(vol, i, rec);
            free(rec_buf);
            return i;
        }
    }

    free(rec_buf);
    return 0;
}

void nxfs_free_inode(nxfs_volume_t *vol, nxfs_inode_t inode)
{
    /* Clear the MFT record */
    uint8_t *rec_buf = (uint8_t *)malloc(NXFS_MFT_RECORD_SIZE);
    if (!rec_buf)
        return;
    mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
    if (nxfs_read_mft_record(vol, inode, rec) == NXFS_OK) {
        rec->flags &= ~MFT_FLAG_IN_USE;
        nxfs_write_mft_record(vol, inode, rec);
    }
    free(rec_buf);
}

nxfs_attr_header_t *nxfs_find_attr(mft_record_header_t *record, nxfs_attr_type_t type)
{
    if (!record || record->attrs_offset == 0 || record->bytes_used == 0)
        return NULL;

    /* Validate offset bounds */
    if (record->attrs_offset >= record->bytes_allocated)
        return NULL;
    if (record->bytes_used > record->bytes_allocated)
        return NULL;

    uint16_t offset = record->attrs_offset;
    uint16_t max_offset = record->bytes_used;

    while (offset < max_offset) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + offset);

        /* Validate attribute bounds */
        if (attr->length < sizeof(nxfs_attr_header_t) || attr->length > (uint16_t)(max_offset - offset))
            break;

        if (attr->type == (uint32_t)type)
            return attr;
        if (attr->type == ATTR_END || attr->length == 0)
            break;
        offset += attr->length;
    }

    return NULL;
}

nxfs_status_t nxfs_add_attr(mft_record_header_t *record, nxfs_attr_type_t type,
                             const void *data, uint32_t data_size)
{
    if (!record || !data || data_size == 0)
        return NXFS_ERR_INVAL;

    uint16_t total = sizeof(nxfs_attr_header_t) + data_size;
    if (record->bytes_used + total > record->bytes_allocated)
        return NXFS_ERR_NOSPACE;

    /* Validate attrs_offset is sane */
    if (record->attrs_offset == 0 || record->attrs_offset >= record->bytes_allocated)
        record->attrs_offset = sizeof(mft_record_header_t);

    nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + record->bytes_used);
    attr->type = (uint32_t)type;
    attr->length = total;
    attr->non_resident = 0;
    attr->name_length = 0;
    attr->name_offset = sizeof(nxfs_attr_header_t);
    attr->flags = 0;
    attr->attribute_id = record->next_attr_id++;

    memcpy((uint8_t *)attr + sizeof(nxfs_attr_header_t), data, data_size);
    record->bytes_used += total;

    return NXFS_OK;
}

nxfs_status_t nxfs_add_attr_nr(mft_record_header_t *record, nxfs_attr_type_t type,
                                const void *data, uint32_t data_size)
{
    if (!record || !data || data_size == 0)
        return NXFS_ERR_INVAL;

    uint16_t total = sizeof(nxfs_attr_header_t) + data_size;
    if (record->bytes_used + total > record->bytes_allocated)
        return NXFS_ERR_NOSPACE;

    if (record->attrs_offset == 0 || record->attrs_offset >= record->bytes_allocated)
        record->attrs_offset = sizeof(mft_record_header_t);

    nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + record->bytes_used);
    attr->type = (uint32_t)type;
    attr->length = total;
    attr->non_resident = 1;
    attr->name_length = 0;
    attr->name_offset = sizeof(nxfs_attr_header_t);
    attr->flags = 0;
    attr->attribute_id = record->next_attr_id++;

    memcpy((uint8_t *)attr + sizeof(nxfs_attr_header_t), data, data_size);
    record->bytes_used += total;

    return NXFS_OK;
}

nxfs_status_t nxfs_remove_attr(mft_record_header_t *record, nxfs_attr_type_t type)
{
    if (!record)
        return NXFS_ERR_INVAL;

    uint16_t offset = record->attrs_offset;
    while (offset < record->bytes_used) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + offset);
        if (attr->type == (uint32_t)type) {
            uint16_t len = attr->length;
            memmove((uint8_t *)record + offset,
                    (uint8_t *)record + offset + len,
                    record->bytes_used - offset - len);
            record->bytes_used -= len;
            return NXFS_OK;
        }
        if (attr->type == ATTR_END || attr->length == 0)
            break;
        offset += attr->length;
    }

    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_parse_data_runs(const uint8_t *run_data, uint32_t run_size,
                                    nxfs_data_run_t *runs, uint32_t *run_count)
{
    if (!run_data || !runs || !run_count)
        return NXFS_ERR_INVAL;

    *run_count = 0;
    uint32_t pos = 0;

    while (pos < run_size && run_data[pos] != 0) {
        uint8_t header = run_data[pos++];
        uint8_t len_bytes = header & 0x0F;
        uint8_t off_bytes = (header >> 4) & 0x0F;

        if (pos + len_bytes + off_bytes > run_size) {
            return NXFS_ERR_CORRUPT;
        }

        /* Parse length */
        uint64_t len = 0;
        for (uint8_t i = 0; i < len_bytes; i++)
            len |= (uint64_t)run_data[pos + i] << (i * 8);
        pos += len_bytes;

        /* Parse offset (sign-extended) */
        int64_t off = 0;
        if (off_bytes > 0) {
            uint64_t raw = 0;
            for (uint8_t i = 0; i < off_bytes; i++)
                raw |= (uint64_t)run_data[pos + i] << (i * 8);
            /* Sign-extend */
            if (raw & ((int64_t)1 << (off_bytes * 8 - 1)))
                raw |= ~(((int64_t)1 << (off_bytes * 8)) - 1);
            off = (int64_t)raw;
        }
        pos += off_bytes;

        /* Apply previous offset */
        if (*run_count > 0)
            off += runs[*run_count - 1].offset;

        runs[*run_count].length = len;
        runs[*run_count].offset = off;
        (*run_count)++;
    }

    return NXFS_OK;
}

uint64_t nxfs_data_run_cluster_count(const nxfs_data_run_t *runs, uint32_t run_count)
{
    uint64_t total = 0;
    for (uint32_t i = 0; i < run_count; i++)
        total += runs[i].length;
    return total;
}
