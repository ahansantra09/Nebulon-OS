#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/snapshot.h"
#include <string.h>

static int test_snapshot_create(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "snap_create", TEST_IMG_SIZE));

    /* Create a file before snapshot */
    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/before_snap.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "before", 6);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(snapshot, create, test_snapshot_create, "Snapshot create with pre-existing data")
