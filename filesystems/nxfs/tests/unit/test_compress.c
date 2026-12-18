/*
 * test_compress.c - Unit tests for compression engine
 */
#include "framework/test.h"
#include "nxfs/compress.h"
#include <string.h>

static int test_compress_decompress_roundtrip(void)
{
    uint8_t input[4096], compressed[8192], decompressed[4096];

    for (int i = 0; i < 4096; i++)
        input[i] = (uint8_t)(i % 4);

    uint32_t comp_size = nxfs_compress_cluster(input, sizeof(input),
                                                compressed, sizeof(compressed));
    ASSERT_GT(comp_size, 0u);
    ASSERT_LT(comp_size, sizeof(input));

    uint32_t decomp_size = nxfs_decompress_cluster(compressed, comp_size,
                                                    decompressed, sizeof(decompressed));
    ASSERT_EQ(decomp_size, sizeof(input));
    ASSERT_MEM_EQ(decompressed, input, sizeof(input));

    return 0;
}

static int test_compress_highly_compressible(void)
{
    uint8_t input[4096], compressed[8192], decompressed[4096];
    memset(input, 0x42, sizeof(input));

    uint32_t comp_size = nxfs_compress_cluster(input, sizeof(input),
                                                compressed, sizeof(compressed));
    ASSERT_GT(comp_size, 0u);
    /* Highly compressible data should compress significantly */
    ASSERT_LT(comp_size, sizeof(input) / 2);

    uint32_t decomp_size = nxfs_decompress_cluster(compressed, comp_size,
                                                    decompressed, sizeof(decompressed));
    ASSERT_EQ(decomp_size, sizeof(input));
    ASSERT_MEM_EQ(decompressed, input, sizeof(input));

    return 0;
}

static int test_compress_random_data(void)
{
    uint8_t input[4096], compressed[8192], decompressed[4096];
    uint32_t state = 0xDEADBEEF;
    for (int i = 0; i < 4096; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        input[i] = (uint8_t)(state & 0xFF);
    }

    uint32_t comp_size = nxfs_compress_cluster(input, sizeof(input),
                                                compressed, sizeof(compressed));
    /* Random data may not compress - just verify the roundtrip if it does */
    if (comp_size > 0 && comp_size < sizeof(input)) {
        uint32_t decomp_size = nxfs_decompress_cluster(compressed, comp_size,
                                                        decompressed, sizeof(decompressed));
        ASSERT_EQ(decomp_size, sizeof(input));
        ASSERT_MEM_EQ(decompressed, input, sizeof(input));
    }

    return 0;
}

static int test_compress_empty(void)
{
    uint8_t input[1] = {0};
    uint8_t compressed[256], decompressed[256];

    uint32_t comp_size = nxfs_compress_cluster(input, 0,
                                                compressed, sizeof(compressed));
    /* Compressing empty data should still produce valid output */
    if (comp_size > 0) {
        uint32_t decomp_size = nxfs_decompress_cluster(compressed, comp_size,
                                                        decompressed, sizeof(decompressed));
        ASSERT_EQ(decomp_size, 0u);
    }

    return 0;
}

static int test_is_compressed(void)
{
    uint8_t data[32];
    memset(data, 0, sizeof(data));
    /* Random data that is not compressed should return false */
    ASSERT_FALSE(nxfs_is_compressed(data, sizeof(data)));

    return 0;
}

TEST_REGISTER(compress, roundtrip, test_compress_decompress_roundtrip, "Compress/decompress roundtrip")
TEST_REGISTER(compress, compressible, test_compress_highly_compressible, "Highly compressible data")
TEST_REGISTER(compress, random, test_compress_random_data, "Random data compress/decompress")
TEST_REGISTER(compress, empty, test_compress_empty, "Compress empty data")
TEST_REGISTER(compress, is_compressed, test_is_compressed, "is_compressed detection")
