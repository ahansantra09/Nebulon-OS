/*
 * test_volume.h - Test volume setup/teardown utilities
 */

#ifndef NXFS_TEST_VOLUME_H
#define NXFS_TEST_VOLUME_H

#include "nxfs/nxfs.h"
#include "nxfs/nvl.h"
#include "nxfs/file.h"
#include "nxfs/dir.h"
#include "nxfs/bitmap.h"
#include "nxfs/format.h"
#include "nxfs/repair.h"

#define TEST_IMG_SIZE   (64 * 1024 * 1024)  /* 64 MB test image */
#define TEST_IMG_SIZE_LARGE (256 * 1024 * 1024)  /* 256 MB for stress */
#define TEST_IMG_DIR    "/tmp/nxfs_test_imgs"

typedef struct {
    nxfs_block_device_t  dev;
    nvl_volume_t         nvl;
    nxfs_volume_t        vol;
    char                 path[256];
    int                  is_mounted;
} test_vol_t;

/* Create a test image file of the given size */
int test_create_image(const char *path, uint64_t size);

/* Initialize a test volume: create image, open backend, format, mount */
int test_vol_init(test_vol_t *tv, const char *name, uint64_t size);

/* Initialize with specific format options */
int test_vol_init_opts(test_vol_t *tv, const char *name, uint64_t size,
                       nxfs_format_options_t *opts);

/* Teardown: unmount, close, delete image */
void test_vol_cleanup(test_vol_t *tv);

/* Remount (close then reopen) */
int test_vol_remount(test_vol_t *tv);

/* Flush all pending writes */
int test_vol_flush(test_vol_t *tv);

/* Validate filesystem integrity using repair tool */
int test_vol_validate(test_vol_t *tv, nxfs_repair_report_t *report);

/* Create a file with known content */
int test_create_file(test_vol_t *tv, const char *path,
                     const void *data, uint32_t size);

/* Read file and verify content */
int test_read_file(test_vol_t *tv, const char *path,
                   void *buf, uint32_t size);

/* Create directory recursively */
int test_mkdir_p(test_vol_t *tv, const char *path);

/* Clean up all test images */
void test_cleanup_all_images(void);

/* Setup/teardown for test suites */
int test_suite_setup(test_vol_t *tv, const char *test_name);
void test_suite_teardown(test_vol_t *tv);

#endif /* NXFS_TEST_VOLUME_H */
