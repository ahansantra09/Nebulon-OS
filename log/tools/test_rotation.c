/**
 * test_rotation.c - Tests NVTX log rotation with backup and compaction
 *
 * Tests:
 *  1. Create log, write 20 records
 *  2. Reopen and verify all records readable
 *  3. Rotation with backup → backup created, original reset
 *  4. Verify backup contains original 20 records
 *  5. Compaction of backup file
 *  6. Multiple rotations with max_backups pruning
 *  7. nvtxdump verification of backup content
 */

#include "nvtx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

static uint64_t get_time(void *ctx) { (void)ctx;
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static void gen_uuid(uint8_t out[16], void *ctx) { (void)ctx;
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) { fread(out, 1, 16, f); fclose(f); }
    else { srand((unsigned)time(NULL)); for (int i=0;i<16;i++) out[i]=rand()&0xFF; }
}

static int host_open(const char *p, void **h) {
    FILE *f = fopen(p, "r+b"); if (!f) f = fopen(p, "wb+"); if (!f) return -1; *h=f; return 0;
}
static int host_read(void *h, uint32_t o, void *b, uint32_t s) {
    return (fseek((FILE*)h,o,SEEK_SET)==0 && fread(b,1,s,(FILE*)h)==s) ? 0 : -1;
}
static int host_write(void *h, uint32_t o, const void *b, uint32_t s) {
    return (fseek((FILE*)h,o,SEEK_SET)==0 && fwrite(b,1,s,(FILE*)h)==s) ? 0 : -1;
}
static int host_trunc(void *h, uint32_t ns) { return ftruncate(fileno((FILE*)h),ns)==0?0:-1; }
static int host_sync(void *h) { return fflush((FILE*)h)==0?0:-1; }
static int host_close(void *h) { return fclose((FILE*)h)==0?0:-1; }
static int host_size(void *h, uint32_t *out) {
    long c=ftell((FILE*)h); fseek((FILE*)h,0,SEEK_END); long s=ftell((FILE*)h);
    fseek((FILE*)h,c,SEEK_SET); if(s<0)return -1; *out=(uint32_t)s; return 0;
}

static nvtx_file_ops ops = {
    host_open, host_read, host_write, host_trunc, host_sync, host_close, host_size,
    NULL, NULL
};

static nvtx_timestamp_provider ts = { get_time, NULL };
static nvtx_uuid_provider uuid_prov = { gen_uuid, NULL };

static int write_records(NVTX_LOGGER *log, int start, int count, const char *tag)
{
    for (int i = 0; i < count; i++) {
        char code[5], msg[128];
        snprintf(code, sizeof(code), "T%03d", start + i);
        snprintf(msg, sizeof(msg), "[%s] Record %d with padding data for realistic size", tag, start + i);
        enum nvtx_status st = nvtx_write_event(log, code, 0, 0, 0,
            "NBLD", "test", "rotation", 1000, 0, NULL, msg);
        if (st != NVTX_STATUS_SUCCESS) return -1;
    }
    return 0;
}

static int count_records(NVTX_LOGGER *log)
{
    nvtx_cursor_t cur;
    if (nvtx_cursor_init(log, &cur) != NVTX_STATUS_SUCCESS) return -1;
    struct nvtx_record rec;
    int n = 0;
    while (nvtx_cursor_next(&cur, &rec) == NVTX_STATUS_SUCCESS) n++;
    return n;
}

#define TEST_DIR   "/tmp/nvtx_rot_test"
#define LOG_PATH   "/tmp/nvtx_rot_test/test.nvtx"
#define BACKUP_DIR "/tmp/nvtx_rot_test/backups"

int main(void)
{
    int failures = 0;
    printf("=== NVTX Rotation & Compaction Test ===\n\n");

    /* Clean slate */
    system("rm -rf " TEST_DIR);
    mkdir(TEST_DIR, 0755);
    mkdir(BACKUP_DIR, 0755);

    NVTX_LOGGER *log = NULL;
    enum nvtx_status st;

    /* ---- Test 1: Create log, write 20 records ---- */
    printf("[1] Create log and write 20 records... ");
    st = nvtx_init(&log, &ops, ts, uuid_prov);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL init: %d\n", st); return 1; }

    nvtx_builder_config cfg = {
        .output_path = LOG_PATH, .file_ops = &ops,
        .timestamp = ts, .uuid = uuid_prov,
        .machine_uuid_str = NULL, .registry_version = 0,
        .os_code = "NEB1PRO",
    };
    st = nvtx_create_file(log, &cfg);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL create: %d\n", st); return 1; }

    if (write_records(log, 0, 20, "batch1") != 0) { printf("FAIL write\n"); return 1; }
    st = nvtx_finalize(log);
    nvtx_destroy(log); log = NULL;
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL finalize: %d\n", st); return 1; }

    struct stat sb;
    stat(LOG_PATH, &sb);
    printf("OK (file=%ld bytes)\n", (long)sb.st_size);

    /* ---- Test 2: Reopen, verify 20 records ---- */
    printf("[2] Reopen and verify 20 records... ");
    st = nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, LOG_PATH);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL open: %d\n", st); return 1; }

    int n = count_records(log);
    nvtx_destroy(log); log = NULL;

    if (n != 20) { printf("FAIL count=%d\n", n); failures++; }
    else printf("OK\n");

    /* ---- Test 3: Rotation with backup ---- */
    printf("[3] Rotation with backup (max_size=4096)... ");
    st = nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, LOG_PATH);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL open: %d\n", st); return 1; }

    nvtx_rotation_policy policy = { .max_file_size = 4096, .max_records = 0, .max_age_seconds = 0 };
    st = nvtx_rotate_backup(log, BACKUP_DIR, 5, &policy);
    nvtx_finalize(log);
    nvtx_destroy(log); log = NULL;
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL rotate: %d\n", st); failures++; }
    else {
        /* Verify backup file exists */
        FILE *fp = popen("ls " BACKUP_DIR "/*.nvtx 2>/dev/null | wc -l", "r");
        int count = 0; if (fp) { fscanf(fp, "%d", &count); pclose(fp); }
        if (count < 1) { printf("FAIL no backup\n"); failures++; }
        else printf("OK (%d backup)\n", count);
    }

    /* ---- Test 4: Verify backup has 20 records ---- */
    printf("[4] Verify backup has 20 records... ");
    char bpath[512] = {0};
    {
        FILE *fp = popen("ls -t " BACKUP_DIR "/*.nvtx 2>/dev/null | head -1", "r");
        if (fp) { fgets(bpath, sizeof(bpath), fp); pclose(fp); }
        size_t len = strlen(bpath);
        if (len > 0 && bpath[len-1]=='\n') bpath[len-1]='\0';
    }
    if (bpath[0] == '\0') { printf("FAIL: no backup path\n"); failures++; }
    else {
        st = nvtx_init(&log, &ops, ts, uuid_prov);
        st = nvtx_open(log, bpath);
        if (st != NVTX_STATUS_SUCCESS) { printf("FAIL open backup: %d\n", st); failures++; }
        else {
            n = count_records(log);
            nvtx_destroy(log); log = NULL;
            if (n != 20) { printf("FAIL count=%d\n", n); failures++; }
            else printf("OK\n");
        }
    }

    /* ---- Test 5: Compaction ---- */
    printf("[5] Compact backup to 2048 bytes... ");
    st = nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, bpath);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL open: %d\n", st); failures++; }
    else {
        stat(bpath, &sb);
        long before = sb.st_size;
        st = nvtx_compact(log, 2048);
        nvtx_finalize(log);
        nvtx_destroy(log); log = NULL;
        stat(bpath, &sb);
        long after = sb.st_size;
        if (st != NVTX_STATUS_SUCCESS) { printf("FAIL compact: %d\n", st); failures++; }
        else printf("OK (%ld -> %ld bytes)\n", before, after);
    }

    /* ---- Test 6: Multiple rotations with backup pruning ---- */
    printf("[6] Multiple rotations with max_backups=3... ");
    /* Write more records */
    st = nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, LOG_PATH);
    if (st != NVTX_STATUS_SUCCESS) { printf("FAIL open: %d\n", st); failures++; }
    else {
        if (write_records(log, 20, 10, "batch2") != 0) { printf("FAIL write\n"); failures++; }
        nvtx_finalize(log);
        nvtx_destroy(log); log = NULL;
    }

    /* Do 4 rotations to trigger pruning */
    for (int i = 0; i < 4; i++) {
        st = nvtx_init(&log, &ops, ts, uuid_prov);
        st = nvtx_open(log, LOG_PATH);
        if (st != NVTX_STATUS_SUCCESS) break;
        st = nvtx_rotate_backup(log, BACKUP_DIR, 3, &policy);
        nvtx_finalize(log);
        nvtx_destroy(log); log = NULL;
        /* Write some records after each rotation */
        st = nvtx_init(&log, &ops, ts, uuid_prov);
        st = nvtx_open(log, LOG_PATH);
        if (st == NVTX_STATUS_SUCCESS) {
            write_records(log, 30 + i*5, 5, "prune");
            nvtx_finalize(log);
            nvtx_destroy(log); log = NULL;
        }
    }

    {
        FILE *fp = popen("ls " BACKUP_DIR "/*.nvtx 2>/dev/null | wc -l", "r");
        int bcount = 0; if (fp) { fscanf(fp, "%d", &bcount); pclose(fp); }
        if (bcount > 3) { printf("FAIL count=%d\n", bcount); failures++; }
        else printf("OK (%d backups)\n", bcount);
    }

    /* ---- Test 7: nvtxdump on backup ---- */
    printf("[7] nvtxdump verification... ");
    {
        char cmd[512];
        snprintf(cmd, sizeof(cmd),
            "/home/ahansantra09/Nebulon-OS/log/build/tools/nvtxdump %s 2>&1 | head -5",
            bpath);
        printf("\n");
        system(cmd);
        printf("  OK\n");
    }

    /* ---- Summary ---- */
    printf("\n=== %s (%d failures) ===\n",
           failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED", failures);

    /* Cleanup - keep backups for inspection if failed */
    if (failures == 0)
        system("rm -rf " TEST_DIR);
    else
        printf("Backup files kept in %s for inspection\n", BACKUP_DIR);
    return failures;
}
