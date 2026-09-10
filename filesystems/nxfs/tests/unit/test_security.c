/*
 * test_security.c - Unit tests for security descriptors
 */
#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/security.h"
#include <string.h>

static int test_security_create(void)
{
    nxfs_security_handle_t sec;
    ASSERT_OK(nxfs_security_create(&sec, 0, 0));

    ASSERT_NOT_NULL(sec.desc);
    ASSERT_EQ(sec.owner_id, 0u);
    ASSERT_EQ(sec.group_id, 0u);

    nxfs_security_close(&sec);
    return 0;
}

static int test_security_serialize(void)
{
    nxfs_security_handle_t sec;
    ASSERT_OK(nxfs_security_create(&sec, 1000, 1000));

    uint8_t buf[4096];
    uint32_t size = sizeof(buf);
    ASSERT_OK(nxfs_security_serialize(&sec, buf, &size));
    ASSERT_GT(size, 0u);

    nxfs_security_close(&sec);
    return 0;
}

static int test_security_check_access(void)
{
    nxfs_security_handle_t sec;
    ASSERT_OK(nxfs_security_create(&sec, 0, 0));

    nxfs_bool_t allowed = NXFS_FALSE;
    ASSERT_OK(nxfs_security_check_access(&sec, 0, 0x1F, &allowed));
    ASSERT_TRUE(allowed == NXFS_TRUE);

    nxfs_security_close(&sec);
    return 0;
}

TEST_REGISTER(security, create, test_security_create, "Security descriptor create")
TEST_REGISTER(security, serialize, test_security_serialize, "Security descriptor serialize")
TEST_REGISTER(security, check_access, test_security_check_access, "Security access check")
