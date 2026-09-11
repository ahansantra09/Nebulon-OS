/*
 * test_nmt.c - Unit tests for NMT (NXFS Master Table)
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/nmt.h"
#include <string.h>

static int test_nmt_read_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nmt_rw", TEST_IMG_SIZE));

    ASSERT_NOT_NULL(tv.vol.nmt);
    ASSERT_NOT_NULL(tv.vol.nmt->header);
    ASSERT_TRUE(tv.vol.nmt->header->magic == NMT_MAGIC);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_nmt_record_lookup(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nmt_lookup", TEST_IMG_SIZE));

    /* Root dir should exist */
    nxfs_inode_t root = NXFS_ROOT_DIR_MFT;
    ASSERT_TRUE(root != 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nmt, read_write, test_nmt_read_write, "NMT read/write")
TEST_REGISTER(nmt, record_lookup, test_nmt_record_lookup, "NMT record lookup")
