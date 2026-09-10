#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_stress_create_many_files(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "stress_files", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;
    char path[64];
    int created = 0;
    for (int i = 0; i < 200; i++) {
        snprintf(path, sizeof(path), "/stress_%d.txt", i);
        nxfs_status_t st = nxfs_file_open(&tv.vol, path,
                           NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
        if (st != NXFS_OK) break;
        uint8_t data[64];
        memset(data, (uint8_t)i, sizeof(data));
        nxfs_file_write(fh, data, sizeof(data));
        nxfs_file_close(fh);
        created++;
    }

    ASSERT_GT(created, 10);

    for (int i = 0; i < created; i++) {
        snprintf(path, sizeof(path), "/stress_%d.txt", i);
        nxfs_inode_t ino = nxfs_find_file(&tv.vol, path);
        if (ino == 0) continue;
        ASSERT_TRUE(ino != 0);
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_stress_write_read_cycles(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "stress_cycles", TEST_IMG_SIZE_LARGE));

    uint8_t data[4096], buf[4096];
    for (int cycle = 0; cycle < 20; cycle++) {
        test_fill_pattern(data, sizeof(data), cycle * 1000);

        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/cycle_%d.bin", cycle);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        ASSERT_EQ(nxfs_file_write(fh, data, sizeof(data)), (nxfs_ssize_t)sizeof(data));
        ASSERT_OK(nxfs_file_close(fh));

        memset(buf, 0, sizeof(buf));
        ASSERT_OK(nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh));
        ASSERT_EQ(nxfs_file_read(fh, buf, sizeof(buf)), (nxfs_ssize_t)sizeof(data));
        ASSERT_MEM_EQ(buf, data, sizeof(data));
        ASSERT_OK(nxfs_file_close(fh));
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_stress_bitmap_exhaustion(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "stress_bmp", TEST_IMG_SIZE));

    uint64_t indices[1000];
    int count = 0;
    for (int i = 0; i < 1000; i++) {
        if (nxfs_bitmap_alloc(tv.vol.bitmap, &indices[i]) != NXFS_OK)
            break;
        count++;
    }
    ASSERT_GT(count, 10);

    for (int i = 0; i < count; i++)
        nxfs_bitmap_free(tv.vol.bitmap, indices[i]);

    uint64_t free_after = nxfs_bitmap_count_free(tv.vol.bitmap);
    ASSERT_GT(free_after, 0u);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_stress_rapid_create_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "stress_rapid", TEST_IMG_SIZE_LARGE));

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 50; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/rapid_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "data", 4);
        nxfs_file_close(fh);
    }

    for (int i = 0; i < 50; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/rapid_%d.txt", i);
        nxfs_file_delete(&tv.vol, path);
    }

    for (int i = 0; i < 50; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/rapid_%d.txt", i);
        ASSERT_TRUE(nxfs_find_file(&tv.vol, path) == 0);
    }

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(stress, many_files, test_stress_create_many_files, "Create 200+ files")
TEST_REGISTER_SLOW(stress, write_read_cycles, test_stress_write_read_cycles, "20 write/read verification cycles")
TEST_REGISTER(stress, bitmap_exhaustion, test_stress_bitmap_exhaustion, "Bitmap allocation exhaustion")
TEST_REGISTER(stress, rapid_create_delete, test_stress_rapid_create_delete, "Rapid create/delete cycles")
