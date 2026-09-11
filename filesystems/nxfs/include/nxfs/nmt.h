/*
 * nmt.h - NMT Master Metadata Table (STEP 3.5)
 *
 * The NMT is the master index of all metadata structures
 * in the volume. It maps well-known metadata regions
 * (MFT, journal, bitmaps, etc.) to their locations.
 */

#ifndef NXFS_NMT_H
#define NXFS_NMT_H

#include "nxfs_types.h"
#include "nvl.h"

/* NMT record types */
typedef enum {
    NMT_REC_MFT          = 0x00,
    NMT_REC_MFT_MIRROR   = 0x01,
    NMT_REC_BITMAP       = 0x02,
    NMT_REC_JOURNAL      = 0x03,
    NMT_REC_NACL         = 0x04,
    NMT_REC_NQT          = 0x05,
    NMT_REC_NIX          = 0x06,
    NMT_REC_NSP          = 0x07,
    NMT_REC_ROOT_DIR     = 0x10,
    NMT_REC_SECURITY     = 0x11,
    NMT_REC_VOLUME_LABEL = 0x12,
    NMT_REC_USER_DEFINED = 0x80
} nmt_record_type_t;

/* NMT record flags */
#define NMT_FLAG_CRITICAL    0x01  /* Must not be moved */
#define NMT_FLAG_IN_USE      0x02  /* Record is active */
#define NMT_FLAG_DIRTY       0x04  /* Record needs flush */

/* NMT record entry */
typedef struct {
    uint32_t            type;           /* nmt_record_type_t */
    uint32_t            flags;          /* NMT_FLAG_* */
    nxfs_cluster_t      start_cluster;  /* Start cluster of the metadata */
    uint64_t            size_clusters;  /* Size in clusters */
    uint64_t            size_bytes;     /* Size in bytes */
    uint32_t            record_count;   /* Number of records (for tables) */
    uint32_t            checksum;       /* CRC32 of the metadata */
    uint8_t             reserved[32];
} nmt_entry_t;

/* NMT header */
typedef struct {
    uint32_t        magic;          /* NMT_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        entry_count;    /* Number of active entries */
    uint32_t        max_entries;    /* Maximum entries */
    uint64_t        total_size;     /* Total size in bytes */
    uint32_t        checksum;       /* CRC32 of NMT */
    uint8_t         reserved[480];
} nmt_header_t;

/* NMT handle */
typedef struct {
    nvl_volume_t   *volume;
    nmt_header_t   *header;
    nmt_entry_t    *entries;
    uint32_t        entry_count;
    nxfs_bool_t     dirty;
} nmt_handle_t;

/* NMT operations */
nxfs_status_t nmt_open(nmt_handle_t *nmt, nvl_volume_t *vol);
nxfs_status_t nmt_close(nmt_handle_t *nmt);
nxfs_status_t nmt_flush(nmt_handle_t *nmt);
nxfs_status_t nmt_find(nmt_handle_t *nmt, nmt_record_type_t type, nmt_entry_t **entry);
nxfs_status_t nmt_add(nmt_handle_t *nmt, nmt_record_type_t type, nxfs_cluster_t start,
                       uint64_t clusters, uint64_t bytes);
nxfs_status_t nmt_remove(nmt_handle_t *nmt, nmt_record_type_t type);
nxfs_status_t nmt_verify(nmt_handle_t *nmt);

#endif /* NXFS_NMT_H */
