#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/security.h"
#include "nxfs/lock.h"
#include <string.h>
#include <stdlib.h>

static int test_security_descriptor_operations(void)
{
    nxfs_security_handle_t sec;
    ASSERT_OK(nxfs_security_create(&sec, 1000, 1000));

    uint8_t buf[4096];
    uint32_t size = sizeof(buf);
    ASSERT_OK(nxfs_security_serialize(&sec, buf, &size));
    ASSERT_GT(size, 0u);

    nxfs_bool_t allowed = NXFS_FALSE;
    ASSERT_OK(nxfs_security_check_access(&sec, 1000, 0x1F, &allowed));
    ASSERT_TRUE(allowed == NXFS_TRUE);

    nxfs_security_close(&sec);
    return 0;
}

static int test_security_lock_contention(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "sec_lock", TEST_IMG_SIZE));

    nxfs_inode_t inode = NXFS_ROOT_DIR_MFT;
    ASSERT_OK(nxfs_lock_acquire(tv.vol.lock_table, inode, 0, 100,
              NXFS_LOCK_EXCLUSIVE, 1));

    ASSERT_NE(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED), NXFS_OK);

    ASSERT_OK(nxfs_lock_release(tv.vol.lock_table, inode, 0, 100, 1));

    ASSERT_OK(nxfs_lock_check(tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_security_large_data(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "sec_large", TEST_IMG_SIZE));

    size_t data_size = 32 * 1024;
    uint8_t *data = malloc(data_size);
    uint8_t *buf = calloc(1, data_size);
    ASSERT_NOT_NULL(data);
    ASSERT_NOT_NULL(buf);

    uint32_t state = 0xCAFEBABE;
    for (size_t i = 0; i < data_size; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        data[i] = (uint8_t)(state & 0xFF);
    }

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/sec_large.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    size_t written = 0;
    while (written < data_size) {
        size_t chunk = data_size - written;
        if (chunk > 4096) chunk = 4096;
        nxfs_ssize_t w = nxfs_file_write(fh, data + written, chunk);
        if (w <= 0) break;
        written += (size_t)w;
    }
    nxfs_file_close(fh);

    ASSERT_OK(nxfs_file_open(&tv.vol, "/sec_large.bin", NXFS_O_RDONLY, &fh));
    size_t read_total = 0;
    while (read_total < data_size) {
        size_t chunk = data_size - read_total;
        if (chunk > 4096) chunk = 4096;
        nxfs_ssize_t r = nxfs_file_read(fh, buf + read_total, chunk);
        if (r <= 0) break;
        read_total += (size_t)r;
    }
    nxfs_file_close(fh);

    ASSERT_EQ(read_total, data_size);
    ASSERT_MEM_EQ(buf, data, data_size);

    free(data);
    free(buf);
    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(security, descriptor_ops, test_security_descriptor_operations, "Security descriptor create/serialize/check")
TEST_REGISTER(security, lock_contention, test_security_lock_contention, "Lock contention detection")
TEST_REGISTER_SLOW(security, large_data, test_security_large_data, "32KB data integrity test")
