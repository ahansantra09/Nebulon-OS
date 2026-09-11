/*
 * test_index.c - Unit tests for index (B-tree) operations
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_index_root_exists(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "idx_root", TEST_IMG_SIZE));

    mft_record_header_t record;
    ASSERT_OK(nxfs_read_mft_record(&tv.vol, NXFS_ROOT_DIR_MFT, &record));
    nxfs_attr_header_t *attr = nxfs_find_attr(&record, ATTR_INDEX_ROOT);
    ASSERT_NOT_NULL(attr);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_index_add_entry(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "idx_add", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/idx_file.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "indexed", 7);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/idx_file.txt") != 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(index, root_exists, test_index_root_exists, "Index root attribute exists")
TEST_REGISTER(index, add_entry, test_index_add_entry, "Add entry to directory index")
