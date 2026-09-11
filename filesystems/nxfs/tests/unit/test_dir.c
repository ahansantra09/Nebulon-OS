/*
 * test_dir.c - Unit tests for directory operations
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_dir_create_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "dir_cd", TEST_IMG_SIZE));

    ASSERT_OK(nxfs_dir_create(&tv.vol, "/mydir", 0));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/mydir") != 0);
    ASSERT_TRUE(nxfs_dir_is_empty(&tv.vol, "/mydir") == NXFS_TRUE);
    ASSERT_OK(nxfs_dir_delete(&tv.vol, "/mydir"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/mydir") == 0);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_dir_list_entries(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "dir_list", TEST_IMG_SIZE));

    ASSERT_OK(nxfs_dir_create(&tv.vol, "/subdir", 0));
    nxfs_file_handle_t *fh = NULL;
    char path[64];
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "/subdir/file%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "data", 4);
        ASSERT_OK(nxfs_file_close(fh));
    }

    nxfs_dir_handle_t *dh = NULL;
    ASSERT_OK(nxfs_dir_open(&tv.vol, "/subdir", &dh));
    int entries = 0;
    nxfs_dirent_t entry;
    while (nxfs_dir_read(dh, &entry) == NXFS_OK)
        entries++;
    ASSERT_EQ(entries, 3);
    ASSERT_OK(nxfs_dir_close(dh));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_dir_nested(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "dir_nest", TEST_IMG_SIZE));

    ASSERT_OK(nxfs_dir_create(&tv.vol, "/a", 0));
    ASSERT_OK(nxfs_dir_create(&tv.vol, "/a/b", 0));
    ASSERT_OK(nxfs_dir_create(&tv.vol, "/a/b/c", 0));

    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/a") != 0);
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/a/b") != 0);
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/a/b/c") != 0);

    nxfs_file_handle_t *fh = NULL;
    char buf[32];
    ASSERT_OK(nxfs_file_open(&tv.vol, "/a/b/c/file.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "deep", 4);
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/a/b/c/file.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 4);
    ASSERT_MEM_EQ(buf, "deep", 4);
    ASSERT_OK(nxfs_file_close(fh));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(dir, create_delete, test_dir_create_delete, "Dir create and delete")
TEST_REGISTER(dir, list_entries, test_dir_list_entries, "Dir list entries")
TEST_REGISTER(dir, nested, test_dir_nested, "Nested directory structure")
