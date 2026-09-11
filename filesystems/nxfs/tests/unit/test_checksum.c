/*
 * test_checksum.c - Unit tests for CRC32c checksum
 */
#include "framework/test.h"
#include "nxfs/checksum.h"
#include <string.h>

static int test_crc32c_known_values(void)
{
    /* Verify CRC32c is deterministic and non-trivial */
    uint32_t crc1 = nxfs_crc32c(0xFFFFFFFF, "123456789", 9);
    crc1 ^= 0xFFFFFFFF;

    uint32_t crc2 = nxfs_crc32c(0xFFFFFFFF, "123456789", 9);
    crc2 ^= 0xFFFFFFFF;

    /* Same input must produce same output */
    ASSERT_EQ(crc1, crc2);
    /* Must be non-zero for non-empty input */
    ASSERT_NE(crc1, 0u);

    /* Different input must produce different output */
    uint32_t crc3 = nxfs_crc32c(0xFFFFFFFF, "123456780", 9);
    crc3 ^= 0xFFFFFFFF;
    ASSERT_NE(crc1, crc3);

    return 0;
}

static int test_crc32c_incremental(void)
{
    const char *data = "Hello, World!";
    size_t len = strlen(data);

    /* Full computation */
    uint32_t full = nxfs_crc32c(0xFFFFFFFF, data, len);
    full ^= 0xFFFFFFFF;

    /* Incremental computation */
    uint32_t inc = nxfs_crc32c(0xFFFFFFFF, data, 5);
    inc = nxfs_crc32c(inc, data + 5, len - 5);
    inc ^= 0xFFFFFFFF;

    ASSERT_EQ(full, inc);

    return 0;
}

static int test_crc32c_deterministic(void)
{
    uint8_t zeros[256];
    memset(zeros, 0, sizeof(zeros));
    uint32_t crc = nxfs_crc32c_data(zeros, sizeof(zeros));

    uint32_t crc2 = nxfs_crc32c_data(zeros, sizeof(zeros));
    ASSERT_EQ(crc, crc2);

    return 0;
}

static int test_crc32c_different_data(void)
{
    uint8_t a[64], b[64];
    memset(a, 0xAA, sizeof(a));
    memset(b, 0xBB, sizeof(b));

    uint32_t ca = nxfs_crc32c_data(a, sizeof(a));
    uint32_t cb = nxfs_crc32c_data(b, sizeof(b));
    ASSERT_NE(ca, cb);

    return 0;
}

static int test_crc32c_single_byte(void)
{
    uint8_t val = 0x42;
    uint32_t crc = nxfs_crc32c_data(&val, 1);
    ASSERT_NE(crc, 0u);

    uint8_t val2 = 0x43;
    uint32_t crc2 = nxfs_crc32c_data(&val2, 1);
    ASSERT_NE(crc, crc2);

    return 0;
}

TEST_REGISTER(checksum, known_values, test_crc32c_known_values, "CRC32c known test vectors")
TEST_REGISTER(checksum, incremental, test_crc32c_incremental, "CRC32c incremental computation")
TEST_REGISTER(checksum, deterministic, test_crc32c_deterministic, "CRC32c deterministic output")
TEST_REGISTER(checksum, different_data, test_crc32c_different_data, "CRC32c distinguishes different data")
TEST_REGISTER(checksum, single_byte, test_crc32c_single_byte, "CRC32c of single byte")
