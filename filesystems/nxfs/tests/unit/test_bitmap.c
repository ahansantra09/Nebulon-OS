/*
 * test_bitmap.c - Unit tests for bitmap allocator
 */
#include "framework/test.h"
#include "tools/test_volume.h"

static int test_bitmap_alloc_returns_unique(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_uniq", TEST_IMG_SIZE));

    uint64_t indices[100];
    for (int i = 0; i < 100; i++) {
        ASSERT_OK(nxfs_bitmap_alloc(tv.vol.bitmap, &indices[i]));
    }
    for (int i = 0; i < 100; i++) {
        for (int j = i + 1; j < 100; j++) {
            ASSERT_NE(indices[i], indices[j]);
        }
        ASSERT_TRUE(nxfs_bitmap_is_used(tv.vol.bitmap, indices[i]));
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_bitmap_free_and_realloc(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_free", TEST_IMG_SIZE));

    uint64_t idx;
    ASSERT_OK(nxfs_bitmap_alloc(tv.vol.bitmap, &idx));
    ASSERT_TRUE(nxfs_bitmap_is_used(tv.vol.bitmap, idx));
    ASSERT_OK(nxfs_bitmap_free(tv.vol.bitmap, idx));
    ASSERT_FALSE(nxfs_bitmap_is_used(tv.vol.bitmap, idx));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_bitmap_count_free(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_count", TEST_IMG_SIZE));

    uint64_t free_before = nxfs_bitmap_count_free(tv.vol.bitmap);
    ASSERT_GT(free_before, 0u);

    uint64_t idx;
    ASSERT_OK(nxfs_bitmap_alloc(tv.vol.bitmap, &idx));
    uint64_t free_after = nxfs_bitmap_count_free(tv.vol.bitmap);
    ASSERT_EQ(free_after, free_before - 1);

    ASSERT_OK(nxfs_bitmap_free(tv.vol.bitmap, idx));
    ASSERT_EQ(nxfs_bitmap_count_free(tv.vol.bitmap), free_before);

    test_vol_cleanup(&tv);
    return 0;
}

static int test_bitmap_mark_used_free(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_mark", TEST_IMG_SIZE));

    uint64_t idx;
    ASSERT_OK(nxfs_bitmap_alloc(tv.vol.bitmap, &idx));
    ASSERT_TRUE(nxfs_bitmap_is_used(tv.vol.bitmap, idx));

    ASSERT_OK(nxfs_bitmap_mark_free(tv.vol.bitmap, idx));
    ASSERT_FALSE(nxfs_bitmap_is_used(tv.vol.bitmap, idx));

    ASSERT_OK(nxfs_bitmap_mark_used(tv.vol.bitmap, idx));
    ASSERT_TRUE(nxfs_bitmap_is_used(tv.vol.bitmap, idx));

    test_vol_cleanup(&tv);
    return 0;
}

static int test_bitmap_contiguous_alloc(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_contig", TEST_IMG_SIZE));

    uint64_t first = 0;
    ASSERT_OK(nxfs_bitmap_alloc_contiguous(tv.vol.bitmap, 4, &first));
    ASSERT_GT(first, 0u);

    for (uint64_t i = first; i < first + 4; i++) {
        ASSERT_TRUE(nxfs_bitmap_is_used(tv.vol.bitmap, i));
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_bitmap_flush(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "bmp_flush", TEST_IMG_SIZE));

    uint64_t idx;
    ASSERT_OK(nxfs_bitmap_alloc(tv.vol.bitmap, &idx));
    ASSERT_OK(nxfs_bitmap_flush(tv.vol.bitmap));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(bitmap, alloc_unique, test_bitmap_alloc_returns_unique, "Bitmap alloc returns unique indices")
TEST_REGISTER(bitmap, free_realloc, test_bitmap_free_and_realloc, "Bitmap free and realloc")
TEST_REGISTER(bitmap, count_free, test_bitmap_count_free, "Bitmap count_free accuracy")
TEST_REGISTER(bitmap, mark_used_free, test_bitmap_mark_used_free, "Bitmap mark_used/mark_free")
TEST_REGISTER(bitmap, contiguous, test_bitmap_contiguous_alloc, "Bitmap contiguous allocation")
TEST_REGISTER(bitmap, flush, test_bitmap_flush, "Bitmap flush to disk")
