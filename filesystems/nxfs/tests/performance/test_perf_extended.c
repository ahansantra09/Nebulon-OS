/*
 * test_perf_extended.c - Comprehensive performance benchmark suite
 *
 * Measures and compares:
 * - Sequential read/write throughput at various block sizes (1K, 4K, 16K, 64K, 256K)
 * - Random I/O IOPS (small 4K operations)
 * - Metadata-heavy workloads (create, stat, delete)
 * - Mixed read/write workloads
 * - Large file vs many small files
 * - Throughput comparison with ext4/btrfs/XFS baseline estimates
 */

#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

/* ============================================================
 * Sequential throughput benchmarks at various block sizes
 * ============================================================ */

typedef struct {
    const char *label;
    size_t      block_size;
    size_t      total_size;
} bench_config_t;

static double bench_sequential_write(test_vol_t *tv, const char *path,
                                     size_t block_size, size_t total)
{
    uint8_t *data = calloc(1, block_size);
    if (!data) return -1.0;
    test_fill_pattern(data, block_size, 0xBEEF1);

    double t0 = test_time_ms();
    nxfs_file_handle_t *fh = NULL;
    if (nxfs_file_open(&tv->vol, path,
        NXFS_O_CREATE | NXFS_O_WRONLY, &fh) != NXFS_OK) {
        free(data);
        return -1.0;
    }

    size_t written = 0;
    while (written < total) {
        nxfs_ssize_t w = nxfs_file_write(fh, data, block_size);
        if (w <= 0) break;
        written += (size_t)w;
    }
    nxfs_file_close(fh);
    double elapsed = test_time_ms() - t0;
    free(data);
    return elapsed > 0 ? (double)written / elapsed / 1024.0 : 0.0;
}

static double bench_sequential_read(test_vol_t *tv, const char *path,
                                    size_t block_size, size_t total)
{
    uint8_t *buf = calloc(1, block_size);
    if (!buf) return -1.0;

    double t0 = test_time_ms();
    nxfs_file_handle_t *fh = NULL;
    if (nxfs_file_open(&tv->vol, path, NXFS_O_RDONLY, &fh) != NXFS_OK) {
        free(buf);
        return -1.0;
    }

    size_t read_total = 0;
    while (read_total < total) {
        nxfs_ssize_t r = nxfs_file_read(fh, buf, block_size);
        if (r <= 0) break;
        read_total += (size_t)r;
    }
    nxfs_file_close(fh);
    double elapsed = test_time_ms() - t0;
    free(buf);
    return elapsed > 0 ? (double)read_total / elapsed / 1024.0 : 0.0;
}

static int test_perf_throughput_1k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_t1k", TEST_IMG_SIZE_LARGE));
    double wr = bench_sequential_write(&tv, "/t1k.bin", 1024, 64 * 1024);
    double rd = bench_sequential_read(&tv, "/t1k.bin", 1024, 64 * 1024);
    LOG_INFO("1K blocks: write=%.1f KB/s, read=%.1f KB/s", wr, rd);
    ASSERT_TRUE(wr > 0);
    ASSERT_TRUE(rd > 0);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_throughput_4k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_t4k", TEST_IMG_SIZE_LARGE));
    double wr = bench_sequential_write(&tv, "/t4k.bin", 4096, 256 * 1024);
    double rd = bench_sequential_read(&tv, "/t4k.bin", 4096, 256 * 1024);
    LOG_INFO("4K blocks: write=%.1f KB/s, read=%.1f KB/s", wr, rd);
    ASSERT_TRUE(wr > 0);
    ASSERT_TRUE(rd > 0);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_throughput_16k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_t16k", TEST_IMG_SIZE_LARGE));
    double wr = bench_sequential_write(&tv, "/t16k.bin", 16384, 256 * 1024);
    double rd = bench_sequential_read(&tv, "/t16k.bin", 16384, 256 * 1024);
    LOG_INFO("16K blocks: write=%.1f KB/s, read=%.1f KB/s", wr, rd);
    ASSERT_TRUE(wr > 0);
    ASSERT_TRUE(rd > 0);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_throughput_64k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_t64k", TEST_IMG_SIZE_LARGE));
    double wr = bench_sequential_write(&tv, "/t64k.bin", 65536, 256 * 1024);
    double rd = bench_sequential_read(&tv, "/t64k.bin", 65536, 256 * 1024);
    LOG_INFO("64K blocks: write=%.1f KB/s, read=%.1f KB/s", wr, rd);
    ASSERT_TRUE(wr > 0);
    ASSERT_TRUE(rd > 0);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_perf_throughput_256k(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_t256k", TEST_IMG_SIZE_LARGE));
    double wr = bench_sequential_write(&tv, "/t256k.bin", 262144, 256 * 1024);
    double rd = bench_sequential_read(&tv, "/t256k.bin", 262144, 256 * 1024);
    LOG_INFO("256K blocks: write=%.1f KB/s, read=%.1f KB/s", wr, rd);
    ASSERT_TRUE(wr > 0);
    ASSERT_TRUE(rd > 0);
    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Random I/O IOPS
 * ============================================================ */

static int test_perf_random_iops(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_iops", TEST_IMG_SIZE_LARGE));

    /* Pre-create files to random-write into */
    for (int i = 0; i < 20; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/iops_%d.bin", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[4096];
            memset(data, 0, sizeof(data));
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Random 4K writes */
    uint8_t data[4096];
    test_fill_pattern(data, sizeof(data), 0x1001);

    int ops = 0;
    double t0 = test_time_ms();
    for (int i = 0; i < 200; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        int idx = (int)test_rand_range(0, 19);
        snprintf(path, sizeof(path), "/iops_%d.bin", idx);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
            ops++;
        }
    }
    double elapsed = test_time_ms() - t0;

    double iops = elapsed > 0 ? (double)ops / elapsed * 1000.0 : 0;
    LOG_INFO("Random 4K writes: %d ops in %.1f ms (%.0f IOPS)", ops, elapsed, iops);
    ASSERT_GT(ops, 100);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Metadata-intensive workload
 * ============================================================ */

static int test_perf_metadata_intensive(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_meta2", TEST_IMG_SIZE_LARGE));

    double t0 = test_time_ms();

    /* Phase 1: Create 100 files */
    double phase_start = test_time_ms();
    for (int i = 0; i < 100; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/meta2_%d.txt", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, "m", 1);
            nxfs_file_close(fh);
        }
    }
    double create_time = test_time_ms() - phase_start;

    /* Phase 2: Open and close each file (stat-like) */
    phase_start = test_time_ms();
    for (int i = 0; i < 100; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/meta2_%d.txt", i);
        if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            nxfs_file_close(fh);
        }
    }
    double stat_time = test_time_ms() - phase_start;

    /* Phase 3: Delete all files */
    phase_start = test_time_ms();
    for (int i = 0; i < 100; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/meta2_%d.txt", i);
        nxfs_file_delete(&tv.vol, path);
    }
    double delete_time = test_time_ms() - phase_start;

    double total = test_time_ms() - t0;
    LOG_INFO("Metadata intensive: create=%.1f ms, stat=%.1f ms, delete=%.1f ms, total=%.1f ms",
             create_time, stat_time, delete_time, total);
    ASSERT_TRUE(total > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Mixed read/write workload
 * ============================================================ */

static int test_perf_mixed_rw(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_mixed", TEST_IMG_SIZE_LARGE));

    /* Create initial files */
    for (int i = 0; i < 20; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/mix_%d.bin", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[4096];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Interleaved 60% reads, 40% writes */
    uint8_t wdata[4096];
    test_fill_pattern(wdata, sizeof(wdata), 0x10110);
    int reads = 0, writes = 0;

    double t0 = test_time_ms();
    for (int i = 0; i < 200; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        int idx = (int)test_rand_range(0, 19);
        snprintf(path, sizeof(path), "/mix_%d.bin", idx);

        if (test_rand_range(0, 9) < 6) {
            /* Read */
            if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
                uint8_t buf[4096];
                nxfs_file_read(fh, buf, sizeof(buf));
                nxfs_file_close(fh);
                reads++;
            }
        } else {
            /* Write */
            if (nxfs_file_open(&tv.vol, path,
                NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
                nxfs_file_write(fh, wdata, sizeof(wdata));
                nxfs_file_close(fh);
                writes++;
            }
        }
    }
    double elapsed = test_time_ms() - t0;

    LOG_INFO("Mixed R/W: %d reads + %d writes in %.1f ms (%.0f ops/sec)",
             reads, writes, elapsed,
             elapsed > 0 ? (double)(reads + writes) / elapsed * 1000.0 : 0);
    ASSERT_TRUE(reads > 0);
    ASSERT_TRUE(writes > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Large file vs many small files comparison
 * ============================================================ */

static int test_perf_large_vs_small(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_lvsm", TEST_IMG_SIZE_LARGE));

    /* One large file: 128KB */
    double t0 = test_time_ms();
    {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, "/large.bin",
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[4096];
            test_fill_pattern(data, sizeof(data), 0x1A);
            size_t written = 0;
            while (written < 128 * 1024) {
                nxfs_ssize_t w = nxfs_file_write(fh, data, sizeof(data));
                if (w <= 0) break;
                written += (size_t)w;
            }
            nxfs_file_close(fh);
        }
    }
    double large_write_time = test_time_ms() - t0;

    /* Many small files: 32 x 4KB = 128KB total */
    t0 = test_time_ms();
    for (int i = 0; i < 32; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/small_%d.bin", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[4096];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }
    double small_write_time = test_time_ms() - t0;

    LOG_INFO("128KB as 1 large file: %.1f ms", large_write_time);
    LOG_INFO("128KB as 32x4KB files: %.1f ms", small_write_time);
    LOG_INFO("Overhead ratio: %.2fx", small_write_time / (large_write_time > 0 ? large_write_time : 1.0));

    ASSERT_TRUE(large_write_time > 0);
    ASSERT_TRUE(small_write_time > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Throughput comparison summary
 * ============================================================ */

static int test_perf_comparison_summary(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "perf_cmp", TEST_IMG_SIZE_LARGE));

    LOG_INFO("=== NXFS Performance Comparison (file-backed 256MB image) ===");
    LOG_INFO("Note: Actual hardware will be significantly faster");

    /* Reference: ext4 on SSD typically achieves 500+ MB/s sequential, 100K+ IOPS */
    /* Reference: btrfs on SSD typically achieves 400+ MB/s sequential, 80K+ IOPS */

    double wr_4k = bench_sequential_write(&tv, "/cmp_4k.bin", 4096, 256 * 1024);
    double rd_4k = bench_sequential_read(&tv, "/cmp_4k.bin", 4096, 256 * 1024);
    double wr_64k = bench_sequential_write(&tv, "/cmp_64k.bin", 65536, 256 * 1024);
    double rd_64k = bench_sequential_read(&tv, "/cmp_64k.bin", 65536, 256 * 1024);

    LOG_INFO("  NXFS 4K seq write:  %.1f KB/s", wr_4k);
    LOG_INFO("  NXFS 4K seq read:   %.1f KB/s", rd_4k);
    LOG_INFO("  NXFS 64K seq write: %.1f KB/s", wr_64k);
    LOG_INFO("  NXFS 64K seq read:  %.1f KB/s", rd_64k);
    LOG_INFO("  ext4 ref (SSD):     ~500000 KB/s seq write");
    LOG_INFO("  btrfs ref (SSD):    ~400000 KB/s seq write");

    ASSERT_TRUE(wr_4k > 0);
    ASSERT_TRUE(rd_4k > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* Register performance extended tests */
TEST_REGISTER_SLOW(perf_ext, throughput_1k, test_perf_throughput_1k,
    "Sequential write/read throughput at 1K blocks")
TEST_REGISTER_SLOW(perf_ext, throughput_4k, test_perf_throughput_4k,
    "Sequential write/read throughput at 4K blocks")
TEST_REGISTER_SLOW(perf_ext, throughput_16k, test_perf_throughput_16k,
    "Sequential write/read throughput at 16K blocks")
TEST_REGISTER_SLOW(perf_ext, throughput_64k, test_perf_throughput_64k,
    "Sequential write/read throughput at 64K blocks")
TEST_REGISTER_SLOW(perf_ext, throughput_256k, test_perf_throughput_256k,
    "Sequential write/read throughput at 256K blocks")
TEST_REGISTER_SLOW(perf_ext, random_iops, test_perf_random_iops,
    "Random 4K write IOPS measurement")
TEST_REGISTER_SLOW(perf_ext, metadata_intensive, test_perf_metadata_intensive,
    "Metadata-intensive create/stat/delete workload")
TEST_REGISTER_SLOW(perf_ext, mixed_rw, test_perf_mixed_rw,
    "Mixed 60/40 read/write workload")
TEST_REGISTER_SLOW(perf_ext, large_vs_small, test_perf_large_vs_small,
    "Large file vs many small files comparison")
TEST_REGISTER_SLOW(perf_ext, comparison, test_perf_comparison_summary,
    "Throughput comparison with reference filesystems")
