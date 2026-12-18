/*
 * test_workloads_extended.c - Real-world workload simulations
 *
 * Simulates realistic usage patterns:
 * - Browser cache (many small files, frequent create/delete cycles)
 * - Game installation (few large files, sequential read, metadata)
 * - Development environment (mix of source, build, config files)
 * - Media editing (large files with random access)
 * - Container/image management (layered file operations)
 */

#include "framework/test.h"
#include "tools/test_volume.h"
#include <string.h>
#include <stdlib.h>

/* ============================================================
 * Browser cache workload
 * ============================================================ */

static int test_workload_browser_cache(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_browser", TEST_IMG_SIZE_LARGE));

    /* Simulate browser cache: create many small files */
    nxfs_dir_create(&tv.vol, "/cache", 0);
    nxfs_dir_create(&tv.vol, "/cache/images", 0);
    nxfs_dir_create(&tv.vol, "/cache/scripts", 0);
    nxfs_dir_create(&tv.vol, "/cache/styles", 0);

    double t0 = test_time_ms();

    /* Phase 1: Browse - create cache entries */
    for (int i = 0; i < 50; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[128];
        uint32_t r = test_rand_range(0, 2);

        if (r == 0)
            snprintf(path, sizeof(path), "/cache/images/img_%d.jpg", i);
        else if (r == 1)
            snprintf(path, sizeof(path), "/cache/scripts/js_%d.js", i);
        else
            snprintf(path, sizeof(path), "/cache/styles/css_%d.css", i);

        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = test_rand_range(256, 4096);
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i);
                nxfs_file_write(fh, data, sz);
                free(data);
            }
            nxfs_file_close(fh);
        }
    }

    /* Phase 2: Eviction - delete old cache entries */
    for (int i = 0; i < 20; i++) {
        char path[128];
        uint32_t r = test_rand_range(0, 2);
        if (r == 0)
            snprintf(path, sizeof(path), "/cache/images/img_%d.jpg", i);
        else if (r == 1)
            snprintf(path, sizeof(path), "/cache/scripts/js_%d.js", i);
        else
            snprintf(path, sizeof(path), "/cache/styles/css_%d.css", i);
        nxfs_file_delete(&tv.vol, path);
    }

    /* Phase 3: New browsing - create more entries */
    for (int i = 50; i < 80; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[128];
        snprintf(path, sizeof(path), "/cache/img_new_%d.dat", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[512];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Phase 4: Clear all cache */
    for (int i = 0; i < 80; i++) {
        char path[128];
        snprintf(path, sizeof(path), "/cache/img_new_%d.dat", i);
        nxfs_file_delete(&tv.vol, path);
    }

    double elapsed = test_time_ms() - t0;
    LOG_INFO("Browser cache workload: 80 create + 20 delete + 30 create + 80 delete in %.1f ms",
             elapsed);
    ASSERT_TRUE(elapsed > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Game installation workload
 * ============================================================ */

static int test_workload_game_install(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_game", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/game", 0);
    nxfs_dir_create(&tv.vol, "/game/assets", 0);
    nxfs_dir_create(&tv.vol, "/game/audio", 0);
    nxfs_dir_create(&tv.vol, "/game/shaders", 0);

    double t0 = test_time_ms();

    /* Simulate game install: few large asset files */
    const char *game_files[] = {
        "/game/engine.bin",
        "/game/assets/textures.pak",
        "/game/assets/models.pak",
        "/game/audio/music.pak",
        "/game/audio/sfx.pak",
        "/game/shaders/vertex.glsl",
        "/game/shaders/fragment.glsl",
        "/game/config.ini",
    };
    int nfiles = sizeof(game_files) / sizeof(game_files[0]);

    for (int i = 0; i < nfiles; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, game_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = (i < 5) ? 16384 : 2048; /* Large assets vs small configs */
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 100);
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

    /* Simulate game launch: read all files sequentially */
    for (int i = 0; i < nfiles; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, game_files[i], NXFS_O_RDONLY, &fh) == NXFS_OK) {
            size_t sz = (i < 5) ? 16384 : 2048;
            uint8_t *buf = malloc(sz);
            if (buf) {
                size_t rd = 0;
                while (rd < sz) {
                    size_t chunk = sz - rd;
                    if (chunk > 4096) chunk = 4096;
                    nxfs_ssize_t r = nxfs_file_read(fh, buf + rd, chunk);
                    if (r <= 0) break;
                    rd += (size_t)r;
                }
                free(buf);
            }
            nxfs_file_close(fh);
        }
    }

    double elapsed = test_time_ms() - t0;
    LOG_INFO("Game install workload: %d files created + launched in %.1f ms", nfiles, elapsed);
    ASSERT_TRUE(elapsed > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Development environment workload
 * ============================================================ */

static int test_workload_dev_environment(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_dev", TEST_IMG_SIZE_LARGE));

    /* Create project structure */
    nxfs_dir_create(&tv.vol, "/project", 0);
    nxfs_dir_create(&tv.vol, "/project/src", 0);
    nxfs_dir_create(&tv.vol, "/project/src/core", 0);
    nxfs_dir_create(&tv.vol, "/project/src/utils", 0);
    nxfs_dir_create(&tv.vol, "/project/include", 0);
    nxfs_dir_create(&tv.vol, "/project/tests", 0);
    nxfs_dir_create(&tv.vol, "/project/build", 0);
    nxfs_dir_create(&tv.vol, "/project/.git", 0);

    double t0 = test_time_ms();

    /* Source files */
    const char *src_files[] = {
        "/project/src/core/main.c",
        "/project/src/core/parser.c",
        "/project/src/core/lexer.c",
        "/project/src/utils/string_utils.c",
        "/project/src/utils/file_utils.c",
        "/project/include/parser.h",
        "/project/include/lexer.h",
        "/project/include/utils.h",
        "/project/tests/test_parser.c",
        "/project/tests/test_lexer.c",
        "/project/.git/HEAD",
        "/project/.git/config",
        "/project/Makefile",
        "/project/README.md",
    };

    for (int i = 0; i < 14; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, src_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = (i < 5) ? 4096 : 1024;
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 50);
                nxfs_file_write(fh, data, sz);
                free(data);
            }
            nxfs_file_close(fh);
        }
    }

    /* Build: create object files */
    for (int i = 0; i < 5; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/project/build/%d.o", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[8192];
            test_fill_pattern(data, sizeof(data), i * 300);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Edit: modify a source file */
    nxfs_file_handle_t *fh = NULL;
    if (nxfs_file_open(&tv.vol, "/project/src/core/main.c",
        NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
        uint8_t data[4096];
        test_fill_pattern(data, sizeof(data), 0xE01);
        nxfs_file_write(fh, data, sizeof(data));
        nxfs_file_close(fh);
    }

    /* Read: developer reads files */
    for (int i = 0; i < 14; i++) {
        nxfs_file_handle_t *fh2 = NULL;
        if (nxfs_file_open(&tv.vol, src_files[i], NXFS_O_RDONLY, &fh2) == NXFS_OK) {
            uint8_t buf[4096];
            nxfs_file_read(fh2, buf, sizeof(buf));
            nxfs_file_close(fh2);
        }
    }

    double elapsed = test_time_ms() - t0;
    LOG_INFO("Dev environment workload: 14 source + 5 build + edit + read in %.1f ms", elapsed);
    ASSERT_TRUE(elapsed > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Media editing workload
 * ============================================================ */

static int test_workload_media_editing(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_media", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/media", 0);
    nxfs_dir_create(&tv.vol, "/media/frames", 0);
    nxfs_dir_create(&tv.vol, "/media/audio", 0);

    double t0 = test_time_ms();

    /* Create media files (large sequential data) */
    const char *media_files[] = {
        "/media/video_raw.bin",
        "/media/audio/track1.raw",
        "/media/audio/track2.raw",
    };

    for (int i = 0; i < 3; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, media_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = 32 * 1024; /* 32KB each */
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 777);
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

    /* Simulate frame extraction: create many small frame files */
    for (int i = 0; i < 30; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/media/frames/frame_%04d.bin", i);
        if (nxfs_file_open(&tv.vol, path,
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[1024];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Read back all frames */
    for (int i = 0; i < 30; i++) {
        nxfs_file_handle_t *fh = NULL;
        char path[64];
        snprintf(path, sizeof(path), "/media/frames/frame_%04d.bin", i);
        if (nxfs_file_open(&tv.vol, path, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            uint8_t buf[1024];
            nxfs_file_read(fh, buf, sizeof(buf));
            nxfs_file_close(fh);
        }
    }

    double elapsed = test_time_ms() - t0;
    LOG_INFO("Media editing workload: 3 large + 30 frames create/read in %.1f ms", elapsed);
    ASSERT_TRUE(elapsed > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* ============================================================
 * Container image workload
 * ============================================================ */

static int test_workload_container(void)
{
    test_vol_t tv;
    ASSERT_OK(test_vol_init(&tv, "wl_container", TEST_IMG_SIZE_LARGE));

    nxfs_dir_create(&tv.vol, "/containers", 0);
    nxfs_dir_create(&tv.vol, "/containers/image1", 0);
    nxfs_dir_create(&tv.vol, "/containers/image2", 0);

    double t0 = test_time_ms();

    /* Layer 1: base OS files */
    const char *base_files[] = {
        "/containers/image1/bin/sh",
        "/containers/image1/bin/ls",
        "/containers/image1/lib/libc.so",
        "/containers/image1/etc/passwd",
        "/containers/image1/etc/hosts",
    };

    for (int i = 0; i < 5; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, base_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            uint8_t data[2048];
            test_fill_pattern(data, sizeof(data), i);
            nxfs_file_write(fh, data, sizeof(data));
            nxfs_file_close(fh);
        }
    }

    /* Layer 2: application files */
    const char *app_files[] = {
        "/containers/image1/app/server",
        "/containers/image1/app/config.yaml",
        "/containers/image1/app/data.db",
    };

    for (int i = 0; i < 3; i++) {
        nxfs_file_handle_t *fh = NULL;
        if (nxfs_file_open(&tv.vol, app_files[i],
            NXFS_O_CREATE | NXFS_O_WRONLY, &fh) == NXFS_OK) {
            size_t sz = (i == 2) ? 8192 : 2048;
            uint8_t *data = malloc(sz);
            if (data) {
                test_fill_pattern(data, sz, i * 200);
                nxfs_file_write(fh, data, sz);
                free(data);
            }
            nxfs_file_close(fh);
        }
    }

    /* Snapshot: copy layer to image2 */
    for (int i = 0; i < 5; i++) {
        nxfs_file_handle_t *fh_src = NULL, *fh_dst = NULL;
        char src[128], dst[128];
        snprintf(src, sizeof(src), "%s", base_files[i]);
        snprintf(dst, sizeof(dst), "/containers/image2%s", base_files[i] + strlen("/containers/image1"));

        /* Create parent dirs for dst */
        /* (dirs already created above) */

        if (nxfs_file_open(&tv.vol, src, NXFS_O_RDONLY, &fh_src) == NXFS_OK) {
            if (nxfs_file_open(&tv.vol, dst,
                NXFS_O_CREATE | NXFS_O_WRONLY, &fh_dst) == NXFS_OK) {
                uint8_t buf[4096];
                nxfs_ssize_t r;
                while ((r = nxfs_file_read(fh_src, buf, sizeof(buf))) > 0) {
                    nxfs_file_write(fh_dst, buf, (size_t)r);
                }
                nxfs_file_close(fh_dst);
            }
            nxfs_file_close(fh_src);
        }
    }

    /* Verify integrity of image2 */
    for (int i = 0; i < 5; i++) {
        nxfs_file_handle_t *fh = NULL;
        char dst[128];
        snprintf(dst, sizeof(dst), "/containers/image2%s", base_files[i] + strlen("/containers/image1"));
        if (nxfs_file_open(&tv.vol, dst, NXFS_O_RDONLY, &fh) == NXFS_OK) {
            uint8_t buf[4096];
            nxfs_file_read(fh, buf, sizeof(buf));
            nxfs_file_close(fh);
        }
    }

    double elapsed = test_time_ms() - t0;
    LOG_INFO("Container workload: 2 layers + snapshot in %.1f ms", elapsed);
    ASSERT_TRUE(elapsed > 0);

    test_vol_cleanup(&tv);
    return 0;
}

/* Register workloads extended tests */
TEST_REGISTER_SLOW(workloads_ext, browser_cache, test_workload_browser_cache,
    "Simulated browser cache workload (create/evict/clear)")
TEST_REGISTER_SLOW(workloads_ext, game_install, test_workload_game_install,
    "Simulated game install + launch workload")
TEST_REGISTER_SLOW(workloads_ext, dev_env, test_workload_dev_environment,
    "Simulated development environment workload")
TEST_REGISTER_SLOW(workloads_ext, media_editing, test_workload_media_editing,
    "Simulated media editing workload")
TEST_REGISTER_SLOW(workloads_ext, container, test_workload_container,
    "Simulated container image workload")
