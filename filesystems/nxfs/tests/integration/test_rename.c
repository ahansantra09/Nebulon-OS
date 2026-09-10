#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_file_rename_preserves_data(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_rename", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/old.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "rename me", 9);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_rename(&tv.vol, "/old.txt", "/new.txt"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/old.txt") == 0);
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/new.txt") != 0);

    char buf[32];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/new.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 9);
    ASSERT_MEM_EQ(buf, "rename me", 9);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, rename, test_file_rename_preserves_data, "File rename preserves data")
