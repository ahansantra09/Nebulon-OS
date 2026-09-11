#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>

static int test_crash_unmount_remount_integrity(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "crash_remount", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 10; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/crash_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        uint8_t data[256];
        test_fill_pattern(data, sizeof(data), i);
        nxfs_file_write(fh, data, sizeof(data));
        nxfs_file_close(fh);
    }

    ASSERT_OK(test_vol_remount(&tv));

    for (int i = 0; i < 10; i++) {
        char path[64], buf[256];
        snprintf(path, sizeof(path), "/crash_%d.txt", i);
        memset(buf, 0, sizeof(buf));
        ASSERT_OK(nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh));
        nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
        ASSERT_EQ(r, 256);
        uint8_t expected[256];
        test_fill_pattern(expected, sizeof(expected), i);
        ASSERT_MEM_EQ(buf, expected, 256);
        nxfs_file_close(fh);
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_crash_repair_after_remount(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "crash_repair", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    for (int i = 0; i < 5; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/repair_%d.txt", i);
        ASSERT_OK(nxfs_file_open(&tv.vol, path,
                  NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
        nxfs_file_write(fh, "repair data", 11);
        nxfs_file_close(fh);
    }

    ASSERT_OK(test_vol_remount(&tv));

    nxfs_repair_report_t report;
    ASSERT_OK(nxfs_repair_check(&tv.vol, 0, &report));
    ASSERT_EQ(report.total_errors, 0u);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_crash_journal_recovery(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "crash_journal", TEST_IMG_SIZE));

    nxfs_txid_t txid;
    ASSERT_OK(nxfs_journal_begin(&tv.vol, &txid));
    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/journal.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "journal data", 12);
    nxfs_file_close(fh);
    ASSERT_OK(nxfs_journal_commit(&tv.vol, txid));

    ASSERT_OK(test_vol_remount(&tv));

    char buf[32];
    memset(buf, 0, sizeof(buf));
    ASSERT_OK(nxfs_file_open(&tv.vol, "/journal.txt", NXFS_O_RDONLY, &fh));
    nxfs_ssize_t r = nxfs_file_read(fh, buf, sizeof(buf));
    ASSERT_EQ(r, 12);
    ASSERT_MEM_EQ(buf, "journal data", 12);
    nxfs_file_close(fh);

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(crash, remount_integrity, test_crash_unmount_remount_integrity, "Data integrity after remount")
TEST_REGISTER_SLOW(crash, repair_after_remount, test_crash_repair_after_remount, "Repair check after remount")
TEST_REGISTER_SLOW(crash, journal_recovery, test_crash_journal_recovery, "Journal recovery after remount")
