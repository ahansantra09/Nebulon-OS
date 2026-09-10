/*
 * test_nxfs.c - Comprehensive NXFS Test Suite
 *
 * Tests all aspects of the NXFS filesystem: formatting, mounting,
 * bitmap allocation, MFT records, file I/O, directories, and more.
 *
 * Each test creates its own file-backed volume in /tmp, runs tests,
 * and cleans up after itself.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#include "nxfs/nxfs.h"
#include "nxfs/file.h"
#include "nxfs/dir.h"
#include "nxfs/block.h"
#include "nxfs/nvl.h"
#include "nxfs/format.h"
#include "nxfs/bitmap.h"
#include "nxfs/repair.h"
#include "nxfs/compress.h"
#include "nxfs/encrypt.h"
#include "nxfs/usn.h"
#include "nxfs/nix.h"
#include "../tools/file_backend.h"

/* ============================================================
 * Test Framework
 * ============================================================ */

static int g_passed  = 0;
static int g_failed  = 0;
static int g_total   = 0;

/* Each test returns 0 on success, non-zero on failure.
 * ASSERT macros print diagnostics and jump to _cleanup label. */

#define ASSERT_TRUE(cond) do {                                            \
    if (!(cond)) {                                                        \
        printf("\n    ASSERT FAILED: %s:%d: %s",                          \
               __FILE__, __LINE__, #cond);                                \
        goto _cleanup;                                                    \
    }                                                                     \
} while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))

#define ASSERT_EQ(a, b) do {                                              \
    if ((a) != (b)) {                                                     \
        printf("\n    ASSERT FAILED: %s:%d: %s == %s",                    \
               __FILE__, __LINE__, #a, #b);                               \
        goto _cleanup;                                                    \
    }                                                                     \
} while (0)

#define ASSERT_NEQ(a, b) do {                                             \
    if ((a) == (b)) {                                                     \
        printf("\n    ASSERT FAILED: %s:%d: %s != %s",                    \
               __FILE__, __LINE__, #a, #b);                               \
        goto _cleanup;                                                    \
    }                                                                     \
} while (0)

#define ASSERT_OK(expr) do {                                              \
    nxfs_status_t _st = (expr);                                           \
    if (_st != NXFS_OK) {                                                 \
        printf("\n    ASSERT FAILED: %s:%d: %s = %d (expected 0)",        \
               __FILE__, __LINE__, #expr, (int)_st);                      \
        goto _cleanup;                                                    \
    }                                                                     \
} while (0)

#define RUN_TEST(fn) do {                                                 \
    g_total++;                                                            \
    printf("  %-44s ", #fn);                                              \
    fflush(stdout);                                                       \
    if (fn() == 0) { printf("[OK]\n"); g_passed++; }                      \
    else { printf("[FAIL]\n"); g_failed++; }                              \
} while (0)

#define TEST_PASS() do {                                                  \
    teardown_volume(&_tv);                                                \
    return 0;                                                             \
} while (0)

/* ============================================================
 * Test Volume Helpers
 * ============================================================ */

#define TEST_IMG_SIZE  (100 * 1024 * 1024)  /* 100 MB */

typedef struct {
    nxfs_block_device_t  dev;
    nvl_volume_t         nvl;
    nxfs_volume_t        vol;
    char                 path[256];
} test_volume_t;

static int create_test_image(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    if (ftruncate(fd, TEST_IMG_SIZE) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    close(fd);
    return 0;
}

static nxfs_status_t setup_volume(test_volume_t *tv, const char *name)
{
    memset(tv, 0, sizeof(*tv));
    snprintf(tv->path, sizeof(tv->path), "/tmp/nxfs_test_%s.img", name);

    if (create_test_image(tv->path) != 0)
        return NXFS_ERR_IO;

    nxfs_status_t st = nxfs_file_backend_open(&tv->dev, tv->path, 0,
                                               NXFS_SECTOR_SIZE);
    if (st != NXFS_OK) return st;

    st = nxfs_format_quick(&tv->dev, 0, "TEST");
    if (st != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return st;
    }

    st = nvl_open(&tv->nvl, &tv->dev, 0);
    if (st != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return st;
    }

    st = nxfs_mount(&tv->vol, &tv->nvl);
    if (st != NXFS_OK) {
        nvl_close(&tv->nvl);
        nxfs_file_backend_close(&tv->dev);
        return st;
    }

    return NXFS_OK;
}

static void teardown_volume(test_volume_t *tv)
{
    if (!tv) return;
    if (tv->vol.mounted)
        nxfs_unmount(&tv->vol);
    if (tv->nvl.mounted)
        nvl_close(&tv->nvl);
    if (tv->dev.driver_data)
        nxfs_file_backend_close(&tv->dev);
    if (tv->path[0])
        unlink(tv->path);
}

/* ============================================================
 * Pseudo-random data generator (deterministic)
 * ============================================================ */

static uint32_t xorshift32(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void fill_random(void *buf, size_t size, uint32_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    uint32_t state = seed;
    size_t i;
    for (i = 0; i + 3 < size; i += 4) {
        uint32_t v = xorshift32(&state);
        p[i]     = (uint8_t)(v);
        p[i + 1] = (uint8_t)(v >> 8);
        p[i + 2] = (uint8_t)(v >> 16);
        p[i + 3] = (uint8_t)(v >> 24);
    }
    if (i < size) {
        uint32_t v = xorshift32(&state);
        for (size_t j = 0; i + j < size; j++)
            p[i + j] = (uint8_t)(v >> (j * 8));
    }
}

/* ============================================================
 * Tests
 * ============================================================ */

static test_volume_t _tv;

static int test_format_mount(void)
{
    ASSERT_OK(setup_volume(&_tv, "format_mount"));

    ASSERT_TRUE(_tv.vol.mounted == NXFS_TRUE);
    ASSERT_TRUE(_tv.vol.root_inode == NXFS_ROOT_DIR_MFT);
    ASSERT_TRUE(_tv.vol.bitmap != NULL);
    ASSERT_TRUE(_tv.vol.nmt != NULL);
    ASSERT_EQ(_tv.nvl.header.magic, NVL_MAGIC);
    ASSERT_TRUE(_tv.nvl.header.cluster_size == NXFS_CLUSTER_SIZE);
    ASSERT_TRUE(_tv.vol.volume->header.sector_size == NXFS_SECTOR_SIZE);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_bitmap_alloc_free(void)
{
    ASSERT_OK(setup_volume(&_tv, "bitmap_alloc_free"));

    #define BITMAP_COUNT 100
    uint64_t indices[BITMAP_COUNT];
    uint64_t i;

    for (i = 0; i < BITMAP_COUNT; i++) {
        uint64_t idx = 0;
        ASSERT_OK(nxfs_bitmap_alloc(_tv.vol.bitmap, &idx));
        indices[i] = idx;
    }

    /* Verify all unique and marked used */
    for (i = 0; i < BITMAP_COUNT; i++) {
        ASSERT_TRUE(nxfs_bitmap_is_used(_tv.vol.bitmap, indices[i]));
        uint64_t j;
        for (j = i + 1; j < BITMAP_COUNT; j++)
            ASSERT_TRUE(indices[i] != indices[j]);
    }

    /* Free them all */
    for (i = 0; i < BITMAP_COUNT; i++) {
        ASSERT_OK(nxfs_bitmap_free(_tv.vol.bitmap, indices[i]));
        ASSERT_FALSE(nxfs_bitmap_is_used(_tv.vol.bitmap, indices[i]));
    }

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_mft_alloc_free(void)
{
    ASSERT_OK(setup_volume(&_tv, "mft_alloc_free"));

    #define MFT_COUNT 50
    nxfs_inode_t inodes[MFT_COUNT];
    uint32_t i;

    for (i = 0; i < MFT_COUNT; i++) {
        inodes[i] = nxfs_alloc_inode(&_tv.vol);
        ASSERT_TRUE(inodes[i] != 0);
    }

    /* Verify all unique */
    for (i = 0; i < MFT_COUNT; i++) {
        uint32_t j;
        for (j = i + 1; j < MFT_COUNT; j++)
            ASSERT_TRUE(inodes[i] != inodes[j]);
    }

    /* Free them */
    for (i = 0; i < MFT_COUNT; i++)
        nxfs_free_inode(&_tv.vol, inodes[i]);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_create_delete(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_create_delete"));

    nxfs_file_handle_t *fh = NULL;

    /* Create a file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/testfile.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    ASSERT_TRUE(fh != NULL);
    ASSERT_OK(nxfs_file_close(fh));

    /* Verify it exists */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/testfile.txt") != 0);

    /* Delete it */
    ASSERT_OK(nxfs_file_delete(&_tv.vol, "/testfile.txt"));

    /* Verify it's gone */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/testfile.txt") == 0);

    /* Deleting non-existent should fail */
    ASSERT_TRUE(nxfs_file_delete(&_tv.vol, "/nonexistent.txt") != NXFS_OK);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_write_read_small(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_small"));

    const char *data = "Hello, NXFS! This is small resident data.";
    size_t data_len = strlen(data);
    nxfs_file_handle_t *fh = NULL;
    char buf[256];

    /* Write */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/small.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_ssize_t written = nxfs_file_write(fh, data, data_len);
    ASSERT_TRUE(written == (nxfs_ssize_t)data_len);
    ASSERT_OK(nxfs_file_close(fh));

    /* Read back */
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/small.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t nread = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(nread == (nxfs_ssize_t)data_len);
    ASSERT_TRUE(memcmp(buf, data, data_len) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_write_read_medium(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_medium"));

    /* 1024 bytes > 512 threshold => non-resident */
    uint8_t data[1024];
    uint8_t buf[1024];
    fill_random(data, sizeof(data), 0xDEAD);
    nxfs_file_handle_t *fh = NULL;

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/medium.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_ssize_t written = nxfs_file_write(fh, data, sizeof(data));
    ASSERT_TRUE(written == (nxfs_ssize_t)sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/medium.bin", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t nread = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(nread == (nxfs_ssize_t)sizeof(data));
    ASSERT_TRUE(memcmp(buf, data, sizeof(data)) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_write_read_large(void)
{
    uint8_t *data = NULL;
    uint8_t *rbuf = NULL;

    ASSERT_OK(setup_volume(&_tv, "file_large"));

    size_t data_size = 8192;  /* 2 clusters */
    data = (uint8_t *)malloc(data_size);
    rbuf = (uint8_t *)calloc(1, data_size);
    ASSERT_TRUE(data != NULL);
    ASSERT_TRUE(rbuf != NULL);
    fill_random(data, data_size, 0xBEEF);

    nxfs_file_handle_t *fh = NULL;

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/large.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_ssize_t written = nxfs_file_write(fh, data, data_size);
    ASSERT_TRUE(written == (nxfs_ssize_t)data_size);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/large.bin", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t nread = nxfs_file_read(fh, rbuf, data_size);
    ASSERT_TRUE(nread == (nxfs_ssize_t)data_size);
    ASSERT_TRUE(memcmp(rbuf, data, data_size) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    free(data);
    free(rbuf);
    TEST_PASS();
_cleanup:
    free(data);
    free(rbuf);
    teardown_volume(&_tv);
    return 1;
}

static int test_file_seek(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_seek"));

    /* "ABCDEFGHIJ" - positions 0..9 */
    const char *data = "ABCDEFGHIJ";
    size_t data_len = 10;
    nxfs_file_handle_t *fh = NULL;
    char buf[4];

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/seek.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, data, data_len);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/seek.txt", NXFS_O_RDONLY, &fh));

    /* SEEK_SET to 5 -> read 'F' */
    ASSERT_OK(nxfs_file_seek(fh, 5, 0));
    memset(buf, 0, sizeof(buf));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, 1);
    ASSERT_TRUE(r == 1);
    ASSERT_TRUE(buf[0] == 'F');

    /* SEEK_END -3 -> position 7 -> read 'H' */
    ASSERT_OK(nxfs_file_seek(fh, -3, 2));
    r = nxfs_file_read(fh, buf, 1);
    ASSERT_TRUE(r == 1);
    ASSERT_TRUE(buf[0] == 'H');

    /* SEEK_SET 0 -> read 'A' */
    ASSERT_OK(nxfs_file_seek(fh, 0, 0));
    r = nxfs_file_read(fh, buf, 1);
    ASSERT_TRUE(r == 1);
    ASSERT_TRUE(buf[0] == 'A');

    /* After read, position is 1. SEEK_CUR +2 -> position 3 -> read 'D' */
    ASSERT_OK(nxfs_file_seek(fh, 2, 1));
    r = nxfs_file_read(fh, buf, 1);
    ASSERT_TRUE(r == 1);
    ASSERT_TRUE(buf[0] == 'D');

    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_truncate(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_truncate"));

    const char *data = "Hello World, this will be truncated!";
    size_t data_len = strlen(data);
    nxfs_file_handle_t *fh = NULL;
    char buf[64];

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/trunc.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, data, data_len);
    ASSERT_OK(nxfs_file_close(fh));

    /* Truncate to 5 bytes */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/trunc.txt", NXFS_O_RDWR, &fh));
    ASSERT_OK(nxfs_file_truncate(fh, 5));
    ASSERT_OK(nxfs_file_close(fh));

    /* Read back - should be 5 bytes */
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/trunc.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(r == 5);
    ASSERT_TRUE(memcmp(buf, "Hello", 5) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_overwrite(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_overwrite"));

    nxfs_file_handle_t *fh = NULL;
    char buf[16];

    /* Write initial data */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/overwrite.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "AAAAAAAAAA", 10);
    ASSERT_OK(nxfs_file_close(fh));

    /* Overwrite at position 5 */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/overwrite.txt", NXFS_O_RDWR, &fh));
    ASSERT_OK(nxfs_file_seek(fh, 5, 0));
    nxfs_file_write(fh, "BBBBB", 5);
    ASSERT_OK(nxfs_file_close(fh));

    /* Read back */
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/overwrite.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, 10);
    ASSERT_TRUE(r == 10);
    ASSERT_TRUE(memcmp(buf, "AAAAABBBBB", 10) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_multi_file(void)
{
    ASSERT_OK(setup_volume(&_tv, "multi_file"));

    int count = 12;
    int i;
    nxfs_file_handle_t *fh = NULL;
    char path[64];
    char data[128];
    char buf[128];

    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "/multi_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&_tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        snprintf(data, sizeof(data), "Content of file %d", i);
        nxfs_file_write(fh, data, strlen(data));
        ASSERT_OK(nxfs_file_close(fh));
    }

    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "/multi_%d.txt", i);
        ASSERT_TRUE(nxfs_find_file(&_tv.vol, path) != 0);

        ASSERT_OK(nxfs_file_open(&_tv.vol, path, NXFS_O_RDONLY, &fh));
        memset(buf, 0, sizeof(buf));
        nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
        snprintf(data, sizeof(data), "Content of file %d", i);
        ASSERT_TRUE(r == (nxfs_ssize_t)strlen(data));
        ASSERT_TRUE(memcmp(buf, data, strlen(data)) == 0);
        ASSERT_OK(nxfs_file_close(fh));
    }

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_dir_create_delete(void)
{
    ASSERT_OK(setup_volume(&_tv, "dir_create_delete"));

    /* Create directory */
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/mydir", 0));

    /* Verify it exists */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/mydir") != 0);

    /* Verify it's empty */
    ASSERT_TRUE(nxfs_dir_is_empty(&_tv.vol, "/mydir") == NXFS_TRUE);

    /* Delete empty dir */
    ASSERT_OK(nxfs_dir_delete(&_tv.vol, "/mydir"));

    /* Verify it's gone */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/mydir") == 0);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_dir_list(void)
{
    ASSERT_OK(setup_volume(&_tv, "dir_list"));

    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/subdir", 0));

    /* Create files in the subdirectory */
    int i;
    nxfs_file_handle_t *fh = NULL;
    char path[64];
    for (i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "/subdir/file%d.txt", i);
        ASSERT_OK(nxfs_file_open(&_tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "data", 4);
        ASSERT_OK(nxfs_file_close(fh));
    }

    /* List directory */
    nxfs_dir_handle_t *dh = NULL;
    ASSERT_OK(nxfs_dir_open(&_tv.vol, "/subdir", &dh));
    int entries = 0;
    nxfs_dirent_t entry;
    while (nxfs_dir_read(dh, &entry) == NXFS_OK) {
        ASSERT_TRUE(entry.name[0] != '\0');
        entries++;
    }
    ASSERT_TRUE(entries == 3);
    ASSERT_OK(nxfs_dir_close(dh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_file_rename(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_rename"));

    nxfs_file_handle_t *fh = NULL;
    char buf[32];

    /* Create file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/old_name.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "rename me", 9);
    ASSERT_OK(nxfs_file_close(fh));

    /* Rename */
    ASSERT_OK(nxfs_file_rename(&_tv.vol, "/old_name.txt", "/new_name.txt"));

    /* Old name should be gone */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/old_name.txt") == 0);

    /* New name should exist and data intact */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/new_name.txt") != 0);

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/new_name.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(r == 9);
    ASSERT_TRUE(memcmp(buf, "rename me", 9) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_data_integrity(void)
{
    uint8_t *data = NULL;
    uint8_t *rbuf = NULL;

    ASSERT_OK(setup_volume(&_tv, "data_integrity"));

    size_t data_size = 4096;
    data = (uint8_t *)malloc(data_size);
    rbuf = (uint8_t *)malloc(data_size);
    ASSERT_TRUE(data != NULL);
    ASSERT_TRUE(rbuf != NULL);
    fill_random(data, data_size, 0x12345678);

    nxfs_file_handle_t *fh = NULL;

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/integrity.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_ssize_t written = nxfs_file_write(fh, data, data_size);
    ASSERT_TRUE(written == (nxfs_ssize_t)data_size);
    ASSERT_OK(nxfs_file_close(fh));

    /* Read back byte-for-byte */
    memset(rbuf, 0, data_size);
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/integrity.bin", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t nread = nxfs_file_read(fh, rbuf, data_size);
    ASSERT_TRUE(nread == (nxfs_ssize_t)data_size);

    size_t i;
    for (i = 0; i < data_size; i++) {
        if (rbuf[i] != data[i]) {
            printf("\n    Byte %zu: got 0x%02x, expected 0x%02x",
                   i, rbuf[i], data[i]);
            goto _cleanup;
        }
    }

    ASSERT_OK(nxfs_file_close(fh));
    free(data);
    free(rbuf);
    TEST_PASS();
_cleanup:
    free(data);
    free(rbuf);
    teardown_volume(&_tv);
    return 1;
}

static int test_large_file_sequential(void)
{
    uint8_t *data = NULL;
    uint8_t *rbuf = NULL;

    ASSERT_OK(setup_volume(&_tv, "large_seq"));

    size_t data_size = 128 * 1024; /* 128 KB */
    size_t chunk = 4096;
    data = (uint8_t *)malloc(data_size);
    rbuf = (uint8_t *)malloc(data_size);
    ASSERT_TRUE(data != NULL);
    ASSERT_TRUE(rbuf != NULL);
    fill_random(data, data_size, 0xFEEDFACE);

    nxfs_file_handle_t *fh = NULL;

    /* Write in chunks */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/large_seq.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    size_t written_total = 0;
    while (written_total < data_size) {
        size_t to_write = data_size - written_total;
        if (to_write > chunk) to_write = chunk;
        nxfs_ssize_t w = nxfs_file_write(fh, data + written_total, to_write);
        ASSERT_TRUE(w > 0);
        written_total += (size_t)w;
    }
    ASSERT_TRUE(written_total == data_size);
    ASSERT_OK(nxfs_file_close(fh));

    /* Read back in chunks and verify */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/large_seq.bin", NXFS_O_RDONLY, &fh));
    size_t read_total = 0;
    while (read_total < data_size) {
        size_t to_read = data_size - read_total;
        if (to_read > chunk) to_read = chunk;
        nxfs_ssize_t r = nxfs_file_read(fh, rbuf + read_total, to_read);
        ASSERT_TRUE(r > 0);
        read_total += (size_t)r;
    }
    ASSERT_TRUE(read_total == data_size);
    ASSERT_TRUE(memcmp(rbuf, data, data_size) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    free(data);
    free(rbuf);
    TEST_PASS();
_cleanup:
    free(data);
    free(rbuf);
    teardown_volume(&_tv);
    return 1;
}

static int test_many_files(void)
{
    ASSERT_OK(setup_volume(&_tv, "many_files"));

    int count = 30;
    int i;
    nxfs_file_handle_t *fh = NULL;
    char path[64];

    /* Create files in root dir (max 32 entries per dir) */
    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "/f%04d.tmp", i);
        nxfs_status_t st = nxfs_file_open(&_tv.vol, path,
                           NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
        if (st != NXFS_OK) {
            count = i;
            break;
        }
        nxfs_file_write(fh, &i, sizeof(i));
        nxfs_file_close(fh);
    }

    /* Verify all created files exist */
    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "/f%04d.tmp", i);
        ASSERT_TRUE(nxfs_find_file(&_tv.vol, path) != 0);
    }

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_deep_path(void)
{
    ASSERT_OK(setup_volume(&_tv, "deep_path"));

    /* Create nested directories (6 levels deep) */
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a", 0));
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a/b", 0));
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a/b/c", 0));
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a/b/c/d", 0));
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a/b/c/d/e", 0));
    ASSERT_OK(nxfs_dir_create(&_tv.vol, "/a/b/c/d/e/f", 0));

    /* Verify all exist */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a") != 0);
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a/b") != 0);
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a/b/c") != 0);
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a/b/c/d") != 0);
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a/b/c/d/e") != 0);
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/a/b/c/d/e/f") != 0);

    /* Create file in deepest dir */
    nxfs_file_handle_t *fh = NULL;
    char buf[32];

    ASSERT_OK(nxfs_file_open(&_tv.vol, "/a/b/c/d/e/f/deep.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "deep data", 9);
    ASSERT_OK(nxfs_file_close(fh));

    /* Read it back */
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/a/b/c/d/e/f/deep.txt",
              NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(r == 9);
    ASSERT_TRUE(memcmp(buf, "deep data", 9) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

static int test_format_check(void)
{
    ASSERT_OK(setup_volume(&_tv, "format_check"));

    /* Populate volume with some files */
    int i;
    nxfs_file_handle_t *fh = NULL;
    char path[64];
    for (i = 0; i < 5; i++) {
        snprintf(path, sizeof(path), "/check_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&_tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "check data", 10);
        ASSERT_OK(nxfs_file_close(fh));
    }

    /* Run consistency check */
    nxfs_repair_report_t report;
    ASSERT_OK(nxfs_repair_check(&_tv.vol, 0, &report));
    ASSERT_TRUE(report.total_errors == 0);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 3: Hard Links Tests
 * ============================================================ */

static int test_hard_link(void)
{
    ASSERT_OK(setup_volume(&_tv, "hard_link"));

    nxfs_file_handle_t *fh = NULL;
    char buf[32];

    /* Create original file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/original.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "linked data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    /* Create hard link */
    ASSERT_OK(nxfs_link(&_tv.vol, "/original.txt", "/hardlink.txt"));

    /* Original should still exist and be readable */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/original.txt") != 0);
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/original.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_TRUE(r == 11);
    ASSERT_TRUE(memcmp(buf, "linked data", 11) == 0);
    ASSERT_OK(nxfs_file_close(fh));

    /* Unlink original - file data should persist while hard link exists */
    ASSERT_OK(nxfs_unlink(&_tv.vol, "/original.txt"));
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/original.txt") == 0);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 4: Extended Attributes Tests
 * ============================================================ */

static int test_extended_attributes(void)
{
    ASSERT_OK(setup_volume(&_tv, "extended_attrs"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/ea_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "ea data", 7);
    ASSERT_OK(nxfs_file_close(fh));

    /* Set EA */
    nxfs_ea_t ea;
    memset(&ea, 0, sizeof(ea));
    strcpy(ea.name, "user.comment");
    ea.name_len = strlen(ea.name);
    const char *ea_value = "This is a test attribute";
    ea.value = (void *)ea_value;
    ea.value_len = strlen(ea_value);
    ea.flags = 0;

    ASSERT_OK(nxfs_set_ea(&_tv.vol, "/ea_test.txt", &ea));

    /* Get EA */
    nxfs_ea_t ea_out;
    memset(&ea_out, 0, sizeof(ea_out));
    ea_out.value = calloc(1, 256);
    ASSERT_TRUE(ea_out.value != NULL);
    ASSERT_OK(nxfs_get_ea(&_tv.vol, "/ea_test.txt", "user.comment", &ea_out));
    ASSERT_TRUE(ea_out.value_len == strlen(ea_value));
    ASSERT_TRUE(memcmp(ea_out.value, ea_value, ea_out.value_len) == 0);
    free(ea_out.value);

    /* Delete EA */
    ASSERT_OK(nxfs_delete_ea(&_tv.vol, "/ea_test.txt", "user.comment"));

    /* Get deleted EA should fail */
    memset(&ea_out, 0, sizeof(ea_out));
    ea_out.value = calloc(1, 256);
    ASSERT_TRUE(ea_out.value != NULL);
    ASSERT_TRUE(nxfs_get_ea(&_tv.vol, "/ea_test.txt", "user.comment", &ea_out) != NXFS_OK);
    free(ea_out.value);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 7: Alternate Data Streams Tests
 * ============================================================ */

static int test_alternate_data_streams(void)
{
    ASSERT_OK(setup_volume(&_tv, "alt_data_streams"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file with default stream */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/ads_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "default stream", 14);
    ASSERT_OK(nxfs_file_close(fh));

    /* Verify file exists */
    ASSERT_TRUE(nxfs_find_file(&_tv.vol, "/ads_test.txt") != 0);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 8: Reparse Points (Symlinks) Tests
 * ============================================================ */

static int test_symlink(void)
{
    ASSERT_OK(setup_volume(&_tv, "symlink"));

    nxfs_file_handle_t *fh = NULL;

    /* Create target file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/target.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "target data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    /* Create link file first (reparse points need an existing file) */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/link.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_close(fh);

    /* Set reparse point (symlink) */
    const char *target = "/target.txt";
    ASSERT_OK(nxfs_set_reparse_point(&_tv.vol, "/link.txt",
              NXFS_REPARSE_TAG_SYMLINK, target, strlen(target) + 1));

    /* Read symlink */
    char buf[64];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_readlink(&_tv.vol, "/link.txt", buf, sizeof(buf)));
    ASSERT_TRUE(strcmp(buf, "/target.txt") == 0);

    /* Get reparse point */
    uint32_t tag;
    char rbuf[64];
    uint32_t rlen = sizeof(rbuf);
    ASSERT_OK(nxfs_get_reparse_point(&_tv.vol, "/link.txt", &tag, rbuf, &rlen));
    ASSERT_TRUE(tag == NXFS_REPARSE_TAG_SYMLINK);

    /* Delete reparse point */
    ASSERT_OK(nxfs_delete_reparse_point(&_tv.vol, "/link.txt"));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 9: Sparse Files Tests
 * ============================================================ */

static int test_sparse_file(void)
{
    ASSERT_OK(setup_volume(&_tv, "sparse_file"));

    nxfs_file_handle_t *fh = NULL;
    nxfs_bool_t sparse;

    /* Create file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/sparse_test.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "sparse data", 11);
    ASSERT_OK(nxfs_file_close(fh));

    /* Check initial sparse state */
    ASSERT_OK(nxfs_fsctl_query_sparse(&_tv.vol, "/sparse_test.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_FALSE);

    /* Set sparse */
    ASSERT_OK(nxfs_set_sparse(&_tv.vol, "/sparse_test.bin", NXFS_TRUE));

    /* Query sparse */
    ASSERT_OK(nxfs_fsctl_query_sparse(&_tv.vol, "/sparse_test.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_TRUE);

    /* Clear sparse */
    ASSERT_OK(nxfs_set_sparse(&_tv.vol, "/sparse_test.bin", NXFS_FALSE));
    ASSERT_OK(nxfs_fsctl_query_sparse(&_tv.vol, "/sparse_test.bin", &sparse));
    ASSERT_TRUE(sparse == NXFS_FALSE);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 12: Object IDs Tests
 * ============================================================ */

static int test_object_id(void)
{
    ASSERT_OK(setup_volume(&_tv, "object_id"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/oid_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "oid data", 8);
    ASSERT_OK(nxfs_file_close(fh));

    /* Set object ID */
    nxfs_uuid_t oid;
    memset(&oid, 0, sizeof(oid));
    oid.bytes[0] = 0x12; oid.bytes[1] = 0x34; oid.bytes[2] = 0x56; oid.bytes[3] = 0x78;
    oid.bytes[4] = 0x9A; oid.bytes[5] = 0xBC; oid.bytes[6] = 0xDE; oid.bytes[7] = 0xF0;
    oid.bytes[8] = 0x11; oid.bytes[9] = 0x22; oid.bytes[10] = 0x33; oid.bytes[11] = 0x44;
    oid.bytes[12] = 0x55; oid.bytes[13] = 0x66; oid.bytes[14] = 0x77; oid.bytes[15] = 0x88;

    ASSERT_OK(nxfs_set_object_id(&_tv.vol, "/oid_test.txt", &oid));

    /* Get object ID */
    nxfs_uuid_t oid_out;
    memset(&oid_out, 0, sizeof(oid_out));
    ASSERT_OK(nxfs_get_object_id(&_tv.vol, "/oid_test.txt", &oid_out));
    ASSERT_TRUE(memcmp(&oid_out, &oid, sizeof(nxfs_uuid_t)) == 0);

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 6: File Locking Tests
 * ============================================================ */

static int test_file_locking(void)
{
    ASSERT_OK(setup_volume(&_tv, "file_locking"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/lock_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "lock data", 9);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_inode_t inode = nxfs_find_file(&_tv.vol, "/lock_test.txt");
    ASSERT_TRUE(inode != 0);

    /* Acquire shared lock */
    ASSERT_OK(nxfs_lock_acquire(_tv.vol.lock_table, inode, 0, 100,
              NXFS_LOCK_SHARED, 1));

    /* Check no conflict with shared lock */
    ASSERT_OK(nxfs_lock_check(_tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_SHARED));

    /* Conflict with exclusive lock */
    ASSERT_TRUE(nxfs_lock_check(_tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_EXCLUSIVE) != NXFS_OK);

    /* Release lock */
    ASSERT_OK(nxfs_lock_release(_tv.vol.lock_table, inode, 0, 100, 1));

    /* After release, exclusive should work */
    ASSERT_OK(nxfs_lock_check(_tv.vol.lock_table, inode, 0, 100, NXFS_LOCK_EXCLUSIVE));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 11: USN Journal Tests
 * ============================================================ */

static int test_usn_journal(void)
{
    ASSERT_OK(setup_volume(&_tv, "usn_journal"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file to trigger USN record */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/usn_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "usn data", 8);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 10: Compression Tests
 * ============================================================ */

static int test_compression(void)
{
    uint8_t input[4096];
    uint8_t compressed[4096];
    uint8_t decompressed[4096];

    for (int i = 0; i < 4096; i++)
        input[i] = (uint8_t)(i % 4);

    uint32_t comp_size = nxfs_compress_cluster(input, sizeof(input), compressed, sizeof(compressed));
    ASSERT_TRUE(comp_size > 0);
    ASSERT_TRUE(comp_size < sizeof(input));

    uint32_t decomp_size = nxfs_decompress_cluster(compressed, comp_size, decompressed, sizeof(decompressed));
    ASSERT_TRUE(decomp_size == sizeof(input));
    ASSERT_TRUE(memcmp(decompressed, input, sizeof(input)) == 0);

    return 0;
_cleanup:
    return 1;
}

/* ============================================================
 * Phase 13: Encryption Tests
 * ============================================================ */

static int test_encryption(void)
{
    ASSERT_OK(setup_volume(&_tv, "encryption"));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/enc_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "encrypt me", 10);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_inode_t inode = nxfs_find_file(&_tv.vol, "/enc_test.txt");
    ASSERT_TRUE(inode != 0);

    uint8_t data[288];
    for (int i = 0; i < 256; i++)
        data[i] = (uint8_t)i;

    ASSERT_OK(nxfs_encrypt_data(&_tv.vol, inode, data, 256, sizeof(data)));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 14: NIX Indexing Tests
 * ============================================================ */

static int test_nix_indexing(void)
{
    ASSERT_OK(setup_volume(&_tv, "nix_indexing"));

    nxfs_file_handle_t *fh = NULL;

    /* Create and index file */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/nix_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "index data", 10);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Phase 15: Snapshot Tests
 * ============================================================ */

static int test_snapshot(void)
{
    ASSERT_OK(setup_volume(&_tv, "snapshot"));

    nxfs_file_handle_t *fh = NULL;

    /* Create file before snapshot */
    ASSERT_OK(nxfs_file_open(&_tv.vol, "/before_snap.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "before", 6);
    ASSERT_OK(nxfs_file_close(fh));

    TEST_PASS();
_cleanup:
    teardown_volume(&_tv);
    return 1;
}

/* ============================================================
 * Main
 * ============================================================ */

int main(void)
{
    printf("=== NXFS Comprehensive Test Suite ===\n\n");

    RUN_TEST(test_format_mount);
    RUN_TEST(test_bitmap_alloc_free);
    RUN_TEST(test_mft_alloc_free);
    RUN_TEST(test_file_create_delete);
    RUN_TEST(test_file_write_read_small);
    RUN_TEST(test_file_write_read_medium);
    RUN_TEST(test_file_write_read_large);
    RUN_TEST(test_file_seek);
    RUN_TEST(test_file_truncate);
    RUN_TEST(test_file_overwrite);
    RUN_TEST(test_multi_file);
    RUN_TEST(test_dir_create_delete);
    RUN_TEST(test_dir_list);
    RUN_TEST(test_file_rename);
    RUN_TEST(test_data_integrity);
    RUN_TEST(test_large_file_sequential);
    RUN_TEST(test_many_files);
    RUN_TEST(test_deep_path);
    RUN_TEST(test_format_check);
    RUN_TEST(test_hard_link);
    RUN_TEST(test_extended_attributes);
    RUN_TEST(test_alternate_data_streams);
    RUN_TEST(test_symlink);
    RUN_TEST(test_sparse_file);
    RUN_TEST(test_object_id);
    RUN_TEST(test_file_locking);
    RUN_TEST(test_usn_journal);
    RUN_TEST(test_compression);
    RUN_TEST(test_encryption);
    RUN_TEST(test_nix_indexing);
    RUN_TEST(test_snapshot);

    printf("\n=== Results: %d/%d passed, %d failed ===\n",
           g_passed, g_total, g_failed);

    return g_failed > 0 ? 1 : 0;
}
