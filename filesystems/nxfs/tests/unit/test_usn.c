#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/usn.h"
#include <string.h>

static int test_usn_header_magic(void)
{
    nxfs_usn_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = USN_MAGIC;
    ASSERT_EQ(hdr.magic, USN_MAGIC);
    return 0;
}

static int test_usn_reason_flags(void)
{
    ASSERT_TRUE(USN_REASON_DATA_OVERWRITE == 0x00000001);
    ASSERT_TRUE(USN_REASON_FILE_CREATE == 0x00020000);
    ASSERT_TRUE(USN_REASON_FILE_DELETE == 0x00040000);
    ASSERT_TRUE(USN_REASON_CLOSE == 0x80000000);
    return 0;
}

TEST_REGISTER(usn, header_magic, test_usn_header_magic, "USN header magic constant")
TEST_REGISTER(usn, reason_flags, test_usn_reason_flags, "USN reason flag constants")
