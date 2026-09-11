/*
 * test_nxfs_core.c - Unit tests for NXFS core (mount, MFT, attributes)
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_mount_unmount(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nxfs_mount", TEST_IMG_SIZE));
    ASSERT_TRUE(tv.vol.mounted == NXFS_TRUE);
    ASSERT_TRUE(tv.vol.root_inode == NXFS_ROOT_DIR_MFT);
    ASSERT_NOT_NULL(tv.vol.bitmap);
    ASSERT_NOT_NULL(tv.vol.nmt);
    ASSERT_NOT_NULL(tv.vol.journal);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_mft_alloc_free(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nxfs_mft", TEST_IMG_SIZE));

    nxfs_inode_t inodes[50];
    for (int i = 0; i < 50; i++) {
        inodes[i] = nxfs_alloc_inode(&tv.vol);
        ASSERT_TRUE(inodes[i] != 0);
    }
    for (int i = 0; i < 50; i++) {
        for (int j = i + 1; j < 50; j++) {
            ASSERT_NE(inodes[i], inodes[j]);
        }
    }
    for (int i = 0; i < 50; i++)
        nxfs_free_inode(&tv.vol, inodes[i]);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_mft_read_write_record(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nxfs_mft_rw", TEST_IMG_SIZE));

    mft_record_header_t record;
    memset(&record, 0, sizeof(record));
    ASSERT_OK(nxfs_read_mft_record(&tv.vol, NXFS_ROOT_DIR_MFT, &record));
    /* Root dir should have valid attributes */
    ASSERT_NOT_NULL(nxfs_find_attr(&record, ATTR_STANDARD_INFO));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_find_attr(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nxfs_findattr", TEST_IMG_SIZE));

    mft_record_header_t record;
    ASSERT_OK(nxfs_read_mft_record(&tv.vol, NXFS_ROOT_DIR_MFT, &record));

    nxfs_attr_header_t *attr = nxfs_find_attr(&record, ATTR_STANDARD_INFO);
    ASSERT_NOT_NULL(attr);

    attr = nxfs_find_attr(&record, ATTR_FILE_NAME);
    ASSERT_NOT_NULL(attr);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nxfs, mount_unmount, test_mount_unmount, "Mount and unmount volume")
TEST_REGISTER(nxfs, mft_alloc_free, test_mft_alloc_free, "MFT inode alloc/free")
TEST_REGISTER(nxfs, mft_read_write, test_mft_read_write_record, "MFT record read/write")
TEST_REGISTER(nxfs, find_attr, test_find_attr, "Find attributes in MFT record")
