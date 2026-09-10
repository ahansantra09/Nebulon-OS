#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/file.h"
#include <string.h>

static int test_symlink_create_read(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_symlink", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/target.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "target data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/link.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_close(fh);

    const char *target = "/target.txt";
    ASSERT_OK(nxfs_set_reparse_point(&tv.vol, "/link.txt",
              NXFS_REPARSE_TAG_SYMLINK, target, strlen(target) + 1));

    char buf[64];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_readlink(&tv.vol, "/link.txt", buf, sizeof(buf)));
    ASSERT_TRUE(strcmp(buf, "/target.txt") == 0);

    uint32_t tag;
    uint32_t rlen = sizeof(buf);
    ASSERT_OK(nxfs_get_reparse_point(&tv.vol, "/link.txt", &tag, buf, &rlen));
    ASSERT_EQ(tag, NXFS_REPARSE_TAG_SYMLINK);

    ASSERT_OK(nxfs_delete_reparse_point(&tv.vol, "/link.txt"));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, symlink, test_symlink_create_read, "Symlink create and read")
