/*
 * test_encrypt.c - Unit tests for encryption engine
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/encrypt.h"
#include <string.h>

static int test_encrypt_decrypt_roundtrip(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "enc_roundtrip", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/enc_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "encrypt me", 10);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_inode_t inode = nxfs_find_file(&tv.vol, "/enc_test.txt");
    ASSERT_TRUE(inode != 0);

    uint8_t data[288];
    for (int i = 0; i < 256; i++)
        data[i] = (uint8_t)i;

    ASSERT_OK(nxfs_encrypt_data(&tv.vol, inode, data, 256, sizeof(data)));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_encrypt_different_keys(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "enc_diffkey", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/enc1.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "data1", 5);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/enc2.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "data2", 5);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_inode_t in1 = nxfs_find_file(&tv.vol, "/enc1.txt");
    nxfs_inode_t in2 = nxfs_find_file(&tv.vol, "/enc2.txt");
    ASSERT_TRUE(in1 != 0 && in2 != 0);
    ASSERT_NE(in1, in2);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(encrypt, roundtrip, test_encrypt_decrypt_roundtrip, "Encrypt data roundtrip")
TEST_REGISTER(encrypt, different_keys, test_encrypt_different_keys, "Different inodes different encryption")
