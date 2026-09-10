/*
 * test_file.c - Unit tests for file operations
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

static int test_file_create_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_cd", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    ASSERT_NOT_NULL(fh);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/test.txt") != 0);
    ASSERT_OK(nxfs_file_delete(&tv.vol, "/test.txt"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/test.txt") == 0);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_small_read_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_small", TEST_IMG_SIZE));

    const char *data = "Hello, NXFS!";
    size_t len = strlen(data);
    nxfs_file_handle_t *fh = NULL;
    char buf[64];

    ASSERT_OK(nxfs_file_open(&tv.vol, "/small.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_ssize_t written = nxfs_file_write(fh, data, len);
    ASSERT_EQ(written, (nxfs_ssize_t)len);
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/small.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t nread = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(nread, (nxfs_ssize_t)len);
    ASSERT_MEM_EQ(buf, data, len);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_medium_read_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_medium", TEST_IMG_SIZE));

    uint8_t data[1024], buf[1024];
    uint32_t state = 0xDEAD;
    for (int i = 0; i < 1024; i++) {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        data[i] = (uint8_t)(state & 0xFF);
    }

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/medium.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    ASSERT_EQ(nxfs_file_write(fh, data, sizeof(data)), (nxfs_ssize_t)sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/medium.bin", NXFS_O_RDONLY, &fh));
    ASSERT_EQ(nxfs_file_read(fh, buf, sizeof(buf)), (nxfs_ssize_t)sizeof(data));
    ASSERT_MEM_EQ(buf, data, sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_seek(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_seek", TEST_IMG_SIZE));

    const char *data = "ABCDEFGHIJ";
    nxfs_file_handle_t *fh = NULL;
    char buf[4];

    ASSERT_OK(nxfs_file_open(&tv.vol, "/seek.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, data, 10);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/seek.txt", NXFS_O_RDONLY, &fh));
    ASSERT_OK(nxfs_file_seek(fh, 5, 0));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, 1);
    ASSERT_EQ(r, 1);
    ASSERT_EQ(buf[0], 'F');

    ASSERT_OK(nxfs_file_seek(fh, 0, 0));
    r = nxfs_file_read(fh, buf, 1);
    ASSERT_EQ(r, 1);
    ASSERT_EQ(buf[0], 'A');

    ASSERT_OK(nxfs_file_close(fh));
    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_truncate(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_trunc", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    char buf[64];

    ASSERT_OK(nxfs_file_open(&tv.vol, "/trunc.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "Hello World, this will be truncated!", 35);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/trunc.txt", NXFS_O_RDWR, &fh));
    ASSERT_OK(nxfs_file_truncate(fh, 5));
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/trunc.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 5);
    ASSERT_MEM_EQ(buf, "Hello", 5);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_overwrite(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_overw", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    char buf[16];

    ASSERT_OK(nxfs_file_open(&tv.vol, "/overwrite.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "AAAAAAAAAA", 10);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/overwrite.txt", NXFS_O_RDWR, &fh));
    ASSERT_OK(nxfs_file_seek(fh, 5, 0));
    nxfs_file_write(fh, "BBBBB", 5);
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/overwrite.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, 10);
    ASSERT_EQ(r, 10);
    ASSERT_MEM_EQ(buf, "AAAAABBBBB", 10);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_file_large_read_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "f_large", TEST_IMG_SIZE));

    size_t data_size = 8192;
    uint8_t *data = malloc(data_size);
    uint8_t *rbuf = calloc(1, data_size);
    ASSERT_NOT_NULL(data);
    ASSERT_NOT_NULL(rbuf);

    uint32_t state = 0xBEEF;
    for (size_t i = 0; i < data_size; i++) {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        data[i] = (uint8_t)(state & 0xFF);
    }

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/large.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    ASSERT_EQ(nxfs_file_write(fh, data, data_size), (nxfs_ssize_t)data_size);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/large.bin", NXFS_O_RDONLY, &fh));
    ASSERT_EQ(nxfs_file_read(fh, rbuf, data_size), (nxfs_ssize_t)data_size);
    ASSERT_MEM_EQ(rbuf, data, data_size);
    ASSERT_OK(nxfs_file_close(fh));

    free(data);
    free(rbuf);
    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(file, create_delete, test_file_create_delete, "File create and delete")
TEST_REGISTER(file, small_rw, test_file_small_read_write, "Small file read/write")
TEST_REGISTER(file, medium_rw, test_file_medium_read_write, "Medium file read/write (non-resident)")
TEST_REGISTER(file, seek, test_file_seek, "File seek operations")
TEST_REGISTER(file, truncate, test_file_truncate, "File truncate")
TEST_REGISTER(file, overwrite, test_file_overwrite, "File overwrite at offset")
TEST_REGISTER(file, large_rw, test_file_large_read_write, "Large file (8KB) read/write")
