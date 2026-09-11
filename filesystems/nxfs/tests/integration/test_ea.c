#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/file.h"
#include <string.h>
#include <stdlib.h>

static int test_ea_set_get_delete(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_ea", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/ea_test.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "ea data", 7);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_ea_t ea;
    memset(&ea, 0, sizeof(ea));
    strcpy(ea.name, "user.comment");
    ea.name_len = strlen(ea.name);
    const char *ea_value = "This is a test attribute";
    ea.value = (void *)ea_value;
    ea.value_len = strlen(ea_value);
    ea.flags = 0;
    ASSERT_OK(nxfs_set_ea(&tv.vol, "/ea_test.txt", &ea));

    nxfs_ea_t ea_out;
    memset(&ea_out, 0, sizeof(ea_out));
    ea_out.value = calloc(1, 256);
    ASSERT_OK(nxfs_get_ea(&tv.vol, "/ea_test.txt", "user.comment", &ea_out));
    ASSERT_EQ(ea_out.value_len, strlen(ea_value));
    ASSERT_MEM_EQ(ea_out.value, ea_value, ea_out.value_len);
    free(ea_out.value);

    ASSERT_OK(nxfs_delete_ea(&tv.vol, "/ea_test.txt", "user.comment"));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, ea, test_ea_set_get_delete, "Extended attribute set/get/delete")
