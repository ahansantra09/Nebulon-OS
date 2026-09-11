#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/nvl.h"
#include <string.h>

static int test_nvl_header_magic(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nvl_magic", TEST_IMG_SIZE));
    ASSERT_EQ(tv.nvl.header.magic, NVL_MAGIC);
    ASSERT_EQ(tv.nvl.header.cluster_size, NXFS_CLUSTER_SIZE);
    test_vol_cleanup(&tv);
    return 0;
}

static int test_nvl_read_write_cluster(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "nvl_rw", TEST_IMG_SIZE));

    uint8_t data[NXFS_CLUSTER_SIZE];
    uint8_t buf[NXFS_CLUSTER_SIZE];
    memset(data, 0xAB, sizeof(data));
    memset(buf, 0, sizeof(buf));

    /* Write to a data cluster (cluster > 10 are safe to use) */
    ASSERT_OK(nvl_write_cluster(&tv.nvl, 100, data));
    ASSERT_OK(nvl_read_cluster(&tv.nvl, 100, buf));
    ASSERT_MEM_EQ(buf, data, sizeof(data));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(nvl, header_magic, test_nvl_header_magic, "NVL header magic and cluster size")
TEST_REGISTER(nvl, read_write_cluster, test_nvl_read_write_cluster, "NVL cluster read/write")
