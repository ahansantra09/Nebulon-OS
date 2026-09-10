/*
 * test_volume.c - Test volume utilities implementation
 */

#include "test_volume.h"
#include "../../tools/file_backend.h"
#include "../framework/test.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>

int test_create_image(const char *path, uint64_t size)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    close(fd);
    return 0;
}

int test_vol_init(test_vol_t *tv, const char *name, uint64_t size)
{
    memset(tv, 0, sizeof(*tv));
    mkdir(TEST_IMG_DIR, 0755);
    snprintf(tv->path, sizeof(tv->path), "%s/%s.img", TEST_IMG_DIR, name);

    if (test_create_image(tv->path, size) != 0)
        return -1;

    if (nxfs_file_backend_open(&tv->dev, tv->path, 0, NXFS_SECTOR_SIZE) != NXFS_OK)
        return -1;

    if (nxfs_format_quick(&tv->dev, 0, "TEST") != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    if (nvl_open(&tv->nvl, &tv->dev, 0) != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    if (nxfs_mount(&tv->vol, &tv->nvl) != NXFS_OK) {
        nvl_close(&tv->nvl);
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    tv->is_mounted = 1;
    return 0;
}

int test_vol_init_opts(test_vol_t *tv, const char *name, uint64_t size,
                       nxfs_format_options_t *opts)
{
    memset(tv, 0, sizeof(*tv));
    mkdir(TEST_IMG_DIR, 0755);
    snprintf(tv->path, sizeof(tv->path), "%s/%s.img", TEST_IMG_DIR, name);

    if (test_create_image(tv->path, size) != 0)
        return -1;

    if (nxfs_file_backend_open(&tv->dev, tv->path, 0, NXFS_SECTOR_SIZE) != NXFS_OK)
        return -1;

    if (nxfs_format(&tv->dev, 0, opts) != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    if (nvl_open(&tv->nvl, &tv->dev, 0) != NXFS_OK) {
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    if (nxfs_mount(&tv->vol, &tv->nvl) != NXFS_OK) {
        nvl_close(&tv->nvl);
        nxfs_file_backend_close(&tv->dev);
        return -1;
    }

    tv->is_mounted = 1;
    return 0;
}

void test_vol_cleanup(test_vol_t *tv)
{
    if (!tv) return;
    if (tv->is_mounted) {
        nxfs_unmount(&tv->vol);
        tv->is_mounted = 0;
    }
    nvl_close(&tv->nvl);
    nxfs_file_backend_close(&tv->dev);
    if (tv->path[0])
        unlink(tv->path);
}

int test_vol_remount(test_vol_t *tv)
{
    if (tv->is_mounted) {
        nxfs_unmount(&tv->vol);
        tv->is_mounted = 0;
    }
    nvl_close(&tv->nvl);

    if (nvl_open(&tv->nvl, &tv->dev, 0) != NXFS_OK)
        return -1;
    if (nxfs_mount(&tv->vol, &tv->nvl) != NXFS_OK) {
        nvl_close(&tv->nvl);
        return -1;
    }
    tv->is_mounted = 1;
    return 0;
}

int test_vol_flush(test_vol_t *tv)
{
    if (!tv || !tv->is_mounted) return -1;
    if (tv->vol.cache) nxfs_cache_flush(tv->vol.cache);
    if (tv->vol.bitmap) nxfs_bitmap_flush(tv->vol.bitmap);
    if (tv->vol.journal) njn_flush(tv->vol.journal);
    return 0;
}

int test_vol_validate(test_vol_t *tv, nxfs_repair_report_t *report)
{
    if (!tv || !report || !tv->is_mounted) return -1;
    memset(report, 0, sizeof(*report));
    return nxfs_repair_check(&tv->vol, NXFS_REPAIR_AUTO_FIX, report);
}

int test_create_file(test_vol_t *tv, const char *path,
                     const void *data, uint32_t size)
{
    nxfs_file_handle_t *fh = NULL;
    nxfs_status_t st = nxfs_file_open(&tv->vol, path,
                                       NXFS_O_CREATE | NXFS_O_WRONLY, &fh);
    if (st != NXFS_OK) return (int)st;
    if (data && size > 0) {
        st = nxfs_file_write(fh, data, size);
        if (st != NXFS_OK) {
            nxfs_file_close(fh);
            return (int)st;
        }
    }
    return (int)nxfs_file_close(fh);
}

int test_read_file(test_vol_t *tv, const char *path,
                   void *buf, uint32_t size)
{
    nxfs_file_handle_t *fh = NULL;
    nxfs_status_t st = nxfs_file_open(&tv->vol, path, NXFS_O_RDONLY, &fh);
    if (st != NXFS_OK) return (int)st;
    nxfs_ssize_t rd = nxfs_file_read(fh, buf, size);
    nxfs_file_close(fh);
    return (int)rd;
}

int test_mkdir_p(test_vol_t *tv, const char *path)
{
    return (int)nxfs_dir_create(&tv->vol, path, 0);
}

void test_cleanup_all_images(void)
{
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", TEST_IMG_DIR);
    system(cmd);
}

int test_suite_setup(test_vol_t *tv, const char *test_name)
{
    return test_vol_init(tv, test_name, TEST_IMG_SIZE);
}

void test_suite_teardown(test_vol_t *tv)
{
    test_vol_cleanup(tv);
}
