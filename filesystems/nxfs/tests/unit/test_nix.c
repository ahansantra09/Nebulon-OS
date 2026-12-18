/*
 * test_nix.c - Unit tests for NIX full-text indexing
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_nix_basic(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nix_basic", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/nix_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "index data", 10);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/nix_test.txt") != 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nix, basic, test_nix_basic, "NIX basic indexing")
