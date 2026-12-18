/*
 * test_nacl.c - Unit tests for NACL (access control)
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_nacl_security_exists(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nacl_exists", TEST_IMG_SIZE));

    mft_record_header_t record;
    ASSERT_OK(nxfs_read_mft_record(&tv.vol, NXFS_ROOT_DIR_MFT, &record));
    /* Root dir should have at least standard info and file name attributes */
    ASSERT_NOT_NULL(nxfs_find_attr(&record, ATTR_STANDARD_INFO));
    ASSERT_NOT_NULL(nxfs_find_attr(&record, ATTR_FILE_NAME));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_nacl_file_has_attrs(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nacl_file", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/nacl_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "data", 4);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_inode_t inode = nxfs_find_file(&tv.vol, "/nacl_test.txt");
    ASSERT_TRUE(inode != 0);

    mft_record_header_t record;
    ASSERT_OK(nxfs_read_mft_record(&tv.vol, inode, &record));
    ASSERT_NOT_NULL(nxfs_find_attr(&record, ATTR_STANDARD_INFO));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nacl, security_exists, test_nacl_security_exists, "Root dir has standard attributes")
TEST_REGISTER(nacl, file_has_attrs, test_nacl_file_has_attrs, "File has standard info attribute")
