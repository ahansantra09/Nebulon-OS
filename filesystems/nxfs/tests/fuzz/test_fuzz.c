#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

static int test_fuzz_random_filenames(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuzz_fname", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 100; i++) {
        char path[64];
        uint32_t r = test_rand();
        snprintf(path, sizeof(path), "/f_%08x.txt", r);
        nxfs_status_t st = nxfs_file_open(&tv.vol, path,
                           NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
        if (st == NXFS_OK) {
            uint8_t data[128];
            test_fill_pattern(data, sizeof(data), r);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_fuzz_random_sizes(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuzz_sizes", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 50; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/fsize_%d.bin", i);
        uint32_t sz = test_rand_range(1, 8192);
        uint8_t *data = malloc(sz);
        if (!data) continue;
        test_fill_pattern(data, sz, i * 100);

        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, data, sz);
            nxfs_file_close(fh);

            uint8_t *buf = calloc(1, sz);
            if (buf) {
                if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
                    nxfs_ssize_t r = nxfs_file_read(fh, buf, sz);
                    if (r == (nxfs_ssize_t)sz)
                        ASSERT_MEM_EQ(buf, data, sz);
                    nxfs_file_close(fh);
                }
                free(buf);
            }
        }
        free(data);
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_fuzz_random_paths(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuzz_paths", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;
    const char *paths[] = {
        "/", "/a", "/a/b/c", "/../../../etc/passwd",
        "/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
        "/normal/path/file.txt", "/", "/a/b/c/d/e/f/g/h/i/j"
    };
    int npaths = sizeof(paths) / sizeof(paths[0]);

    for (int i = 0; i < 200; i++) {
        int idx = (int)test_rand_range(0, npaths - 1);
        nxfs_status_t st = nxfs_file_open(&tv.vol, paths[idx],
                           NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
        if (st == NXFS_OK) {
            nxfs_file_write(fh, "fuzz", 4);
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_fuzz_interleaved_ops(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuzz_inter", TEST_IMG_SIZE_LARGE));

    for (int i = 0; i < 100; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/fint_%d.txt", i);
        uint32_t op = test_rand_range(0, 3);

        if (op == 0) {
            nxfs_file_handle_t *fh;
            if (nxfs_file_open(&tv.vol, path,
                NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
                nxfs_file_write(fh, "data", 4);
                nxfs_file_close(fh);
            }
        } else if (op == 1) {
            nxfs_file_handle_t *fh;
            uint8_t buf[16];
            if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
                nxfs_file_read(fh, buf, sizeof(buf));
                nxfs_file_close(fh);
            }
        } else if (op == 2) {
            nxfs_file_delete(&tv.vol, path);
        } else {
            nxfs_find_file(&tv.vol, path);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(fuzz, random_filenames, test_fuzz_random_filenames, "Fuzz random filenames")
TEST_REGISTER_SLOW(fuzz, random_sizes, test_fuzz_random_sizes, "Fuzz random file sizes")
TEST_REGISTER(fuzz, random_paths, test_fuzz_random_paths, "Fuzz random/fuzzy paths")
TEST_REGISTER(fuzz, interleaved_ops, test_fuzz_interleaved_ops, "Fuzz interleaved operations")
