#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/volume.h"
#include <string.h>

static int test_volume_mount_state(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "vol_mount", TEST_IMG_SIZE));
    ASSERT_TRUE(tv.vol.mounted == NXFS_TRUE);
    ASSERT_TRUE(tv.is_mounted == 1);
    test_vol_cleanup(&tv);
    ASSERT_TRUE(tv.is_mounted == 0);
    return 0;
}

static int test_volume_remount(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "vol_remount", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/remount.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "persist", 7);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(test_vol_remount(&tv));
    ASSERT_TRUE(tv.vol.mounted == NXFS_TRUE);

    char buf[32];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/remount.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 7);
    ASSERT_MEM_EQ(buf, "persist", 7);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(volume, mount_state, test_volume_mount_state, "Volume mount/unmount state")
TEST_REGISTER(volume, remount, test_volume_remount, "Volume remount preserves data")
