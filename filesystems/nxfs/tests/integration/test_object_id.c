#include "framework/test.h"
#include "tools/test_volume.h"
#include "nxfs/file.h"
#include <string.h>

static int test_object_id_set_get(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "int_oid", TEST_IMG_SIZE));

    nxfs_file_handle_t *fh = NULL;
    ASSERT_OK(nxfs_file_open(&tv.vol, "/oid.txt",
              NXFS_O_CREATE | NXFS_O_WRONLY, &fh));
    nxfs_file_write(fh, "oid data", 8);
    ASSERT_OK(nxfs_file_close(fh));

    nxfs_uuid_t oid;
    memset(&oid, 0, sizeof(oid));
    oid.bytes[0] = 0x12; oid.bytes[1] = 0x34;
    oid.bytes[2] = 0x56; oid.bytes[3] = 0x78;
    ASSERT_OK(nxfs_set_object_id(&tv.vol, "/oid.txt", &oid));

    nxfs_uuid_t oid_out;
    memset(&oid_out, 0, sizeof(oid_out));
    ASSERT_OK(nxfs_get_object_id(&tv.vol, "/oid.txt", &oid_out));
    ASSERT_MEM_EQ(&oid_out, &oid, sizeof(nxfs_uuid_t));

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER(integration, object_id, test_object_id_set_get, "Object ID set/get")
