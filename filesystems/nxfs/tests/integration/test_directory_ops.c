#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_directory_create_list_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_dir", TEST_IMG_SIZE));

    ASSERT_OK(nxfs_dir_create(&tv.vol, "/testdir", 0));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/testdir") != 0);
    ASSERT_TRUE(nxfs_dir_is_empty(&tv.vol, "/testdir") == NXFS_TRUE);

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 5; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/testdir/file%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "data", 4);
        ASSERT_OK(nxfs_file_close(fh));
    }

    ASSERT_TRUE(nxfs_dir_is_empty(&tv.vol, "/testdir") == NXFS_FALSE);

    nxfs_dir_handle_t *dh = NULL;
    ASSERT_OK(nxfs_dir_open(&tv.vol, "/testdir", &dh));
    int count = 0;
    nxfs_dirent_t entry;
    while (nxfs_dir_read(dh, &entry) == NXFS_OK)
        count++;
    ASSERT_EQ(count, 5);
    ASSERT_OK(nxfs_dir_close(dh));

    /* Delete files before deleting directory */
    for (int i = 0; i < 5; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/testdir/file%d.txt", i);
        nxfs_file_delete(&tv.vol, path);
    }

    ASSERT_OK(nxfs_dir_delete(&tv.vol, "/testdir"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/testdir") == 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, directory_ops, test_directory_create_list_delete, "Directory create/list/delete")
