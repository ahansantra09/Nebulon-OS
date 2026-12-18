#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/file.h"
#include <string.h>

static int test_reparse_point_lifecycle(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_reparse", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/mount.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_close(fh);

    const char *target = "/target/path";
    ASSERT_OK(nxfs_set_reparse_point(&tv.vol, "/mount.txt",
              NXFS_REPARSE_TAG_MOUNT_POINT, target, strlen(target) + 1));

    uint32_t tag;
    uint32_t rlen = 256;
    uint8_t rdata[256];
    ASSERT_OK(nxfs_get_reparse_point(&tv.vol, "/mount.txt", &tag, rdata, &rlen));
    ASSERT_EQ(tag, NXFS_REPARSE_TAG_MOUNT_POINT);

    ASSERT_OK(nxfs_delete_reparse_point(&tv.vol, "/mount.txt"));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, reparse, test_reparse_point_lifecycle, "Reparse point lifecycle")
