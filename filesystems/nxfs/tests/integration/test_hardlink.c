#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_hard_link_create(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_hlink", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/original.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "linked data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_link(&tv.vol, "/original.txt", "/hardlink.txt"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/original.txt") != 0);
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/hardlink.txt") != 0);

    char buf[32];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/original.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 11);
    ASSERT_MEM_EQ(buf, "linked data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_unlink(&tv.vol, "/original.txt"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/original.txt") == 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, hardlink, test_hard_link_create, "Hard link create and unlink")
