/*
 * nvl.c - Nebulon Volume Format (STEP 3.4)
 */

#include "nxfs/nvl.h"
#include <string.h>

nxfs_status_t nvl_open(nvl_volume_t *vol, nxfs_block_device_t *disk, uint64_t base_lba)
{
    if (!vol || !disk)
        return NXFS_ERR_INVAL;

    memset(vol, 0, sizeof(nvl_volume_t));
    vol->disk = disk;
    vol->base_lba = base_lba;

    /* Read NVL header */
    nxfs_status_t st = nxfs_block_read(disk, base_lba, 1, &vol->header);
    if (st != NXFS_OK)
        return st;

    if (vol->header.magic != NVL_MAGIC)
        return NXFS_ERR_BADMAGIC;

    vol->cluster_size = vol->header.cluster_size;
    vol->mounted = NXFS_TRUE;

    return NXFS_OK;
}

nxfs_status_t nvl_close(nvl_volume_t *vol)
{
    if (!vol)
        return NXFS_ERR_INVAL;

    if (vol->header.flags & NVL_FLAG_DIRTY)
        nvl_flush(vol);

    vol->mounted = NXFS_FALSE;
    return NXFS_OK;
}

nxfs_status_t nvl_read_cluster(nvl_volume_t *vol, nxfs_cluster_t cluster, void *buf)
{
    if (!vol || !vol->disk || !buf)
        return NXFS_ERR_INVAL;

    uint32_t spc = vol->header.cluster_size / vol->header.sector_size;
    nxfs_lba_t lba = vol->base_lba + ((uint64_t)cluster * spc);

    return nxfs_block_read(vol->disk, lba, spc, buf);
}

nxfs_status_t nvl_write_cluster(nvl_volume_t *vol, nxfs_cluster_t cluster, const void *buf)
{
    if (!vol || !vol->disk || !buf)
        return NXFS_ERR_INVAL;

    uint32_t spc = vol->header.cluster_size / vol->header.sector_size;
    nxfs_lba_t lba = vol->base_lba + ((uint64_t)cluster * spc);

    vol->header.flags |= NVL_FLAG_DIRTY;

    return nxfs_block_write(vol->disk, lba, spc, buf);
}

nxfs_status_t nvl_read_sectors(nvl_volume_t *vol, nxfs_lba_t lba, uint32_t count, void *buf)
{
    if (!vol || !vol->disk)
        return NXFS_ERR_INVAL;

    return nxfs_block_read(vol->disk, vol->base_lba + lba, count, buf);
}

nxfs_status_t nvl_write_sectors(nvl_volume_t *vol, nxfs_lba_t lba, uint32_t count, const void *buf)
{
    if (!vol || !vol->disk)
        return NXFS_ERR_INVAL;

    vol->header.flags |= NVL_FLAG_DIRTY;

    return nxfs_block_write(vol->disk, vol->base_lba + lba, count, buf);
}

nxfs_status_t nvl_flush(nvl_volume_t *vol)
{
    if (!vol || !vol->disk)
        return NXFS_ERR_INVAL;

    nxfs_status_t st = nxfs_block_write(vol->disk, vol->base_lba, 1, &vol->header);
    if (st == NXFS_OK)
        vol->header.flags &= ~NVL_FLAG_DIRTY;

    return st;
}

nxfs_status_t nvl_format(nvl_volume_t *vol, const char *label, uint64_t mft_clusters)
{
    if (!vol || !vol->disk)
        return NXFS_ERR_INVAL;

    memset(&vol->header, 0, sizeof(nvl_header_t));

    vol->header.magic = NVL_MAGIC;
    vol->header.version_major = 1;
    vol->header.version_minor = 0;
    vol->header.sector_size = vol->disk->sector_size;
    vol->header.cluster_size = NXFS_CLUSTER_SIZE;

    if (label)
        strncpy(vol->header.volume_label, label, sizeof(vol->header.volume_label) - 1);

    /* Layout: header(1) -> reserved(1) -> bitmap -> nmt -> nacl -> nqt -> nix -> journal -> data */
    uint64_t total = vol->disk->total_sectors;
    uint64_t spc = NXFS_CLUSTER_SIZE / vol->disk->sector_size;
    uint64_t total_clusters = total / spc;

    /* Minimum MFT size: 1 cluster. Maximum: cap so data area gets at least 1 cluster. */
    if (mft_clusters == 0)
        mft_clusters = 1;

    /* Ensure layout metadata fits: bitmap(1) + nmt(4) + nacl(2) + nqt(2) + nix(4) +
     * journal(~4%) + mft + mirror(16) + data(1+) <= total_clusters */
    uint64_t overhead_fixed = 1 + 4 + 2 + 2 + 4 + 16 + 1;  /* bitmap..mirror + data_min */
    uint64_t journal_max = (total_clusters * 4 / 100 > 0) ? total_clusters * 4 / 100 : 1;
    uint64_t overhead = overhead_fixed + journal_max;

    if (mft_clusters > total_clusters || total_clusters - overhead < mft_clusters) {
        /* Cap MFT to 10% of volume or whatever fits */
        uint64_t max_mft = (total_clusters > overhead + 1) ? (total_clusters - overhead) : 1;
        if (mft_clusters > max_mft)
            mft_clusters = max_mft;
        if (mft_clusters == 0)
            mft_clusters = 1;
    }

    vol->header.total_sectors = total;
    vol->header.bitmap_start = 2;
    vol->header.bitmap_size = (total / spc / 8 + NXFS_CLUSTER_SIZE - 1) / NXFS_CLUSTER_SIZE;
    vol->header.nmt_start = vol->header.bitmap_start + vol->header.bitmap_size;
    vol->header.nmt_size = 4;
    vol->header.nacl_start = vol->header.nmt_start + vol->header.nmt_size;
    vol->header.nacl_size = 2;
    vol->header.nqt_start = vol->header.nacl_start + vol->header.nacl_size;
    vol->header.nqt_size = 2;
    vol->header.nix_start = vol->header.nqt_start + vol->header.nqt_size;
    vol->header.nix_size = 4;
    vol->header.journal_start = vol->header.nix_start + vol->header.nix_size;
    vol->header.journal_size = (total * 4 / 100 + spc - 1) / spc;  /* 4% of volume */
    vol->header.mft_start = vol->header.journal_start + vol->header.journal_size;
    vol->header.mft_mirror_start = vol->header.mft_start + mft_clusters;
    vol->header.data_start = vol->header.mft_mirror_start + 16;
    vol->header.data_size = total / spc - vol->header.data_start;

    return nvl_flush(vol);
}
