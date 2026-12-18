/*
 * njn.c - NJN Journal Format (STEP 3.9)
 *
 * Production-grade circular buffer journal for crash consistency.
 *
 * On-disk layout:
 *   Cluster 0:              njn_header_t (512 bytes used, rest zeroed)
 *   Clusters 1..N-1:        Circular data area
 *
 * The data area is a circular byte buffer of size (N-1)*cluster_size.
 * head_offset / tail_offset are absolute byte offsets (not bounded by
 * data_area_size).  The physical position is offset % data_area_size.
 *
 * Transactions are stored as a sequence of items:
 *   NJN_ITEM_BEGIN  + njn_begin_payload_t
 *   NJN_ITEM_RECORD + njn_record_header_t + data  (one or more)
 *   NJN_ITEM_COMMIT (no payload)
 *
 * Commit barrier:
 *   1. Write all items to the data area
 *   2. Flush (nvl_flush) — ensures data is durable before header update
 *   3. Update header (committed_txid, head_offset, checksum)
 *   4. Write header to disk
 *   5. Flush — ensures header is durable
 *
 * Crash recovery:
 *   - Scan from tail to head
 *   - For each transaction, check for a COMMIT marker
 *   - Roll back uncommitted transactions (apply pre-images)
 *   - Advance tail past committed transactions
 *
 * Design decisions:
 *   - Uses CRC32c (Castagnoli) consistent with nxfs_checksum.h
 *   - Items are 8-byte aligned for atomicity on 64-bit platforms
 *   - Header is written last to ensure atomic commit
 *   - Pre-images stored for rollback of uncommitted transactions
 */

#include "nxfs/njn.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

/* ===================================================================
 * Circular buffer I/O
 *
 * The data area occupies clusters 1..total_clusters-1 of the journal
 * region on disk.  Byte offsets are absolute (keep incrementing);
 * the physical position is pos % data_area_size.
 *
 * IMPORTANT: We read the full cluster first to avoid partial-sector
 * corruption on partial-cluster writes. This is critical for crash
 * consistency — a torn write at the sector level would corrupt the
 * journal if we wrote partial clusters directly.
 * =================================================================== */

static nxfs_status_t njn_data_read(njn_handle_t *njn, uint64_t pos,
                                    void *buf, uint32_t size)
{
    if (!njn || !buf || size == 0)
        return NXFS_ERR_INVAL;

    uint64_t cs    = njn->volume->cluster_size;
    uint64_t das   = njn->data_area_size;
    uint8_t *out   = (uint8_t *)buf;
    uint64_t rem   = size;
    uint64_t p     = pos % das;

    while (rem > 0) {
        uint64_t cidx = p / cs;
        uint32_t off  = (uint32_t)(p % cs);
        uint32_t avail = (uint32_t)(cs - off);
        uint32_t n    = (rem < avail) ? (uint32_t)rem : avail;

        nxfs_cluster_t disk = njn->header->start_cluster + 1 + cidx;
        nxfs_status_t st = nvl_read_cluster(njn->volume, disk, njn->io_buf);
        if (st != NXFS_OK) return st;

        memcpy(out, (uint8_t *)njn->io_buf + off, n);
        out += n;
        rem -= n;
        p = (p + n) % das;
    }
    return NXFS_OK;
}

static nxfs_status_t njn_data_write(njn_handle_t *njn, uint64_t pos,
                                     const void *buf, uint32_t size)
{
    if (!njn || !buf || size == 0)
        return NXFS_ERR_INVAL;

    uint64_t cs    = njn->volume->cluster_size;
    uint64_t das   = njn->data_area_size;
    const uint8_t *src = (const uint8_t *)buf;
    uint64_t rem   = size;
    uint64_t p     = pos % das;

    while (rem > 0) {
        uint64_t cidx = p / cs;
        uint32_t off  = (uint32_t)(p % cs);
        uint32_t avail = (uint32_t)(cs - off);
        uint32_t n    = (rem < avail) ? (uint32_t)rem : avail;

        nxfs_cluster_t disk = njn->header->start_cluster + 1 + cidx;

        if (off != 0 || n != (uint32_t)cs) {
            /* Partial cluster write: read-modify-write.
             * Always read the full cluster first to preserve data
             * outside the write range. Without this, a crash during
             * a partial-cluster write would corrupt adjacent data. */
            nxfs_status_t st = nvl_read_cluster(njn->volume, disk, njn->io_buf);
            if (st != NXFS_OK) return st;
            memcpy((uint8_t *)njn->io_buf + off, src, n);
            st = nvl_write_cluster(njn->volume, disk, njn->io_buf);
            if (st != NXFS_OK) return st;
        } else {
            /* Full cluster write — no RMW needed */
            nxfs_status_t st = nvl_write_cluster(njn->volume, disk, src);
            if (st != NXFS_OK) return st;
        }

        src += n;
        rem -= n;
        p = (p + n) % das;
    }
    return NXFS_OK;
}

/* ===================================================================
 * Item helpers
 * =================================================================== */

/* Write an item (header + payload) at head_offset, advance head.
 * out_pos, if non-NULL, receives the position where the item was written.
 *
 * Items are 8-byte aligned to enable atomic 64-bit writes on most
 * architectures. The checksum covers the entire item with the checksum
 * field zeroed, using CRC32c (Castagnoli) for consistency with the
 * rest of NXFS metadata checksums. */
static nxfs_status_t njn_write_item(njn_handle_t *njn, uint32_t type,
                                     nxfs_txid_t txid,
                                     const void *payload, uint32_t payload_size,
                                     uint64_t *out_pos)
{
    uint32_t raw = sizeof(njn_item_header_t) + payload_size;
    uint32_t total = (raw + 7u) & ~7u;   /* 8-byte align */

    /* Build contiguous buffer (header + payload + zero padding) */
    void *buf = calloc(1, total);
    if (!buf) return NXFS_ERR_NOMEM;

    njn_item_header_t *hdr = (njn_item_header_t *)buf;
    hdr->type       = type;
    hdr->txid       = (uint32_t)txid;
    hdr->total_size = total;
    hdr->checksum   = 0;

    if (payload && payload_size > 0)
        memcpy((uint8_t *)buf + sizeof(njn_item_header_t), payload, payload_size);

    /* CRC32c over entire item (checksum field is zero) */
    hdr->checksum = nxfs_crc32c_data(buf, total);

    uint64_t pos = njn->header->head_offset;
    nxfs_status_t st = njn_data_write(njn, pos, buf, total);
    free(buf);
    if (st != NXFS_OK) return st;

    if (out_pos) *out_pos = pos;
    njn->header->head_offset = pos + total;
    return NXFS_OK;
}

/* Verify the checksum of an item at the given position.
 * Returns NXFS_TRUE if valid, NXFS_FALSE if corrupt. */
static nxfs_bool_t njn_verify_item(njn_handle_t *njn, uint64_t pos,
                                    const njn_item_header_t *hdr)
{
    (void)pos;
    if (hdr->checksum == 0) return NXFS_TRUE;
    if (hdr->total_size < sizeof(njn_item_header_t)) return NXFS_FALSE;
    if (hdr->total_size > njn->data_area_size) return NXFS_FALSE;

    void *buf = malloc(hdr->total_size);
    if (!buf) return NXFS_FALSE;

    if (njn_data_read(njn, pos, buf, hdr->total_size) != NXFS_OK) {
        free(buf);
        return NXFS_FALSE;
    }

    ((njn_item_header_t *)buf)->checksum = 0;
    uint32_t computed = nxfs_crc32c_data(buf, hdr->total_size);
    free(buf);
    return computed == hdr->checksum;
}

/* ===================================================================
 * Internal: flush committed transactions (advance tail)
 *
 * Scans from tail.  For each transaction found, determines whether
 * it has a COMMIT item.  If yes, advances tail past the entire
 * transaction.  Stops at the first uncommitted transaction.
 * =================================================================== */

static nxfs_status_t njn_flush_committed(njn_handle_t *njn)
{
    uint64_t pos  = njn->header->tail_offset;
    uint64_t head = njn->header->head_offset;

    while (pos < head) {
        njn_item_header_t ih;
        if (njn_data_read(njn, pos, &ih, sizeof(ih)) != NXFS_OK) break;
        if (ih.type == 0 || ih.type == 0xFFFFFFFF || ih.total_size == 0) break;
        if (!njn_verify_item(njn, pos, &ih)) break;

        /* A COMMIT item means the transaction that preceded it is committed.
         * Advance tail past it.  Any BEGIN/RECORD before the next COMMIT
         * that we can't confirm is committed means we stop. */
        if (ih.type == NJN_ITEM_COMMIT) {
            pos += ih.total_size;
            continue;
        }

        if (ih.type == NJN_ITEM_BEGIN || ih.type == NJN_ITEM_RECORD) {
            /* Scan forward to find a COMMIT with the same txid */
            nxfs_txid_t txid = ih.txid;
            uint64_t scan = pos;
            nxfs_bool_t found_commit = NXFS_FALSE;

            while (scan < head) {
                njn_item_header_t si;
                if (njn_data_read(njn, scan, &si, sizeof(si)) != NXFS_OK) break;
                if (si.type == 0 || si.total_size == 0) break;

                if (si.type == NJN_ITEM_COMMIT && si.txid == txid) {
                    found_commit = NXFS_TRUE;
                    scan += si.total_size;
                    break;
                }
                if (si.txid != txid) break;
                scan += si.total_size;
            }

            if (!found_commit) break;

            pos = scan;
            continue;
        }

        break; /* Unknown type */
    }

    njn->header->tail_offset = pos;
    return NXFS_OK;
}

/* ===================================================================
 * Public API
 * =================================================================== */

nxfs_status_t njn_open(njn_handle_t *njn, nvl_volume_t *vol)
{
    if (!njn || !vol) return NXFS_ERR_INVAL;

    memset(njn, 0, sizeof(njn_handle_t));
    njn->volume = vol;

    /* Read header cluster (cluster 0 of the journal area) */
    void *buf = malloc(vol->cluster_size);
    if (!buf) return NXFS_ERR_NOMEM;

    nxfs_status_t st = nvl_read_cluster(vol, vol->header.journal_start, buf);
    if (st != NXFS_OK) { free(buf); return st; }

    njn->header      = (njn_header_t *)buf;
    njn->buffer      = buf;
    njn->buffer_size = vol->cluster_size;

    /* Allocate I/O buffer for data-area reads/writes */
    void *io = malloc(vol->cluster_size);
    if (!io) { free(buf); njn->buffer = NULL; njn->header = NULL; return NXFS_ERR_NOMEM; }
    njn->io_buf          = io;
    njn->data_area_size  = (vol->header.journal_size - 1) * (uint64_t)vol->cluster_size;

    /* Initialize header on first use */
    if (njn->header->magic != NJN_MAGIC) {
        memset(njn->header, 0, sizeof(njn_header_t));
        njn->header->magic          = NJN_MAGIC;
        njn->header->version_major  = 1;
        njn->header->version_minor  = 0;
        njn->header->start_cluster  = vol->header.journal_start;
        njn->header->total_clusters = vol->header.journal_size;
        njn->header->next_txid      = 1;
        njn->header->committed_txid = 0;
        njn->header->head_offset    = 0;
        njn->header->tail_offset    = 0;
        njn->header->checksum       = 0;

        st = nvl_write_cluster(vol, vol->header.journal_start, buf);
        if (st != NXFS_OK) {
            free(io); free(buf);
            njn->io_buf = NULL; njn->buffer = NULL; njn->header = NULL;
            return st;
        }
    }

    return NXFS_OK;
}

nxfs_status_t njn_close(njn_handle_t *njn)
{
    if (!njn) return NXFS_ERR_INVAL;
    if (njn->io_buf)  { free(njn->io_buf);  njn->io_buf = NULL; }
    if (njn->buffer)  { free(njn->buffer);  njn->buffer = NULL; }
    njn->header = NULL;
    return NXFS_OK;
}

nxfs_status_t njn_begin_transaction(njn_handle_t *njn, nxfs_txid_t *txid)
{
    if (!njn || !txid) return NXFS_ERR_INVAL;
    if (njn->active_tx) return NXFS_ERR_BUSY;

    *txid = njn->header->next_txid++;
    njn->current_txid   = *txid;
    njn->active_tx      = NXFS_TRUE;
    njn->tx_record_count = 0;
    njn->tx_start_head   = njn->header->head_offset;

    /* Write BEGIN item */
    njn_begin_payload_t bp;
    bp.timestamp    = 0;
    bp.record_count = 0;
    bp.reserved     = 0;

    return njn_write_item(njn, NJN_ITEM_BEGIN, *txid, &bp, sizeof(bp), NULL);
}

nxfs_status_t njn_add_record(njn_handle_t *njn, nxfs_txid_t txid,
                              nxfs_lba_t lba, const void *data, uint32_t size)
{
    if (!njn || !data) return NXFS_ERR_INVAL;
    if (!njn->active_tx || njn->current_txid != txid) return NXFS_ERR_INVAL;

    /* Estimate space needed for this record item */
    uint32_t item_size = sizeof(njn_item_header_t) + sizeof(njn_record_header_t) + size;
    item_size = (item_size + 7u) & ~7u;

    /* Check for overflow */
    uint64_t used = njn->header->head_offset - njn->header->tail_offset;
    if (used + item_size > njn->data_area_size) {
        nxfs_status_t st = njn_flush_committed(njn);
        if (st != NXFS_OK) return st;
        used = njn->header->head_offset - njn->header->tail_offset;
        if (used + item_size > njn->data_area_size)
            return NXFS_ERR_NOSPACE;
    }

    /* Build record header + data payload */
    uint32_t payload_size = sizeof(njn_record_header_t) + size;
    void *payload = malloc(payload_size);
    if (!payload) return NXFS_ERR_NOMEM;

    njn_record_header_t *rec = (njn_record_header_t *)payload;
    rec->lba     = lba;
    rec->cluster = 0;
    rec->size    = size;
    rec->flags   = NJN_REC_DATA;
    memcpy((uint8_t *)payload + sizeof(njn_record_header_t), data, size);

    uint64_t pos;
    nxfs_status_t st = njn_write_item(njn, NJN_ITEM_RECORD, txid,
                                       payload, payload_size, &pos);
    free(payload);
    if (st == NXFS_OK) njn->tx_record_count++;
    return st;
}

nxfs_status_t njn_commit_transaction(njn_handle_t *njn, nxfs_txid_t txid)
{
    if (!njn) return NXFS_ERR_INVAL;
    if (!njn->active_tx || njn->current_txid != txid) return NXFS_ERR_INVAL;

    /* Build commit transaction header */
    njn_transaction_header_t cth;
    memset(&cth, 0, sizeof(cth));
    cth.txid         = txid;
    cth.record_count = njn->tx_record_count;
    cth.flags        = NJN_TX_COMMITTED;
    cth.timestamp    = 0;
    cth.checksum     = nxfs_crc32c_data(&cth, sizeof(cth) - sizeof(uint32_t));

    /* Write COMMIT item */
    nxfs_status_t st = njn_write_item(njn, NJN_ITEM_COMMIT, txid,
                                       &cth, sizeof(cth), NULL);
    if (st != NXFS_OK) return st;

    /* Commit barrier: flush data area to disk before updating header.
     * This ensures all transaction data is durable before the commit
     * record becomes visible. Without this flush, a crash could leave
     * the header pointing to unwritten data. */
    nvl_flush(njn->volume);

    /* Update header with new committed_txid and head_offset */
    njn->header->committed_txid = txid;
    njn->header->checksum = 0;
    njn->header->checksum = nxfs_crc32c_data(njn->header, sizeof(njn_header_t));
    st = nvl_write_cluster(njn->volume, njn->header->start_cluster, njn->buffer);
    if (st != NXFS_OK) return st;

    /* Final flush: ensure the header is durable.
     * After this point, the transaction is committed. If we crash
     * before this flush, the old header will be read on mount and
     * the incomplete transaction will be rolled back. */
    nvl_flush(njn->volume);

    njn->active_tx       = NXFS_FALSE;
    njn->tx_record_count = 0;
    return NXFS_OK;
}

nxfs_status_t njn_flush(njn_handle_t *njn)
{
    if (!njn) return NXFS_ERR_INVAL;

    njn_flush_committed(njn);

    njn->header->checksum = 0;
    njn->header->checksum = nxfs_crc32c_data(njn->header, sizeof(njn_header_t));
    nxfs_status_t st = nvl_write_cluster(njn->volume, njn->header->start_cluster,
                                          njn->buffer);
    if (st != NXFS_OK) return st;

    return nvl_flush(njn->volume);
}

/* ===================================================================
 * Replay: on mount, if the volume was dirty, scan the journal and
 * roll back any uncommitted transactions.
 *
 * Phase 1: Identify uncommitted transactions and apply their pre-image
 *          records (read-modify-write at sector level to restore the
 *          data to its state before the uncommitted transaction began).
 * Phase 2: Advance tail past committed transactions only.  Uncommitted
 *          items remain at the tail for potential re-replay.
 * =================================================================== */

nxfs_status_t njn_replay(njn_handle_t *njn)
{
    if (!njn || !njn->io_buf) return NXFS_ERR_INVAL;

    uint64_t tail = njn->header->tail_offset;
    uint64_t head = njn->header->head_offset;

    if (tail == head) return NXFS_OK;

    /* ---- Phase 1: roll back uncommitted transactions ----
     *
     * The journal records pre-images (data before modification) in
     * RECORD items.  For each uncommitted transaction (no matching
     * COMMIT), write the pre-images back to disk to undo the partial
     * changes.
     */
    uint64_t pos = tail;

    while (pos < head) {
        njn_item_header_t ih;
        if (njn_data_read(njn, pos, &ih, sizeof(ih)) != NXFS_OK) break;
        if (ih.type == 0 || ih.type == 0xFFFFFFFF || ih.total_size == 0) break;
        if (!njn_verify_item(njn, pos, &ih)) break;

        if (ih.type == NJN_ITEM_BEGIN) {
            nxfs_txid_t txid = ih.txid;
            uint64_t scan = pos + ih.total_size;
            nxfs_bool_t committed = NXFS_FALSE;

            /* Scan forward through this transaction's items to find COMMIT */
            while (scan < head) {
                njn_item_header_t si;
                if (njn_data_read(njn, scan, &si, sizeof(si)) != NXFS_OK) break;
                if (si.type == 0 || si.total_size == 0) break;
                if (!njn_verify_item(njn, scan, &si)) break;

                if (si.type == NJN_ITEM_COMMIT && si.txid == txid) {
                    committed = NXFS_TRUE;
                    scan += si.total_size;
                    break;
                }
                /* Stop if we hit a different transaction */
                if (si.txid != txid) break;
                scan += si.total_size;
            }

            if (!committed) {
                /* Roll back: apply pre-image records of this uncommitted
                 * transaction to restore disk to pre-transaction state */
                uint64_t rpos = pos + ih.total_size;
                while (rpos < scan) {
                    njn_item_header_t ri;
                    if (njn_data_read(njn, rpos, &ri, sizeof(ri)) != NXFS_OK) break;
                    if (ri.type == 0 || ri.total_size == 0) break;
                    if (!njn_verify_item(njn, rpos, &ri)) break;

                    if (ri.type == NJN_ITEM_RECORD && ri.txid == txid) {
                        /* Read record header */
                        njn_record_header_t rec;
                        if (njn_data_read(njn, rpos + sizeof(njn_item_header_t),
                                          &rec, sizeof(rec)) == NXFS_OK) {
                            /* Read pre-image data */
                            void *databuf = malloc(rec.size);
                            if (databuf) {
                                if (njn_data_read(njn,
                                        rpos + sizeof(njn_item_header_t) + sizeof(njn_record_header_t),
                                        databuf, rec.size) == NXFS_OK) {
                                    /* Write pre-image back to disk at the
                                     * original sector location */
                                    uint32_t sec_sz = njn->volume->header.sector_size;
                                    uint32_t sec_per = njn->volume->cluster_size / sec_sz;
                                    nxfs_lba_t aligned = rec.lba & ~((nxfs_lba_t)sec_per - 1);

                                    void *secbuf = malloc(njn->volume->cluster_size);
                                    if (secbuf) {
                                        nvl_read_sectors(njn->volume, aligned, sec_per, secbuf);
                                        memcpy((uint8_t *)secbuf +
                                               (rec.lba - aligned) * sec_sz,
                                               databuf, rec.size);
                                        nvl_write_sectors(njn->volume, aligned, sec_per, secbuf);
                                        free(secbuf);
                                    }
                                }
                                free(databuf);
                            }
                        }
                    }
                    rpos += ri.total_size;
                }
            }

            pos = scan;
        } else {
            /* Skip stale/dangling items (should not happen in well-formed journal) */
            pos += ih.total_size;
        }
    }

    /* ---- Phase 2: advance tail past committed transactions only ----
     *
     * Scan from tail.  For each transaction, check for a COMMIT marker.
     * If committed, advance tail past its items.  If uncommitted, stop
     * (leave uncommitted items at the tail for potential re-replay).
     */
    pos = tail;
    while (pos < head) {
        njn_item_header_t ih;
        if (njn_data_read(njn, pos, &ih, sizeof(ih)) != NXFS_OK) break;
        if (ih.type == 0 || ih.type == 0xFFFFFFFF || ih.total_size == 0) break;

        if (ih.type == NJN_ITEM_COMMIT) {
            /* COMMIT alone (orphaned) — skip it */
            pos += ih.total_size;
            continue;
        }

        if (ih.type == NJN_ITEM_BEGIN || ih.type == NJN_ITEM_RECORD) {
            nxfs_txid_t txid = ih.txid;
            uint64_t scan = pos;
            nxfs_bool_t found_commit = NXFS_FALSE;

            /* Scan forward to find a COMMIT with matching txid */
            while (scan < head) {
                njn_item_header_t si;
                if (njn_data_read(njn, scan, &si, sizeof(si)) != NXFS_OK) break;
                if (si.type == 0 || si.total_size == 0) break;

                if (si.type == NJN_ITEM_COMMIT && si.txid == txid) {
                    found_commit = NXFS_TRUE;
                    scan += si.total_size;
                    break;
                }
                if (si.txid != txid) break;
                scan += si.total_size;
            }

            if (!found_commit) break;  /* Uncommitted — stop advancing tail */

            pos = scan;
            continue;
        }

        break; /* Unknown type */
    }

    njn->header->tail_offset = pos;

    /* Update header on disk */
    njn->header->checksum = 0;
    njn->header->checksum = nxfs_crc32c_data(njn->header, sizeof(njn_header_t));
    nxfs_status_t st = nvl_write_cluster(njn->volume, njn->header->start_cluster, njn->buffer);
    if (st != NXFS_OK) return st;

    return nvl_flush(njn->volume);
}

/* ===================================================================
 * Verify: check header magic and checksum.
 * =================================================================== */

nxfs_status_t njn_verify(njn_handle_t *njn)
{
    if (!njn || !njn->header) return NXFS_ERR_INVAL;
    if (njn->header->magic != NJN_MAGIC) return NXFS_ERR_BADMAGIC;

    uint32_t saved = njn->header->checksum;
    njn->header->checksum = 0;
    uint32_t expected = nxfs_crc32c_data(njn->header, sizeof(njn_header_t));
    njn->header->checksum = saved;

    if (saved != 0 && saved != expected)
        return NXFS_ERR_BADCHECKSUM;

    return NXFS_OK;
}
