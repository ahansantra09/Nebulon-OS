#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_multi_file_create_verify(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_multi", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    char path[64], data[128], buf[128];
    for (int i = 0; i < 12; i++) {
        snprintf(path, sizeof(path), "/multi_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        snprintf(data, sizeof(data), "Content of file %d", i);
        nxfs_file_write(fh, data, strlen(data));
        ASSERT_OK(nxfs_file_close(fh));
    }

    for (int i = 0; i < 12; i++) {
        snprintf(path, sizeof(path), "/multi_%d.txt", i);
        ASSERT_TRUE(nxfs_find_file(&tv.vol, path) != 0);
        ASSERT_OK(nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh));
        memset(buf, 0, sizeof(buf));
        nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
        snprintf(data, sizeof(data), "Content of file %d", i);
        ASSERT_EQ(r, (nxfs_ssize_t)strlen(data));
        ASSERT_MEM_EQ(buf, data, strlen(data));
        ASSERT_OK(nxfs_file_close(fh));
    }

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, multi_file, test_multi_file_create_verify, "Create and verify 12 files")
