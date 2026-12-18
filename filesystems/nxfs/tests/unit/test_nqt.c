/*
 * test_nqt.c - Unit tests for NQT quota management
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_nqt_basic(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nqt_basic", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/quota_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "quota data", 10);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nqt, basic, test_nqt_basic, "NQT basic quota operations")
