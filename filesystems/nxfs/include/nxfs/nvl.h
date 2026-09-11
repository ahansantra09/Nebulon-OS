/*
 * nvl.h - Nebulon Volume Format (STEP 3.4)
 *
 * NVL is the partition/volume format used by NXFS.
 * It defines how physical storage is organized into
 * logical volumes.
 */

#ifndef NXFS_NVL_H
#define NXFS_NVL_H

#include "nxfs_types.h"
#include "block.h"

/* NVL Header (at sector 0 of each volume) */
typedef struct {
    uint32_t        magic;              /* NVL_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        flags;
    nxfs_uuid_t     volume_uuid;
    char            volume_label[64];
    uint64_t        total_sectors;
    uint32_t        sector_size;
    uint32_t        cluster_size;
    uint64_t        mft_start;          /* MFT start cluster */
    uint64_t        mft_mirror_start;   /* MFT mirror start cluster */
    uint64_t        journal_start;      /* Journal start cluster */
    uint64_t        journal_size;       /* Journal size in clusters */
    uint64_t        bitmap_start;       /* Allocation bitmap start */
    uint64_t        bitmap_size;        /* Bitmap size in clusters */
    uint64_t        nmt_start;          /* NMT start cluster */
    uint64_t        nmt_size;           /* NMT size in clusters */
    uint64_t        nacl_start;         /* NACL start cluster */
    uint64_t        nacl_size;          /* NACL size in clusters */
    uint64_t        nqt_start;          /* NQT start cluster */
    uint64_t        nqt_size;           /* NQT size in clusters */
    uint64_t        nix_start;          /* NIX start cluster */
    uint64_t        nix_size;           /* NIX size in clusters */
    uint64_t        data_start;         /* Data area start cluster */
    uint64_t        data_size;          /* Data area size in clusters */
    uint32_t        checksum;
    uint8_t         reserved[384];
} nvl_header_t;

/* NVL partition table entry (for GPT/MBR) */
#define NVL_PARTITION_TYPE  0x4E584653  /* "NXFS" in MBR */

/* NVL flags */
#define NVL_FLAG_DIRTY         0x0001
#define NVL_FLAG_ENCRYPTED     0x0002
#define NVL_FLAG_COMPRESSED    0x0004
#define NVL_FLAG_READ_ONLY     0x0008

/* NVL volume handle */
typedef struct {
    nxfs_block_device_t *disk;
    nvl_header_t         header;
    uint64_t             base_lba;
    uint32_t             cluster_size;
    nxfs_bool_t          mounted;
} nvl_volume_t;

/* NVL operations */
nxfs_status_t nvl_open(nvl_volume_t *vol, nxfs_block_device_t *disk, uint64_t base_lba);
nxfs_status_t nvl_close(nvl_volume_t *vol);
nxfs_status_t nvl_read_cluster(nvl_volume_t *vol, nxfs_cluster_t cluster, void *buf);
nxfs_status_t nvl_write_cluster(nvl_volume_t *vol, nxfs_cluster_t cluster, const void *buf);
nxfs_status_t nvl_read_sectors(nvl_volume_t *vol, nxfs_lba_t lba, uint32_t count, void *buf);
nxfs_status_t nvl_write_sectors(nvl_volume_t *vol, nxfs_lba_t lba, uint32_t count, const void *buf);
nxfs_status_t nvl_flush(nvl_volume_t *vol);
nxfs_status_t nvl_format(nvl_volume_t *vol, const char *label, uint64_t mft_clusters);

#endif /* NXFS_NVL_H */
