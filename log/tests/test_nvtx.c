#define _POSIX_C_SOURCE 200809L
#include "nvtx.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
    return 1; } } while (0)

static uint64_t test_time(void *ctx)
{
    (void)ctx;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000) +
           (uint64_t)ts.tv_nsec / UINT64_C(1000);
}

static void test_uuid(uint8_t out[16], void *ctx)
{
    static uint32_t sequence = 1;
    (void)ctx;
    memset(out, 0, 16);
    memcpy(out, &sequence, sizeof(sequence));
    sequence++;
}

static void test_uuid_zero(uint8_t out[16], void *ctx)
{
    (void)ctx;
    memset(out, 0, 16);
}

static int fail_header_write;

static int host_open(const char *path, void **handle)
{
    FILE *fp = fopen(path, "r+b");
    if (!fp)
        fp = fopen(path, "w+b");
    if (!fp)
        return -1;
    *handle = fp;
    return 0;
}

static int host_read(void *handle, uint32_t offset, void *buffer, uint32_t size)
{
    FILE *fp = (FILE *)handle;
    return fseek(fp, (long)offset, SEEK_SET) == 0 &&
           fread(buffer, 1, size, fp) == size ? 0 : -1;
}

static int host_write(void *handle, uint32_t offset,
                      const void *buffer, uint32_t size)
{
    FILE *fp = (FILE *)handle;
    if (fail_header_write && offset == 0)
        return -1;
    return fseek(fp, (long)offset, SEEK_SET) == 0 &&
           fwrite(buffer, 1, size, fp) == size ? 0 : -1;
}

static int host_truncate(void *handle, uint32_t size)
{
    return fflush((FILE *)handle) == 0 &&
           ftruncate(fileno((FILE *)handle), (off_t)size) == 0 ? 0 : -1;
}

static int host_sync(void *handle)
{
    FILE *fp = (FILE *)handle;
    return fflush(fp) == 0 && fsync(fileno(fp)) == 0 ? 0 : -1;
}

static int host_close(void *handle)
{
    return fclose((FILE *)handle) == 0 ? 0 : -1;
}

static int host_size(void *handle, uint32_t *size)
{
    FILE *fp = (FILE *)handle;
    long old = ftell(fp);
    if (old < 0 || fseek(fp, 0, SEEK_END) != 0)
        return -1;
    long end = ftell(fp);
    if (fseek(fp, old, SEEK_SET) != 0 || end < 0 ||
        (unsigned long)end > UINT32_MAX)
        return -1;
    *size = (uint32_t)end;
    return 0;
}

static const nvtx_file_ops file_ops = {
    host_open, host_read, host_write, host_truncate,
    host_sync, host_close, host_size, NULL, NULL
};
static const nvtx_timestamp_provider timestamp = { test_time, NULL };
static const nvtx_uuid_provider uuid_provider = { test_uuid, NULL };

static int create_logger(NVTX_LOGGER **logger, const char *path)
{
    if (nvtx_init(logger, &file_ops, timestamp, uuid_provider) != NVTX_STATUS_SUCCESS)
        return -1;
    nvtx_builder_config config = {
        .output_path = path,
        .file_ops = &file_ops,
        .timestamp = timestamp,
        .uuid = uuid_provider,
        .registry_version = 2,
        .os_code = "NEBTEST"
    };
    return nvtx_create_file(*logger, &config) == NVTX_STATUS_SUCCESS ? 0 : -1;
}

static int count_records(NVTX_LOGGER *logger)
{
    nvtx_cursor_t cursor;
    struct nvtx_record record;
    int count = 0;
    if (nvtx_cursor_init(logger, &cursor) != NVTX_STATUS_SUCCESS)
        return -1;
    enum nvtx_status status;
    while ((status = nvtx_cursor_next(&cursor, &record)) == NVTX_STATUS_SUCCESS)
        count++;
    return status == NVTX_STATUS_NOT_FOUND ? count : -1;
}

static int copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb");
    FILE *out = fopen(to, "wb");
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        return -1;
    }
    unsigned char buffer[4096];
    size_t n;
    int failed = 0;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0)
        if (fwrite(buffer, 1, n, out) != n) { failed = 1; break; }
    if (ferror(in) || fclose(in) != 0 || fclose(out) != 0)
        failed = 1;
    return failed ? -1 : 0;
}

static int write_event(NVTX_LOGGER *logger, const char *message)
{
    return nvtx_write_event(logger, "TEST0001", NVTX_SEVERITY_INFO, 0, 0,
                            "NBLD", "security", "nvtx", 7, 0, NULL,
                            message) == NVTX_STATUS_SUCCESS ? 0 : -1;
}

int main(void)
{
    char directory[] = "/tmp/nvtx-ci-XXXXXX";
    CHECK(mkdtemp(directory) != NULL);
    char primary[512], crash[512], crash_header[512], multi[512], corrupt[512], bad_header[512];
    char reset_path[512], rotate_path[512], backup_dir[512], truncated[512], zero_uuid_path[512];
    snprintf(primary, sizeof(primary), "%s/primary.nvtx", directory);
    snprintf(crash, sizeof(crash), "%s/crash.nvtx", directory);
    snprintf(crash_header, sizeof(crash_header), "%s/crash-header.nvtx", directory);
    snprintf(multi, sizeof(multi), "%s/multi.nvtx", directory);
    snprintf(corrupt, sizeof(corrupt), "%s/corrupt.nvtx", directory);
    snprintf(bad_header, sizeof(bad_header), "%s/bad-header.nvtx", directory);
    snprintf(reset_path, sizeof(reset_path), "%s/reset.nvtx", directory);
    snprintf(rotate_path, sizeof(rotate_path), "%s/rotate.nvtx", directory);
    snprintf(backup_dir, sizeof(backup_dir), "%s/backups", directory);
    snprintf(truncated, sizeof(truncated), "%s/truncated.nvtx", directory);
    snprintf(zero_uuid_path, sizeof(zero_uuid_path), "%s/zero-uuid.nvtx", directory);
    CHECK(mkdir(backup_dir, 0700) == 0);

    /* A failed entropy/UUID provider must not create an ambiguous log. */
    NVTX_LOGGER *zero_logger = NULL;
    nvtx_uuid_provider zero_uuid = { test_uuid_zero, NULL };
    CHECK(nvtx_init(&zero_logger, &file_ops, timestamp, zero_uuid) == NVTX_STATUS_SUCCESS);
    nvtx_builder_config zero_config = {
        .output_path = zero_uuid_path,
        .file_ops = &file_ops,
        .timestamp = timestamp,
        .uuid = zero_uuid,
        .registry_version = 2,
        .os_code = "NEBTEST"
    };
    CHECK(nvtx_create_file(zero_logger, &zero_config) == NVTX_STATUS_ERROR);
    nvtx_destroy(zero_logger);
    struct stat zero_stat;
    CHECK(stat(zero_uuid_path, &zero_stat) == 0 && zero_stat.st_size == 0);

    /* Variable-size records: 64-byte fixed header + message + 8-byte trailer. */
    NVTX_LOGGER *logger = NULL;
    CHECK(create_logger(&logger, primary) == 0);
    CHECK(write_event(logger, "") == 0);
    CHECK(write_event(logger, "x") == 0);
    CHECK(write_event(logger, "12345678") == 0);
    CHECK(write_event(logger, "123456789") == 0);
    char maximum[NVTX_MAX_MESSAGE_LENGTH + 1];
    memset(maximum, 'M', NVTX_MAX_MESSAGE_LENGTH);
    maximum[NVTX_MAX_MESSAGE_LENGTH] = '\0';
    CHECK(write_event(logger, maximum) == 0);
    CHECK(nvtx_write_event(logger, "EVENT-CODE-TOO-LONG", 0, 0, 0,
                           "NBLD", "tests", "invalid", 0, 0, NULL, "bad") ==
          NVTX_STATUS_INVALID_PARAM);
    CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
    nvtx_destroy(logger);

    FILE *fp = fopen(primary, "rb");
    CHECK(fp != NULL);
    CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_HEADER_SIZE + 6,
                SEEK_SET) == 0);
    uint16_t sizes[5] = {0};
    const uint16_t expected[5] = {72, 80, 80, 88, 576};
    uint32_t offset = NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_HEADER_SIZE;
    for (unsigned i = 0; i < 5; i++) {
        CHECK(fseek(fp, (long)(offset + 6), SEEK_SET) == 0);
        CHECK(fread(&sizes[i], sizeof(sizes[i]), 1, fp) == 1);
        CHECK(sizes[i] == expected[i]);
        offset += sizes[i];
    }
    CHECK(fclose(fp) == 0);

    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, primary) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 5);
    uint32_t stats_total = 0, stats_valid = 0, stats_corrupt = 0;
    CHECK(nvtx_get_stats(logger, &stats_total, &stats_valid, &stats_corrupt) == NVTX_STATUS_SUCCESS);
    CHECK(stats_total == 5 && stats_valid == 5 && stats_corrupt == 0);
    nvtx_cursor_t boot_cursor;
    struct nvtx_record boot_record;
    CHECK(nvtx_cursor_init(logger, &boot_cursor) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_cursor_next(&boot_cursor, &boot_record) == NVTX_STATUS_SUCCESS);
    CHECK(memcmp(boot_record.boot_session_id, nvtx_get_boot_session_id(logger), 16) == 0);
    struct nvtx_file_header primary_header;
    fp = fopen(primary, "rb");
    CHECK(fp != NULL);
    CHECK(fread(&primary_header, sizeof(primary_header), 1, fp) == 1);
    CHECK(fclose(fp) == 0);
    struct nvtx_record_resolved resolved_record;
    nvtx_record_resolve(&primary_header, &boot_record, &resolved_record);
    CHECK(strcmp(resolved_record.source, "security") == 0);
    nvtx_destroy(logger);

    /* Simulate power loss: leave a dirty file without a footer. */
    CHECK(create_logger(&logger, crash) == 0);
    CHECK(write_event(logger, "survives abrupt shutdown") == 0);
    nvtx_destroy(logger);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, crash) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 1);
    CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
    nvtx_destroy(logger);

    /* Simulate a power loss after chunk commit but before file-header commit. */
    CHECK(create_logger(&logger, crash_header) == 0);
    fail_header_write = 1;
    CHECK(nvtx_write_event(logger, "TEST0001", NVTX_SEVERITY_INFO, 0, 0,
                           "NBLD", "tests", "header-fault", 7, 0, NULL,
                           "chunk commit survives stale file header") ==
          NVTX_STATUS_IO_ERROR);
    fail_header_write = 0;
    nvtx_destroy(logger);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, crash_header) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 1);
    CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
    nvtx_destroy(logger);

    /* Force two fixed-size chunks and ensure traversal reaches the second. */
    CHECK(create_logger(&logger, multi) == 0);
    for (unsigned i = 0; i < 120; i++)
        CHECK(write_event(logger, maximum) == 0);
    CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
    nvtx_destroy(logger);
    struct stat st;
    CHECK(stat(multi, &st) == 0);
    CHECK((uint64_t)st.st_size ==
          (uint64_t)NVTX_FILE_HEADER_SIZE + 2u * NVTX_CHUNK_SIZE + NVTX_FOOTER_SIZE);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, multi) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 120);
    nvtx_destroy(logger);

    /* A damaged chunk is rejected; later independent chunks remain readable. */
    CHECK(copy_file(multi, corrupt) == 0);
    fp = fopen(corrupt, "r+b");
    CHECK(fp != NULL);
    CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_HEADER_SIZE + 64, SEEK_SET) == 0);
    int byte = fgetc(fp);
    CHECK(byte != EOF);
    CHECK(fseek(fp, -1, SEEK_CUR) == 0);
    CHECK(fputc(byte ^ 0x40, fp) != EOF);
    CHECK(fclose(fp) == 0);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, corrupt) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 8);
    stats_total = stats_valid = stats_corrupt = 0;
    CHECK(nvtx_get_stats(logger, &stats_total, &stats_valid, &stats_corrupt) == NVTX_STATUS_SUCCESS);
    CHECK(stats_total == 120 && stats_valid == 8 && stats_corrupt == 112);
    nvtx_destroy(logger);

    CHECK(copy_file(multi, bad_header) == 0);
    fp = fopen(bad_header, "r+b");
    CHECK(fp != NULL);
    CHECK(fseek(fp, 0x70, SEEK_SET) == 0);
    byte = fgetc(fp);
    CHECK(byte != EOF);
    CHECK(fseek(fp, -1, SEEK_CUR) == 0);
    CHECK(fputc(byte ^ 1, fp) != EOF);
    CHECK(fclose(fp) == 0);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, bad_header) == NVTX_STATUS_CORRUPTED);
    nvtx_destroy(logger);

    /* A non-empty truncated file is corruption, not a missing log to replace. */
    fp = fopen(truncated, "wb");
    CHECK(fp != NULL);
    CHECK(fwrite("NVTX", 1, 4, fp) == 4);
    CHECK(fclose(fp) == 0);
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, truncated) == NVTX_STATUS_CORRUPTED);
    nvtx_destroy(logger);
    CHECK(stat(truncated, &st) == 0 && st.st_size == 4);

    /* String-pool exhaustion is explicit and must not erase metadata. */
    CHECK(create_logger(&logger, reset_path) == 0);
    int before_pool_full = count_records(logger);
    enum nvtx_status pool_status = NVTX_STATUS_SUCCESS;
    char unique_source[16];
    for (uint32_t i = 0; i < 260; i++) {
        snprintf(unique_source, sizeof(unique_source), "S%014u", i);
        pool_status = nvtx_write_event(logger, "NBLD0001", NVTX_SEVERITY_INFO,
            0, 0, "NBLD", unique_source, "tests", 0, 0, NULL, "pool test");
        if (pool_status != NVTX_STATUS_SUCCESS)
            break;
    }
    CHECK(pool_status == NVTX_STATUS_FULL);
    CHECK(count_records(logger) >= before_pool_full);
    nvtx_destroy(logger);

    /* Reset retains its audit marker instead of deleting it with the old log. */
    CHECK(create_logger(&logger, reset_path) == 0);
    CHECK(write_event(logger, "before reset") == 0);
    CHECK(nvtx_reset(logger) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 1);
    nvtx_cursor_t reset_cursor;
    struct nvtx_record reset_record;
    CHECK(nvtx_cursor_init(logger, &reset_cursor) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_cursor_next(&reset_cursor, &reset_record) == NVTX_STATUS_SUCCESS);
    CHECK(memcmp(reset_record.event_code, "BOOT0028", 8) == 0);
    nvtx_destroy(logger);

    /* Rotation reopens the file handle and leaves a usable fresh log. */
    CHECK(create_logger(&logger, rotate_path) == 0);
    uint8_t rotate_boot_id[16];
    memcpy(rotate_boot_id, nvtx_get_boot_session_id(logger), sizeof(rotate_boot_id));
    CHECK(write_event(logger, "before rotation") == 0);
    nvtx_rotation_policy rotate_policy = {
        .max_file_size = 0, .max_records = 1, .max_age_seconds = 0
    };
    CHECK(nvtx_rotate(logger, &rotate_policy) == NVTX_STATUS_FULL);
    CHECK(memcmp(rotate_boot_id, nvtx_get_boot_session_id(logger), 16) == 0);
    CHECK(count_records(logger) == 1);
    CHECK(write_event(logger, "still active") == 0);
    CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
    nvtx_destroy(logger);

    /* Backup rotation copies a finalized log and starts a fresh writable log. */
    CHECK(create_logger(&logger, rotate_path) == 0);
    CHECK(write_event(logger, "backup me") == 0);
    CHECK(nvtx_rotate_backup(logger, backup_dir, 0, &rotate_policy) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 0);
    nvtx_destroy(logger);
    DIR *backup_listing = opendir(backup_dir);
    CHECK(backup_listing != NULL);
    struct dirent *backup_entry;
    char backup_file[1024] = {0};
    while ((backup_entry = readdir(backup_listing)) != NULL) {
        size_t n = strlen(backup_entry->d_name);
        if (n > 5 && strcmp(backup_entry->d_name + n - 5, ".nvtx") == 0) {
            snprintf(backup_file, sizeof(backup_file), "%s/%s",
                     backup_dir, backup_entry->d_name);
            break;
        }
    }
    CHECK(closedir(backup_listing) == 0);
    CHECK(backup_file[0] != '\0');
    CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
    CHECK(nvtx_open(logger, backup_file) == NVTX_STATUS_SUCCESS);
    CHECK(count_records(logger) == 1);
    CHECK(nvtx_compact(logger, NVTX_FILE_HEADER_SIZE) == NVTX_STATUS_FULL);
    nvtx_destroy(logger);


    /* v5 authenticated log: header MAC, per-chunk HMAC and chained history. */
    {
        char auth_path[512], auth_tamper[512], auth_wrong_key[512];
        uint8_t integrity_key[32], wrong_key[32];
        memset(integrity_key, 0x5a, sizeof(integrity_key));
        memset(wrong_key, 0xa5, sizeof(wrong_key));
        snprintf(auth_path, sizeof(auth_path), "%s/authenticated.nvtx", directory);
        snprintf(auth_tamper, sizeof(auth_tamper), "%s/auth-tamper.nvtx", directory);
        snprintf(auth_wrong_key, sizeof(auth_wrong_key), "%s/auth-wrong-key.nvtx", directory);

        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_set_integrity_key(logger, integrity_key) == NVTX_STATUS_SUCCESS);
        nvtx_builder_config auth_config = {
            .output_path = auth_path,
            .file_ops = &file_ops,
            .timestamp = timestamp,
            .uuid = uuid_provider,
            .registry_version = 2,
            .os_code = "NEBTEST"
        };
        CHECK(nvtx_create_file(logger, &auth_config) == NVTX_STATUS_SUCCESS);
        struct nvtx_file_header auth_header;
        FILE *auth_header_file = fopen(auth_path, "rb");
        CHECK(auth_header_file != NULL);
        CHECK(fread(&auth_header, sizeof(auth_header), 1, auth_header_file) == 1);
        CHECK(fclose(auth_header_file) == 0);
        CHECK(auth_header.format_version_major == 5);
        CHECK((auth_header.flags & 0x0002u) != 0);
        for (unsigned i = 0; i < 120; ++i)
            CHECK(write_event(logger, maximum) == 0);
        CHECK(nvtx_finalize(logger) == NVTX_STATUS_SUCCESS);
        nvtx_destroy(logger);

        /* Diagnostic invariant: the second chunk must link to the first. */
        fp = fopen(auth_path, "rb");
        CHECK(fp != NULL);
        struct nvtx_chunk_header auth_chunk_1, auth_chunk_2;
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE, SEEK_SET) == 0);
        CHECK(fread(&auth_chunk_1, sizeof(auth_chunk_1), 1, fp) == 1);
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_SIZE, SEEK_SET) == 0);
        CHECK(fread(&auth_chunk_2, sizeof(auth_chunk_2), 1, fp) == 1);
        CHECK(fclose(fp) == 0);
        if (memcmp(auth_chunk_1.chunk_mac, auth_chunk_2.previous_mac, 32) != 0)
            fprintf(stderr, "NVTX chain bytes differ: chunk1 MAC vs chunk2 previous MAC\\n");
        CHECK(memcmp(auth_chunk_1.chunk_mac, auth_chunk_2.previous_mac, 32) == 0);

        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_open(logger, auth_path) == NVTX_STATUS_AUTH_REQUIRED);
        nvtx_destroy(logger);

        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_set_integrity_key(logger, wrong_key) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_open(logger, auth_path) == NVTX_STATUS_AUTH_FAILED);
        nvtx_destroy(logger);

        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_set_integrity_key(logger, integrity_key) == NVTX_STATUS_SUCCESS);
        enum nvtx_status auth_open_status = nvtx_open(logger, auth_path);
        if (auth_open_status != NVTX_STATUS_SUCCESS)
            fprintf(stderr, "authenticated NVTX reopen status=%d\\n", auth_open_status);
        CHECK(auth_open_status == NVTX_STATUS_SUCCESS);
        CHECK(count_records(logger) == 120);
        nvtx_destroy(logger);

        CHECK(copy_file(auth_path, auth_tamper) == 0);
        fp = fopen(auth_tamper, "r+b");
        CHECK(fp != NULL);
        struct nvtx_chunk_header tampered_chunk;
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE, SEEK_SET) == 0);
        CHECK(fread(&tampered_chunk, sizeof(tampered_chunk), 1, fp) == 1);
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_HEADER_SIZE + 64, SEEK_SET) == 0);
        byte = fgetc(fp);
        CHECK(byte != EOF);
        CHECK(fseek(fp, -1, SEEK_CUR) == 0);
        CHECK(fputc(byte ^ 0x20, fp) != EOF);
        uint8_t chunk_data[NVTX_CHUNK_DATA_SIZE];
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE + NVTX_CHUNK_HEADER_SIZE, SEEK_SET) == 0);
        CHECK(fread(chunk_data, 1, tampered_chunk.records_data_size, fp) ==
              tampered_chunk.records_data_size);
        tampered_chunk.records_crc32 = nvtx_field_checksum(
            chunk_data, tampered_chunk.records_data_size);
        tampered_chunk.header_crc32 = 0;
        tampered_chunk.header_crc32 = nvtx_field_checksum(
            &tampered_chunk, sizeof(tampered_chunk));
        CHECK(fseek(fp, NVTX_FILE_HEADER_SIZE, SEEK_SET) == 0);
        CHECK(fwrite(&tampered_chunk, sizeof(tampered_chunk), 1, fp) == 1);
        CHECK(fclose(fp) == 0);
        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_set_integrity_key(logger, integrity_key) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_open(logger, auth_tamper) == NVTX_STATUS_AUTH_MAC_FAILED);
        nvtx_destroy(logger);

        CHECK(copy_file(auth_path, auth_wrong_key) == 0);
        fp = fopen(auth_wrong_key, "r+b");
        CHECK(fp != NULL);
        struct nvtx_file_header tampered_header;
        CHECK(fseek(fp, 0, SEEK_SET) == 0);
        CHECK(fread(&tampered_header, sizeof(tampered_header), 1, fp) == 1);
        tampered_header.auth_header_mac[0] ^= 1;
        tampered_header.header_checksum = 0;
        tampered_header.header_checksum = nvtx_field_checksum(
            &tampered_header, sizeof(tampered_header));
        CHECK(fseek(fp, 0, SEEK_SET) == 0);
        CHECK(fwrite(&tampered_header, sizeof(tampered_header), 1, fp) == 1);
        CHECK(fclose(fp) == 0);
        CHECK(nvtx_init(&logger, &file_ops, timestamp, uuid_provider) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_set_integrity_key(logger, integrity_key) == NVTX_STATUS_SUCCESS);
        CHECK(nvtx_open(logger, auth_wrong_key) == NVTX_STATUS_AUTH_FAILED);
        nvtx_destroy(logger);

        unlink(auth_path);
        unlink(auth_tamper);
        unlink(auth_wrong_key);
    }

    unlink(primary); unlink(crash); unlink(crash_header);
    unlink(multi); unlink(corrupt); unlink(bad_header);
    unlink(reset_path); unlink(rotate_path); unlink(backup_file); unlink(truncated); unlink(zero_uuid_path);
    rmdir(backup_dir);
    rmdir(directory);
    puts("NVTX tests passed: sizing, reopen, crash recovery, multi-chunk, CRC tamper, HMAC authentication, chained history");
    return 0;
}
