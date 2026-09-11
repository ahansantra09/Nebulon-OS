/*
 * format.h - NXFS Formatter (STEP 3.21)
 */

#ifndef NXFS_FORMAT_H
#define NXFS_FORMAT_H

#include "nxfs.h"
#include "nvl.h"

/* Format options */
typedef struct {
    char            label[64];
    uint32_t        cluster_size;
    uint64_t        journal_size;
    uint64_t        nmt_size;
    uint64_t        nacl_size;
    uint64_t        nqt_size;
    uint64_t        nix_size;
    uint64_t        mft_size;       /* MFT size in clusters (default: 512 = ~2M records) */
    uint32_t        flags;
} nxfs_format_options_t;

/* Format flags */
#define NXFS_FMT_QUICK     0x01
#define NXFS_FMT_VERBOSE   0x02
#define NXFS_FMT_FORCE     0x04

/* Formatter operations */
nxfs_status_t nxfs_format(nxfs_block_device_t *disk, uint64_t base_lba,
                           const nxfs_format_options_t *opts);
nxfs_status_t nxfs_format_quick(nxfs_block_device_t *disk, uint64_t base_lba,
                                 const char *label);
nxfs_status_t nxfs_format_default_options(nxfs_format_options_t *opts);

#endif /* NXFS_FORMAT_H */
