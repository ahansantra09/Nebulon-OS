/*
 * njn.h - NJN Journal Format (STEP 3.9)
 *
 * Transaction journal for crash consistency.
 * Uses a circular buffer layout across the journal's cluster range.
 */

#ifndef NXFS_NJN_H
#define NXFS_NJN_H

#include "nxfs_types.h"
#include "nvl.h"

/* NJN Journal Header (stored in cluster 0 of the journal area) */
typedef struct {
    uint32_t        magic;          /* NJN_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        flags;
    uint64_t        total_clusters; /* Journal size in clusters */
    uint64_t        start_cluster;  /* Journal start on disk */
    nxfs_txid_t     next_txid;      /* Next transaction ID */
    nxfs_txid_t     committed_txid; /* Last committed transaction */
    uint64_t        head_offset;    /* Write head (absolute byte offset in data area) */
    uint64_t        tail_offset;    /* Read tail (absolute byte offset in data area) */
    uint32_t        checksum;
    uint8_t         reserved[476];
} njn_header_t;

/* Transaction header (payload of BEGIN/COMMIT items) */
typedef struct {
    nxfs_txid_t     txid;
    uint32_t        record_count;   /* Number of records in transaction */
    uint32_t        flags;
    uint64_t        timestamp;
    uint32_t        checksum;
} njn_transaction_header_t;

/* Transaction flags */
#define NJN_TX_COMMITTED    0x01
#define NJN_TX_FLUSHED      0x02

/* Journal record header (payload of RECORD items) */
typedef struct {
    nxfs_lba_t      lba;            /* Target LBA */
    uint64_t        cluster;        /* Target cluster */
    uint32_t        size;           /* Data size in bytes */
    uint32_t        flags;
    /* Data follows this header */
} njn_record_header_t;

/* Journal record flags */
#define NJN_REC_DATA        0x01    /* Record contains sector data */
#define NJN_REC_METADATA    0x02    /* Record is metadata */
#define NJN_REC_COMMIT      0x04    /* Record is a commit marker */

/*
 * Circular buffer item types.
 * The journal data area (clusters 1..N-1) is a circular byte buffer.
 * Each item starts with njn_item_header_t, followed by type-specific payload.
 */
#define NJN_ITEM_BEGIN   0x4245474E  /* "BEGN" */
#define NJN_ITEM_RECORD  0x52454344  /* "RECD" */
#define NJN_ITEM_COMMIT  0x434D5458  /* "CMTX" */

/* Common item header in the circular buffer (16 bytes) */
typedef struct {
    uint32_t type;        /* NJN_ITEM_* */
    uint32_t txid;        /* Transaction ID */
    uint32_t total_size;  /* Total item size incl. header, 8-byte aligned */
    uint32_t checksum;    /* CRC32 of entire item (checksum field zeroed) */
} njn_item_header_t;

/* Transaction begin payload (follows njn_item_header_t for NJN_ITEM_BEGIN) */
typedef struct {
    uint64_t timestamp;
    uint32_t record_count;
    uint32_t reserved;
} njn_begin_payload_t;

/* NJN handle */
typedef struct {
    nvl_volume_t     *volume;
    njn_header_t     *header;
    void             *buffer;        /* Journal header buffer (cluster 0) */
    uint64_t          buffer_size;
    void             *io_buf;        /* I/O buffer for data area clusters */
    uint64_t          data_area_size; /* (total_clusters - 1) * cluster_size */
    nxfs_txid_t       current_txid;
    nxfs_bool_t       active_tx;
    uint32_t          tx_record_count;
    uint64_t          tx_start_head;
} njn_handle_t;

/* NJN operations */
nxfs_status_t njn_open(njn_handle_t *njn, nvl_volume_t *vol);
nxfs_status_t njn_close(njn_handle_t *njn);
nxfs_status_t njn_begin_transaction(njn_handle_t *njn, nxfs_txid_t *txid);
nxfs_status_t njn_add_record(njn_handle_t *njn, nxfs_txid_t txid,
                              nxfs_lba_t lba, const void *data, uint32_t size);
nxfs_status_t njn_commit_transaction(njn_handle_t *njn, nxfs_txid_t txid);
nxfs_status_t njn_flush(njn_handle_t *njn);
nxfs_status_t njn_replay(njn_handle_t *njn);
nxfs_status_t njn_verify(njn_handle_t *njn);

#endif /* NXFS_NJN_H */
