#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/repair.h"
#include <string.h>

static int test_defrag_info(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_defrag", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/defrag.bin",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    uint8_t data[4096];
    memset(data, 0x42, sizeof(data));
    nxfs_file_write(fh, data, sizeof(data));
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_frag_report_t frag;
    ASSERT_OK(nxfs_defrag_info(&tv.vol, "/defrag.bin", &frag));
    ASSERT_TRUE(frag.extent_count >= 1);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, defrag, test_defrag_info, "Defragmentation info query")
