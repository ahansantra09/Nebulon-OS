#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_perf_sequential_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_seqwr", TEST_IMG_SIZE_LARGE));

    size_t total = 256 * 1024;
    uint8_t data[4096];
    memset(data, 0x42, sizeof(data));

    double t0 = test_time_ms();
    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/perf_seq.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    size_t written = 0;
    while (written < total) {
        nxfs_ssize_t w = nxfs_file_write(fh, data, sizeof(data));
        if (w <= 0) break;
        written += (size_t)w;
    }
    ASSERT_OK(nxfs_file_close(fh));
    double elapsed = test_time_ms() - t0;

    LOG_INFO("Sequential write: %zu bytes in %.1f ms (%.1f MB/s)",
             written, elapsed,
             elapsed > 0 ? (double)written / elapsed / 1024.0 : 0);

    ASSERT_EQ(written, total);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_sequential_read(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_seqrd", TEST_IMG_SIZE_LARGE));

    size_t total = 256 * 1024;
    uint8_t data[4096];
    memset(data, 0x42, sizeof(data));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/perf_read.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    size_t written = 0;
    while (written < total) {
        nxfs_ssize_t w = nxfs_file_write(fh, data, sizeof(data));
        if (w <= 0) break;
        written += (size_t)w;
    }
    ASSERT_OK(nxfs_file_close(fh));

    uint8_t buf[4096];
    double t0 = test_time_ms();
    ASSERT_OK(nxfs_file_open(&tv.vol, "/perf_read.bin", NXFS_O_RDONLY, &fh));
    size_t read_total = 0;
    while (read_total < total) {
        nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
        if (r <= 0) break;
        read_total += (size_t)r;
    }
    ASSERT_OK(nxfs_file_close(fh));
    double elapsed = test_time_ms() - t0;

    LOG_INFO("Sequential read: %zu bytes in %.1f ms (%.1f MB/s)",
             read_total, elapsed,
             elapsed > 0 ? (double)read_total / elapsed / 1024.0 : 0);

    ASSERT_EQ(read_total, total);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_random_write(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_rndwr", TEST_IMG_SIZE_LARGE));

    uint8_t data[4096];
    memset(data, 0xBB, sizeof(data));

    double t0 = test_time_ms();
    for (int i = 0; i < 100; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/perf_rnd_%d.bin", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, data, sizeof(data));
        nxfs_file_close(fh);
    }
    double elapsed = test_time_ms() - t0;

    LOG_INFO("Random create+write 100 files: %.1f ms (%.1f ms/file)",
             elapsed, elapsed / 100.0);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_metadata_ops(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_meta", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;

    double t0 = test_time_ms();
    for (int i = 0; i < 100; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/meta_%d.txt", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_close(fh);
        }
        if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            nxfs_file_close(fh);
        }
    }
    double elapsed = test_time_ms() - t0;

    LOG_INFO("Metadata ops (create+open) 100 files: %.1f ms (%.1f ms/op)",
             elapsed, elapsed / 100.0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(perf, seq_write, test_perf_sequential_write, "Sequential write throughput")
TEST_REGISTER_SLOW(perf, seq_read, test_perf_sequential_read, "Sequential read throughput")
TEST_REGISTER_SLOW(perf, random_write, test_perf_random_write, "Random file create+write")
TEST_REGISTER(perf, metadata, test_perf_metadata_ops, "Metadata operation throughput")
