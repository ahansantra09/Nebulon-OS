#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

static int test_workload_os_install(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_os", TEST_IMG_SIZE_LARGE));

    const char *dirs[] = {"/bin", "/lib", "/etc", "/usr", "/var", "/tmp", "/home"};
    for (int i = 0; i < 7; i++)
        nxfs_dir_create(&tv.vol, dirs[i], 0);

    nxfs_file_handle_t *fh = NULL;
    const char *files[] = {
        "/bin/ls", "/bin/cat", "/bin/mv", "/bin/cp",
        "/lib/libc.so", "/lib/libm.so", "/lib/libpthread.so",
        "/etc/passwd", "/etc/hosts", "/etc/fstab",
        "/usr/bin/gcc", "/usr/bin/python", "/usr/bin/vim"
    };
    for (int i = 0; i < 13; i++) {
        if (nxfs_file_open(&tv.vol, files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[512];
            test_fill_pattern(data, sizeof(data), i * 100);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    for (int i = 0; i < 13; i++) {
        char buf[512];
        memset(buf, 0, sizeof(buf));
        if (nxfs_file_open(&tv.vol, files[i], NXFS_O_RDONLY, &fh) == NXFS_OK) {
            nxfs_file_read(fh, buf, sizeof(buf));
            nxfs_file_close(fh);
            uint8_t expected[512];
            test_fill_pattern(expected, sizeof(expected), i * 100);
            ASSERT_MEM_EQ(buf, expected, sizeof(expected));
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_workload_compile_project(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_compile", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/src", 0);
    nxfs_dir_create(&tv.vol, "/build", 0);
    nxfs_dir_create(&tv.vol, "/include", 0);

    nxfs_file_handle_t *fh = NULL;
    const char *src_files[] = {
        "/src/main.c", "/src/utils.c", "/src/parser.c",
        "/include/utils.h", "/include/parser.h"
    };
    for (int i = 0; i < 5; i++) {
        if (nxfs_file_open(&tv.vol, src_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[2048];
            test_fill_pattern(data, sizeof(data), i * 200);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    const char *obj_files[] = {
        "/build/main.o", "/build/utils.o", "/build/parser.o"
    };
    for (int i = 0; i < 3; i++) {
        if (nxfs_file_open(&tv.vol, obj_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[4096];
            test_fill_pattern(data, sizeof(data), i * 300);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    if (nxfs_file_open(&tv.vol, "/build/project",
        NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
        uint8_t data[8192];
        test_fill_pattern(data, sizeof(data), 0xBEEF);
        nxfs_file_write(fh, data, sizeof(data));
        nxfs_file_close(fh);
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_workload_database(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_db", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/db", 0);
    nxfs_dir_create(&tv.vol, "/db/tables", 0);
    nxfs_dir_create(&tv.vol, "/db/index", 0);
    nxfs_dir_create(&tv.vol, "/db/log", 0);

    nxfs_file_handle_t *fh = NULL;
    const char *db_files[] = {
        "/db/tables/users.dat", "/db/tables/orders.dat",
        "/db/index/users_idx.dat", "/db/index/orders_idx.dat",
        "/db/log/transaction.log"
    };
    for (int i = 0; i < 5; i++) {
        if (nxfs_file_open(&tv.vol, db_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = (i == 4) ? 8192 : 4096;
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 500);
                nxfs_file_write(fh, data, sz);
                free(data);
            }
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_workload_git_repo(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_git", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/repo", 0);
    nxfs_dir_create(&tv.vol, "/repo/.git", 0);
    nxfs_dir_create(&tv.vol, "/repo/.git/objects", 0);
    nxfs_dir_create(&tv.vol, "/repo/.git/refs", 0);
    nxfs_dir_create(&tv.vol, "/repo/src", 0);

    nxfs_file_handle_t *fh = NULL;
    const char *git_files[] = {
        "/repo/.git/HEAD", "/repo/.git/config",
        "/repo/src/main.c", "/repo/src/lib.c", "/repo/README.md"
    };
    for (int i = 0; i < 5; i++) {
        if (nxfs_file_open(&tv.vol, git_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[1024];
            test_fill_pattern(data, sizeof(data), i * 42);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

static int test_workload_vm_image(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_vm", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/vm", 0);

    nxfs_file_handle_t *fh = NULL;
    const char *vm_files[] = {
        "/vm/disk.qcow2", "/vm/snapshot1.qcow2"
    };
    for (int i = 0; i < 2; i++) {
        if (nxfs_file_open(&tv.vol, vm_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = 32 * 1024;
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 999);
                size_t written = 0;
                while (written < sz) {
                    size_t chunk = sz - written;
                    if (chunk > 4096) chunk = 4096;
                    nxfs_file_write(fh, data + written, chunk);
                    written += chunk;
                }
                free(data);
            }
            nxfs_file_close(fh);
        }
    }

    test_vol_cleanup(&tv);
    return 0;
}

TEST_REGISTER_SLOW(workloads, os_install, test_workload_os_install, "Simulated OS install workload")
TEST_REGISTER_SLOW(workloads, compile, test_workload_compile_project, "Simulated compile workload")
TEST_REGISTER_SLOW(workloads, database, test_workload_database, "Simulated database workload")
TEST_REGISTER_SLOW(workloads, git_repo, test_workload_git_repo, "Simulated git repository workload")
TEST_REGISTER_SLOW(workloads, vm_image, test_workload_vm_image, "Simulated VM image workload")
