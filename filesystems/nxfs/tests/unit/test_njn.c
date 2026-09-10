/*
 * test_njn.c - Unit tests for journal (NJN)
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/njn.h"
#include <string.h>

static int test_journal_flush(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "jn_flush", TEST_IMG_SIZE));

    ASSERT_NOT_NULL(tv.vol.journal);
    ASSERT_OK(njn_flush(tv.vol.journal));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_journal_commit(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "jn_commit", TEST_IMG_SIZE));

    nxfs_txid_t txid;
    ASSERT_OK(nxfs_journal_begin(&tv.vol, &txid));
    ASSERT_OK(nxfs_journal_record_mft(&tv.vol, txid, NXFS_ROOT_DIR_MFT));
    ASSERT_OK(nxfs_journal_commit(&tv.vol, txid));

    ASSERT_OK(njn_flush(tv.vol.journal));
    test_vol_cleanup(&tv);
    return 0;
}

static int test_journal_multiple_transactions(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "jn_multi", TEST_IMG_SIZE));

    for (int i = 0; i < 10; i++) {
        nxfs_txid_t txid;
        ASSERT_OK(nxfs_journal_begin(&tv.vol, &txid));
        ASSERT_OK(nxfs_journal_record_mft(&tv.vol, txid, NXFS_ROOT_DIR_MFT));
        ASSERT_OK(nxfs_journal_commit(&tv.vol, txid));
    }

    ASSERT_OK(njn_flush(tv.vol.journal));
    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(njn, flush, test_journal_flush, "Journal flush")
TEST_REGISTER(njn, commit, test_journal_commit, "Journal single commit")
TEST_REGISTER(njn, multiple, test_journal_multiple_transactions, "Journal multiple transactions")
