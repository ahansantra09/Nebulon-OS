#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

static void fill_pseudo_random(uint8_t *buf, size_t size, uint32_t seed)
{
    uint32_t state = seed;
    for (size_t i = 0; i < size; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        buf[i] = (uint8_t)(state & 0xFF);
    }
}

static int test_data_integrity_4k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_integ4k", TEST_IMG_SIZE));

    uint8_t data[4096], buf[4096];
    fill_pseudo_random(data, sizeof(data), 0x12345678);

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/integ4k.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    ASSERT_EQ(nxfs_file_write(fh, data, sizeof(data)), (nxfs_ssize_t)sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/integ4k.bin", NXFS_O_RDONLY, &fh));
    ASSERT_EQ(nxfs_file_read(fh, buf, sizeof(buf)), (nxfs_ssize_t)sizeof(data));
    ASSERT_MEM_EQ(buf, data, sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_data_integrity_128k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_integ128k", TEST_IMG_SIZE));

    size_t sz = 128 * 1024;
    uint8_t *data = malloc(sz);
    uint8_t *buf = calloc(1, sz);
    ASSERT_NOT_NULL(data);
    ASSERT_NOT_NULL(buf);
    fill_pseudo_random(data, sz, 0xFEEDFACE);

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/integ128k.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    size_t written = 0;
    while (written < sz) {
        size_t chunk = sz - written;
        if (chunk > 4096) chunk = 4096;
        nxfs_ssize_t w = nxfs_file_write(fh, data + written, chunk);
        ASSERT_GT(w, 0);
        written += (size_t)w;
    }
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/integ128k.bin", NXFS_O_RDONLY, &fh));
    size_t read_total = 0;
    while (read_total < sz) {
        size_t chunk = sz - read_total;
        if (chunk > 4096) chunk = 4096;
        nxfs_ssize_t r = nxfs_file_read(fh, buf + read_total, chunk);
        ASSERT_GT(r, 0);
        read_total += (size_t)r;
    }
    ASSERT_EQ(read_total, sz);
    ASSERT_MEM_EQ(buf, data, sz);
    ASSERT_OK(nxfs_file_close(fh));

    free(data);
    free(buf);
    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, data_integrity_4k, test_data_integrity_4k, "Data integrity 4KB")
TEST_REGISTER(integration, data_integrity_128k, test_data_integrity_128k, "Data integrity 128KB")
