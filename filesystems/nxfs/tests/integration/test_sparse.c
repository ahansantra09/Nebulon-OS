#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/file.h"
#include <string.h>

static int test_sparse_set_query(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_sparse", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/sparse.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "sparse data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_bool_t sparse;
    ASSERT_OK(nxfs_fsctl_query_sparse(&tv.vol, "/sparse.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_FALSE);

    ASSERT_OK(nxfs_set_sparse(&tv.vol, "/sparse.bin", NXFS_TRUE));
    ASSERT_OK(nxfs_fsctl_query_sparse(&tv.vol, "/sparse.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_TRUE);

    ASSERT_OK(nxfs_set_sparse(&tv.vol, "/sparse.bin", NXFS_FALSE));
    ASSERT_OK(nxfs_fsctl_query_sparse(&tv.vol, "/sparse.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_FALSE);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, sparse, test_sparse_set_query, "Sparse file set/query")
