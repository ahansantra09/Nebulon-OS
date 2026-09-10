/**
 * test_diag.c - Diagnostic test for NVTX rotation issues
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

int main(void)
{
    system("rm -rf /tmp/nvtx_diag");
    mkdir("/tmp/nvtx_diag", 0755);
    mkdir("/tmp/nvtx_diag/backups", 0755);

    const char *path = "/tmp/nvtx_diag/test.nvtx";
    const char *bdir = "/tmp/nvtx_diag/backups";

    /* --- Step 1: Create and write 5 records --- */
    printf("Step 1: Create file and write 5 records\n");
    NVTX_LOGGER *log = NULL;
    nvtx_init(&log, &ops, ts, uuid_prov);

    nvtx_builder_config cfg = {
        .output_path = path, .file_ops = &ops,
        .timestamp = ts, .uuid = uuid_prov,
        .machine_uuid_str = NULL, .registry_version = 0,
    };
    enum nvtx_status st = nvtx_create_file(log, &cfg);
    printf("  create_file: %d\n", st);

    for (int i = 0; i < 5; i++) {
        char code[5], msg[64];
        snprintf(code, sizeof(code), "T%03d", i);
        snprintf(msg, sizeof(msg), "Record %d", i);
        st = nvtx_write_event(log, code, 0, 0, 0,
            "NBLD", "test", "diag", 1000, 0, NULL, msg);
        printf("  write[%d]: %d\n", i, st);
    }
    st = nvtx_finalize(log);
    printf("  finalize: %d\n", st);
    nvtx_destroy(log); log = NULL;

    struct stat sb;
    stat(path, &sb);
    printf("  file size: %ld\n\n", (long)sb.st_size);

    /* --- Step 2: Reopen and count records --- */
    printf("Step 2: Reopen and count records\n");
    nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, path);
    printf("  open: %d\n", st);

    nvtx_cursor_t cur;
    st = nvtx_cursor_init(log, &cur);
    printf("  cursor_init: %d\n", st);

    struct nvtx_record rec;
    int count = 0;
    while (nvtx_cursor_next(&cur, &rec) == NVTX_STATUS_SUCCESS) {
        count++;
        printf("  record[%d]: code=%.4s seq=%u\n",
               count, rec.event_code, rec.sequence);
    }
    printf("  total: %d records\n\n", count);
    nvtx_destroy(log); log = NULL;

    /* --- Step 3: Rotation --- */
    printf("Step 3: Rotation with backup\n");
    nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, path);
    printf("  open: %d\n", st);

    nvtx_rotation_policy policy = { .max_file_size = 4096, .max_records = 0, .max_age_seconds = 0 };
    st = nvtx_rotate_backup(log, bdir, 5, &policy);
    printf("  rotate_backup: %d\n", st);

    nvtx_finalize(log);
    nvtx_destroy(log); log = NULL;

    /* List backups */
    printf("  backup files:\n");
    system("ls -la /tmp/nvtx_diag/backups/ 2>/dev/null");

    /* Check original is empty */
    nvtx_init(&log, &ops, ts, uuid_prov);
    st = nvtx_open(log, path);
    printf("  reopen original after rotation: %d\n", st);
    st = nvtx_cursor_init(log, &cur);
    count = 0;
    while (nvtx_cursor_next(&cur, &rec) == NVTX_STATUS_SUCCESS) count++;
    printf("  records in original after rotation: %d\n", count);
    nvtx_destroy(log); log = NULL;

    printf("\nDone.\n");
    return 0;
}
