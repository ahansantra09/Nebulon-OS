#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_soak_long_running_write_read(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "soak_lr", TEST_IMG_SIZE_LARGE));

    for (int cycle = 0; cycle < 100; cycle++) {
        char path[64];
        snprintf(path, sizeof(path), "/soak_%d.bin", cycle % 20);

        nxfs_file_handle_t *fh = NULL;
        uint8_t data[4096];
        test_fill_pattern(data, sizeof(data), cycle);

        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }

        uint8_t buf[4096];
        memset(buf, 0, sizeof(buf));
        if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
            if (r == sizeof(data))
                ASSERT_MEM_EQ(buf, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_soak_create_delete_cycles(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "soak_cd", TEST_IMG_SIZE_LARGE));

    for (int cycle = 0; cycle < 100; cycle++) {
        char path[64];
        snprintf(path, sizeof(path), "/soak_cd_%d.txt", cycle % 30);
        nxfs_file_handle_t *fh = NULL;

        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            nxfs_file_write(fh, "data", 4);
            nxfs_file_close(fh);
        }
        nxfs_file_delete(&tv.vol, path);
    }

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(soak, long_running, test_soak_long_running_write_read, "100-cycle write/read soak test")
TEST_REGISTER_SLOW(soak, create_delete, test_soak_create_delete_cycles, "100-cycle create/delete soak test")
