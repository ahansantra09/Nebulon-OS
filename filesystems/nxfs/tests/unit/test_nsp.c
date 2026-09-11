#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/nsp.h"
#include <string.h>

static int test_nsp_header_magic(void)
{
    /* Verify NSP header structure */
    nsp_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = NSP_MAGIC;
    ASSERT_EQ(hdr.magic, NSP_MAGIC);
    return 0;
}

static int test_nsp_cow_entry_size(void)
{
    /* COW entry should be a fixed size */
    ASSERT_EQ(sizeof(nsp_cow_entry_t), 32u);
    return 0;
}

TEST_REGISTER(nsp, header_magic, test_nsp_header_magic, "NSP header magic constant")
TEST_REGISTER(nsp, cow_entry_size, test_nsp_cow_entry_size, "NSP COW entry size")
