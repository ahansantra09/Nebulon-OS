/*
 * test_lock.c - Unit tests for file lock table
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/lock.h"
#include <string.h>

static int test_lock_acquire_release(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "lock_ar", TEST_IMG_SIZE));

    nxfs_inode_t inode = NXFS_ROOT_DIR_MFT;
    ASSERT_OK(nxfs_lock_acquire(tv.vol.lock_table, inode, 0, 100,
              NXFS_LOCK_SHARED, 1));
    ASSERT_OK(nxfs_lock_release(tv.vol.lock_table, inode, 0, 100, 1));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_lock_shared_conflict(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "lock_shconf", TEST_IMG_SIZE));

    nxfs_inode_t inode = NXFS_ROOT_DIR_MFT;
    ASSERT_OK(nxfs_lock_acquire(tv.vol.lock_table, inode, 0, 100,
              NXFS_LOCK_SHARED, 1));

    /* Another shared lock should succeed */
    ASSERT_OK(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED));

    /* Exclusive should conflict */
    ASSERT_NE(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_EXCLUSIVE), NXFS_OK);

    ASSERT_OK(nxfs_lock_release(tv.vol.lock_table, inode, 0, 100, 1));
    test_vol_cleanup(&tv);
    return 0;
}

static int test_lock_exclusive_blocks(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "lock_excl", TEST_IMG_SIZE));

    nxfs_inode_t inode = NXFS_ROOT_DIR_MFT;
    ASSERT_OK(nxfs_lock_acquire(tv.vol.lock_table, inode, 0, 100,
              NXFS_LOCK_EXCLUSIVE, 1));

    /* Shared should conflict */
    ASSERT_NE(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED), NXFS_OK);

    /* Exclusive should also conflict */
    ASSERT_NE(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_EXCLUSIVE), NXFS_OK);

    ASSERT_OK(nxfs_lock_release(tv.vol.lock_table, inode, 0, 100, 1));

    /* After release, both should work */
    ASSERT_OK(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED));
    ASSERT_OK(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_EXCLUSIVE));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(lock, acquire_release, test_lock_acquire_release, "Lock acquire and release")
TEST_REGISTER(lock, shared_conflict, test_lock_shared_conflict, "Shared lock conflict detection")
TEST_REGISTER(lock, exclusive_blocks, test_lock_exclusive_blocks, "Exclusive lock blocks others")
