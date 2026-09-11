#include "framework/test.h"
#include "tools/test_volume.h"

static int test_mount_unmount_lifecycle(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_lifecycle", TEST_IMG_SIZE));
    ASSERT_TRUE(tv.vol.mounted == NXFS_TRUE);
    ASSERT_OK(test_vol_remount(&tv));
    ASSERT_TRUE(tv.vol.mounted == NXFS_TRUE);
    test_vol_cleanup(&tv);
    ASSERT_TRUE(tv.is_mounted == 0);
    return 0;
}

static int test_format_and_mount(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_format", TEST_IMG_SIZE));
    ASSERT_TRUE(tv.vol.root_inode == NXFS_ROOT_DIR_MFT);
    ASSERT_NOT_NULL(tv.vol.bitmap);
    ASSERT_NOT_NULL(tv.vol.nmt);
    ASSERT_NOT_NULL(tv.vol.journal);
    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, mount_lifecycle, test_mount_unmount_lifecycle, "Full mount/unmount lifecycle")
TEST_REGISTER(integration, format_mount, test_format_and_mount, "Format and mount volume")
