#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_file_create_read_update_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_crud", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    char buf[64];

    ASSERT_OK(nxfs_file_open(&tv.vol, "/crud.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "original", 8);
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/crud.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 8);
    ASSERT_MEM_EQ(buf, "original", 8);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_open(&tv.vol, "/crud.txt", NXFS_O_RDWR, &fh));
    nxfs_file_write(fh, "updated", 7);
    nxfs_file_truncate(fh, 7);
    ASSERT_OK(nxfs_file_close(fh));

    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/crud.txt", NXFS_O_RDONLY, &fh));
    r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 7);
    ASSERT_MEM_EQ(buf, "updated", 7);
    ASSERT_OK(nxfs_file_close(fh));

    ASSERT_OK(nxfs_file_delete(&tv.vol, "/crud.txt"));
    ASSERT_TRUE(nxfs_find_file(&tv.vol, "/crud.txt") == 0);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, file_crud, test_file_create_read_update_delete, "File create/read/update/delete lifecycle")
