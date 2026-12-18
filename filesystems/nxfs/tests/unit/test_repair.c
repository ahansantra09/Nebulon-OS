#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/repair.h"
#include <string.h>

static int test_repair_check_clean(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "repair_clean", TEST_IMG_SIZE));

    nxfs_repair_report_t report;
    ASSERT_OK(nxfs_repair_check(&tv.vol, 0, &report));
    ASSERT_EQ(report.total_errors, 0u);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_repair_check_with_files(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "repair_files", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    char path[64];
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof(path), "/check_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "check data", 10);
        ASSERT_OK(nxfs_file_close(fh));
    }

    nxfs_repair_report_t report;
    ASSERT_OK(nxfs_repair_check(&tv.vol, 0, &report));
    ASSERT_EQ(report.total_errors, 0u);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_repair_report_struct(void)
{
    nxfs_repair_report_t report;
    memset(&report, 0, sizeof(report));
    ASSERT_EQ(report.total_errors, 0u);
    ASSERT_EQ(report.total_fixed, 0u);
    return 0;
}

TEST_REGISTER(repair, check_clean, test_repair_check_clean, "Repair check on clean volume")
TEST_REGISTER(repair, check_with_files, test_repair_check_with_files, "Repair check after file creation")
TEST_REGISTER(repair, report_struct, test_repair_report_struct, "Repair report struct initialization")
