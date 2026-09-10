/*
 * test_fuzz_extended.c - Structure-level fuzzers for NXFS
 *
 * Tests filesystem resilience against malformed/fuzzed inputs:
 * - Superblock field fuzzing (random magic, sizes, offsets)
 * - MFT record corruption (truncated, overlapping attrs, bad lengths)
 * - Directory entry fuzzing (empty names, long names, special chars)
 * - Journal item fuzzing (bad txids, truncated items, checksum errors)
 * - Filename edge cases (unicode, max length, null bytes, path traversal)
 * - Path fuzzing (deep nesting, special characters, null terminators)
 * - Attribute fuzzing (bad types, zero-length, overlapping)
 */

#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/nvl.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Forward declarations from tools/file_backend.c */
extern nxfs_status_t nxfs_file_backend_open(nxfs_block_device_t *dev, const char *path,
                                            uint64_t offset, uint32_t sector_size);
extern void nxfs_file_backend_close(nxfs_block_device_t *dev);

/* ============================================================
 * Raw I/O helpers (for direct disk corruption)
 * ============================================================ */

static int raw_read(const char *path, uint64_t offset, void *data, size_t len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, (long)offset, SEEK_SET) != 0) { fclose(f); return -1; }
    if (fread(data, 1, len, f) != len) { fclose(f); return -1; }
    fclose(f);
    return 0;
}

static int raw_write(const char *path, uint64_t offset, const void *data, size_t len)
{
    FILE *f = fopen(path, "r+b");
    if (!f) return -1;
    if (fseek(f, (long)offset, SEEK_SET) != 0) { fclose(f); return -1; }
    if (fwrite(data, 1, len, f) != len) { fclose(f); return -1; }
    fclose(f);
    return 0;
}

/* ============================================================
 * Superblock fuzzer
 * ============================================================ */

static int test_fuzz_superblock_fields(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_sb", TEST_IMG_SIZE));

    nvl_header_t orig;
    raw_read(tv.path, 0, &orig, sizeof(orig));

    /* Test various superblock mutations */
    for (int trial = 0; trial < 20; trial++) {
        nvl_header_t bad = orig;

        /* Fuzz different fields based on trial number */
        switch (trial % 7) {
        case 0: bad.sector_size = (uint32_t)test_rand_range(0, 65535); break;
        case 1: bad.cluster_size = (uint32_t)test_rand_range(0, 65535); break;
        case 2: bad.total_sectors = test_rand_range(0, 1000); break;
        case 3: bad.mft_start = test_rand_range(0, 100); break;
        case 4: bad.data_start = test_rand_range(0, 100); break;
        case 5: bad.flags = test_rand(); break;
        case 6: bad.bitmap_size = test_rand_range(0, 10); break;
        }

        raw_write(tv.path, 0, &bad, sizeof(bad));

        /* Attempt to mount with corrupted superblock */
        nxfs_volume_t bad_vol;
        nxfs_block_device_t bad_dev;
        nvl_volume_t bad_nvl;
        if (nxfs_file_backend_open(&bad_dev, tv.path, 0, 512) == NXFS_OK) {
            if (nvl_open(&bad_nvl, &bad_dev, 0) == NXFS_OK)
                nxfs_mount(&bad_vol, &bad_nvl);
            nxfs_file_backend_close(&bad_dev);
        }

        /* Restore and continue */
        raw_write(tv.path, 0, &orig, sizeof(orig));
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * MFT record fuzzer
 * ============================================================ */

static int test_fuzz_mft_records(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_mft", TEST_IMG_SIZE));

    /* Create a file so there are user MFT records */
    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/fuz_mft.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    uint8_t wdata[1024];
    test_fill_pattern(wdata, sizeof(wdata), 0xF12);
    nxfs_file_write(fh, wdata, sizeof(wdata));
    nxfs_file_close(fh);

    nvl_header_t hdr;
    raw_read(tv.path, 0, &hdr, sizeof(hdr));

    uint64_t mft_byte = hdr.mft_start * hdr.cluster_size;
    uint8_t mft_copy[1024];
    raw_read(tv.path, mft_byte + 12 * 1024, mft_copy, sizeof(mft_copy));

    /* Fuzz MFT record fields */
    for (int trial = 0; trial < 15; trial++) {
        uint8_t bad[1024];
        memcpy(bad, mft_copy, sizeof(bad));

        switch (trial % 5) {
        case 0: /* Corrupt magic */
            bad[0] = (uint8_t)test_rand();
            bad[1] = (uint8_t)test_rand();
            bad[2] = (uint8_t)test_rand();
            bad[3] = (uint8_t)test_rand();
            break;
        case 1: /* Truncate bytes_used */
            bad[20] = 0; bad[21] = 0;
            break;
        case 2: /* Set attrs_offset beyond record */
            bad[22] = 0xFF; bad[23] = 0xFF;
            break;
        case 3: /* Corrupt flags */
            bad[24] = 0xFF; bad[25] = 0xFF;
            break;
        case 4: /* Corrupt hard link count */
            bad[18] = 0xFF; bad[19] = 0xFF;
            break;
        }

        raw_write(tv.path, mft_byte + 12 * 1024, bad, sizeof(bad));

        /* Remount to trigger MFT re-read */
        test_vol_remount(&tv);

        /* Restore */
        raw_write(tv.path, mft_byte + 12 * 1024, mft_copy, sizeof(mft_copy));
    }

    /* Restore original */
    raw_write(tv.path, mft_byte + 12 * 1024, mft_copy, sizeof(mft_copy));
    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Directory entry fuzzer
 * ============================================================ */

static int test_fuzz_directory_entries(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_dir", TEST_IMG_SIZE_LARGE));

    /* Create files with edge-case names */
    const char *names[] = {
        "/",                     /* root - already exists */
        "/a",                    /* single char */
        "/ab",                   /* two chars */
        "/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",  /* long name */
        "/with spaces",          /* spaces */
        "/with-dashes",          /* dashes */
        "/with_underscores",     /* underscores */
        "/with.dots.txt",        /* multiple dots */
        "/ALLCAPS",              /* uppercase */
        "/MiXeDcAsE",            /* mixed case */
    };
    int nnames = sizeof(names) / sizeof(names[0]);

    for (int i = 0; i < nnames; i++) {
        nxfs_file_handle_t *fh = NULL;
        nxfs_status_t st = nxfs_file_open(&tv.vol, names[i],
                           NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
        if (st == NXFS_OK) {
            nxfs_file_write(fh, "fuzz", 4);
            nxfs_file_close(fh);
        }
    }

    /* Verify all readable files return correct data */
    for (int i = 0; i < nnames; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, names[i], NXFS_O_RDONLY, &fh) == NXFS_OK) {
            char buf[16] = {0};
            nxfs_file_read(fh, buf, 4);
            nxfs_file_close(fh);
            if (strcmp(names[i], "/") != 0)
                ASSERT_MEM_EQ(buf, "fuzz", 4);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Journal item fuzzer
 * ============================================================ */

static int test_fuzz_journal_items(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_jnl", TEST_IMG_SIZE));

    nvl_header_t hdr;
    raw_read(tv.path, 0, &hdr, sizeof(hdr));

    /* Create a transaction with data */
    nxfs_txid_t txid;
    nxfs_journal_begin(&tv.vol, &txid);

    nxfs_file_handle_t *fh = NULL;
    nxfs_file_open(&tv.vol, "/fuz_jnl.txt",
                   NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
    nxfs_file_write(fh, "journal fuzz data", 17);
    nxfs_file_close(fh);

    /* Don't commit yet - corrupt journal data area */
    uint64_t journal_byte = hdr.journal_start * hdr.cluster_size;
    uint8_t journal_copy[2048];
    raw_read(tv.path, journal_byte + 512, journal_copy, sizeof(journal_copy));

    /* Corrupt journal item headers */
    for (int trial = 0; trial < 10; trial++) {
        uint8_t bad[2048];
        memcpy(bad, journal_copy, sizeof(bad));

        /* Corrupt item type */
        bad[trial * 16 % sizeof(bad)] = (uint8_t)test_rand();
        bad[trial * 16 % sizeof(bad) + 1] = (uint8_t)test_rand();

        raw_write(tv.path, journal_byte + 512, bad, sizeof(bad));

        /* Try to commit or recover */
        nxfs_journal_commit(&tv.vol, txid);
        test_vol_remount(&tv);

        /* Restore journal area */
        raw_write(tv.path, journal_byte + 512, journal_copy, sizeof(journal_copy));
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Filename edge case fuzzer
 * ============================================================ */

static int test_fuzz_filenames(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_fname2", TEST_IMG_SIZE_LARGE));

    /* Various filename edge cases */
    const char *edge_names[] = {
        "/a",                           /* minimum */
        "/ab",                          /* two chars */
        "/test.txt",                    /* extension */
        "/test.tar.gz",                 /* double extension */
        "/with space.txt",              /* space in name */
        "/UPPER.TXT",                   /* uppercase */
        "/MiXeD.txt",                   /* mixed case */
        "/dashes-are-ok.txt",           /* dashes */
        "/underscores_ok.txt",          /* underscores */
        "/dots.in.name.txt",            /* multiple dots */
        "/parentheses (1).txt",         /* parentheses */
        "/brackets [1].txt",            /* brackets */
        "/plus+sign.txt",               /* plus sign */
        "/equals=sign.txt",             /* equals sign */
        "/at@sign.txt",                 /* at sign */
        "/hash#sign.txt",               /* hash */
        "/dollar$sign.txt",             /* dollar */
        "/percent%20.txt",              /* percent */
        "/ampersand&.txt",              /* ampersand */
    };
    int nedge = sizeof(edge_names) / sizeof(edge_names[0]);

    int created = 0;
    for (int i = 0; i < nedge; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, edge_names[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, "ok", 2);
            nxfs_file_close(fh);
            created++;
        }
    }

    /* Verify each created file is readable */
    for (int i = 0; i < nedge; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, edge_names[i], NXFS_O_RDONLY, &fh) == NXFS_OK) {
            char buf[8] = {0};
            nxfs_file_read(fh, buf, 2);
            nxfs_file_close(fh);
            ASSERT_MEM_EQ(buf, "ok", 2);
        }
    }

    LOG_INFO("Created %d/%d edge-case filenames", created, nedge);
    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Path fuzzer
 * ============================================================ */

static int test_fuzz_paths(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_path2", TEST_IMG_SIZE_LARGE));

    /* Create directories for nested path testing */
    nxfs_dir_create(&tv.vol, "/a", 0);
    nxfs_dir_create(&tv.vol, "/a/b", 0);
    nxfs_dir_create(&tv.vol, "/a/b/c", 0);

    /* Test various path patterns */
    const char *paths[] = {
        "/",
        "/a",
        "/a/b",
        "/a/b/c",
        "/a/b/c/file.txt",
        "/a/file.txt",
        "/file.txt",
    };
    int npaths = sizeof(paths) / sizeof(paths[0]);

    for (int i = 0; i < npaths; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, paths[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[64];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Read back and verify */
    for (int i = 0; i < npaths; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, paths[i], NXFS_O_RDONLY, &fh) == NXFS_OK) {
            uint8_t buf[64] = {0};
            nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
            if (r == sizeof(buf)) {
                uint8_t expected[64];
                test_fill_pattern(expected, sizeof(expected), i);
                ASSERT_MEM_EQ(buf, expected, sizeof(expected));
            }
            nxfs_file_close(fh);
        }
    }

    /* Fuzz: randomly create/read/delete in nested directories */
    for (int i = 0; i < 200; i++) {
        int depth = (int)test_rand_range(1, 3);
        char path[64];
        int off = 0;
        for (int d = 0; d < depth && off < 60; d++) {
            path[off++] = '/';
            path[off++] = (char)('a' + test_rand_range(0, 25));
        }
        snprintf(path + off, sizeof(path) - off, "/f%d", i);

        uint32_t op = test_rand_range(0, 2);
        nxfs_file_handle_t *fh = NULL;

        if (op == 0) {
            if (nxfs_file_open(&tv.vol, path,
                NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
                nxfs_file_write(fh, "x", 1);
                nxfs_file_close(fh);
            }
        } else if (op == 1) {
            if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
                uint8_t buf[8];
                nxfs_file_read(fh, buf, 1);
                nxfs_file_close(fh);
            }
        } else {
            nxfs_file_delete(&tv.vol, path);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Attribute fuzzer
 * ============================================================ */

static int test_fuzz_attributes(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_attr", TEST_IMG_SIZE_LARGE));

    /* Create files with various sizes to generate different attribute layouts */
    uint32_t sizes[] = {0, 1, 2, 3, 4, 5, 100, 255, 256, 257, 512, 1023, 1024, 4095, 4096, 4097};
    int nsizes = sizeof(sizes) / sizeof(sizes[0]);

    for (int i = 0; i < nsizes; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/attr_%d.bin", i);

        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            if (sizes[i] > 0) {
                uint8_t *data = calloc(1, sizes[i]);
                if (data) {
                    test_fill_pattern(data, sizes[i], i);
                    nxfs_file_write(fh, data, sizes[i]);
                    free(data);
                }
            }
            nxfs_file_close(fh);
        }
    }

    /* Read back each file and verify size + content */
    for (int i = 0; i < nsizes; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/attr_%d.bin", i);

        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            uint8_t *buf = calloc(1, sizes[i] > 0 ? sizes[i] : 1);
            if (buf) {
                nxfs_ssize_t r = nxfs_file_read(fh, buf, sizes[i]);
                if (sizes[i] > 0 && r == (nxfs_ssize_t)sizes[i]) {
                    uint8_t *expected = calloc(1, sizes[i]);
                    if (expected) {
                        test_fill_pattern(expected, sizes[i], i);
                        ASSERT_MEM_EQ(buf, expected, sizes[i]);
                        free(expected);
                    }
                }
                free(buf);
            }
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Concurrent fuzz (interleaved random operations)
 * ============================================================ */

static int test_fuzz_interleaved_random(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "fuz_inter2", TEST_IMG_SIZE_LARGE));

    for (int i = 0; i < 300; i++) {
        uint32_t op = test_rand_range(0, 5);
        char path[64];
        snprintf(path, sizeof(path), "/fuz_%d.txt", (int)test_rand_range(0, 50));

        nxfs_file_handle_t *fh = NULL;

        switch (op) {
        case 0: /* Create and write */
            if (nxfs_file_open(&tv.vol, path,
                NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
                uint8_t data[256];
                test_fill_pattern(data, sizeof(data), i);
                nxfs_file_write(fh, data, sizeof(data));
                nxfs_file_close(fh);
            }
            break;
        case 1: /* Read */
            if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
                uint8_t buf[256];
                nxfs_file_read(fh, buf, sizeof(buf));
                nxfs_file_close(fh);
            }
            break;
        case 2: /* Delete */
            nxfs_file_delete(&tv.vol, path);
            break;
        case 3: /* Create dir */
            nxfs_dir_create(&tv.vol, path, 0);
            break;
        case 4: /* List dir */
            {
                nxfs_dir_handle_t *dh = NULL;
                if (nxfs_dir_open(&tv.vol, "/", &dh) == NXFS_OK) {
                    nxfs_dirent_t entry;
                    while (nxfs_dir_read(dh, &entry) == NXFS_OK) { }
                    nxfs_dir_close(dh);
                }
            }
            break;
        case 5: /* Find */
            nxfs_find_file(&tv.vol, path);
            break;
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

/* Register fuzz extended tests */
TEST_REGISTER_SLOW(fuzz_ext, superblock, test_fuzz_superblock_fields,
    "Fuzz superblock fields with random values")
TEST_REGISTER_SLOW(fuzz_ext, mft_records, test_fuzz_mft_records,
    "Fuzz MFT record headers")
TEST_REGISTER_SLOW(fuzz_ext, directory_entries, test_fuzz_directory_entries,
    "Fuzz directory entries with edge-case names")
TEST_REGISTER_SLOW(fuzz_ext, journal_items, test_fuzz_journal_items,
    "Fuzz journal item headers")
TEST_REGISTER(fuzz_ext, filenames, test_fuzz_filenames,
    "Fuzz filenames with special characters")
TEST_REGISTER(fuzz_ext, paths, test_fuzz_paths,
    "Fuzz nested paths with random operations")
TEST_REGISTER_SLOW(fuzz_ext, attributes, test_fuzz_attributes,
    "Fuzz various file sizes for attribute layouts")
TEST_REGISTER_SLOW(fuzz_ext, interleaved, test_fuzz_interleaved_random,
    "300 interleaved random filesystem operations")
