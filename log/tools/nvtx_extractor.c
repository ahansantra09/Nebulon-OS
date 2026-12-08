#define _POSIX_C_SOURCE 200809L
#include "nvtx.h"
#include "nvtx_format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

static int g_extract_error;

static void format_timestamp(uint64_t us, char *buf, size_t size)
{
    time_t sec = (time_t)(us / UINT64_C(1000000));
    struct tm tm_value;
    if (!gmtime_r(&sec, &tm_value)) {
        snprintf(buf, size, "invalid-time");
        return;
    }
    snprintf(buf, size, "%04d-%02d-%02dT%02d:%02d:%02d.%06u",
             tm_value.tm_year + 1900, tm_value.tm_mon + 1, tm_value.tm_mday,
             tm_value.tm_hour, tm_value.tm_min, tm_value.tm_sec,
             (unsigned)(us % UINT64_C(1000000)));
}

/* Always quote text fields and neutralize spreadsheet formula prefixes. */
static int print_csv_field(FILE *out, const char *data, size_t length)
{
    int formula = length > 0 &&
        (data[0] == '=' || data[0] == '+' || data[0] == '-' ||
         data[0] == '@' || data[0] == '\t' || data[0] == '\r');
    if (fputc('"', out) == EOF)
        return -1;
    if (formula && fputc('\'', out) == EOF)
        return -1;
    for (size_t i = 0; i < length; i++) {
        if (data[i] == '"' && fputc('"', out) == EOF)
            return -1;
        if (fputc((unsigned char)data[i], out) == EOF)
            return -1;
    }
    return fputc('"', out) == EOF ? -1 : 0;
}

static int validate_chunk(FILE *fp, uint32_t offset, uint32_t data_end,
                          struct nvtx_chunk_header *out)
{
    struct nvtx_chunk_header chunk;
    if (offset > data_end || NVTX_CHUNK_SIZE > data_end - offset)
        return 0;
    if (fseek(fp, (long)offset, SEEK_SET) != 0 ||
        fread(&chunk, sizeof(chunk), 1, fp) != 1)
        return -1;

    struct nvtx_chunk_header check = chunk;
    uint32_t stored_header_crc = check.header_crc32;
    check.header_crc32 = 0;
    uint32_t header_crc = nvtx_crc32_finalize(
        nvtx_crc32_update(nvtx_crc32_init(), &check, sizeof(check)));
    if (memcmp(chunk.magic, NVTX_CHUNK_MAGIC, 4) != 0 ||
        chunk.chunk_size != NVTX_CHUNK_SIZE ||
        chunk.header_size != NVTX_CHUNK_HEADER_SIZE ||
        (chunk.flags & (uint16_t)~0x0001u) != 0 ||
        chunk.records_data_size > NVTX_CHUNK_DATA_SIZE ||
        chunk.records_data_size > data_end - offset - NVTX_CHUNK_HEADER_SIZE ||
        chunk.record_count > chunk.records_data_size / NVTX_RECORD_MIN_SIZE ||
        header_crc != stored_header_crc)
        return 0;

    uint8_t buffer[1024];
    uint32_t crc = nvtx_crc32_init();
    uint32_t remaining = chunk.records_data_size;
    uint32_t data_offset = offset + NVTX_CHUNK_HEADER_SIZE;
    while (remaining > 0) {
        uint32_t amount = remaining < sizeof(buffer) ?
                          remaining : (uint32_t)sizeof(buffer);
        if (fseek(fp, (long)data_offset, SEEK_SET) != 0 ||
            fread(buffer, 1, amount, fp) != amount)
            return -1;
        crc = nvtx_crc32_update(crc, buffer, amount);
        data_offset += amount;
        remaining -= amount;
    }
    if (nvtx_crc32_finalize(crc) != chunk.records_crc32)
        return 0;
    *out = chunk;
    return 1;
}

static int extract_file(FILE *fp, FILE *out, const char *input_path)
{
    if (fseek(fp, 0, SEEK_END) != 0)
        return -1;
    long size_long = ftell(fp);
    if (size_long < (long)NVTX_FILE_HEADER_SIZE ||
        (unsigned long)size_long > UINT32_MAX)
        return -1;
    uint32_t physical_size = (uint32_t)size_long;

    struct nvtx_file_header header;
    if (fseek(fp, 0, SEEK_SET) != 0 ||
        fread(&header, sizeof(header), 1, fp) != 1)
        return -1;
    enum nvtx_status status = nvtx_validate_header(&header, physical_size);
    if (status != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: invalid NVTX header in '%s' (status %d)\n",
                input_path, status);
        return -1;
    }

    uint32_t data_end = physical_size;
    if (physical_size >= NVTX_FILE_HEADER_SIZE + NVTX_FOOTER_SIZE &&
        ((physical_size - NVTX_FILE_HEADER_SIZE) % NVTX_CHUNK_SIZE) ==
            NVTX_FOOTER_SIZE) {
        struct nvtx_file_footer footer;
        if (fseek(fp, (long)(physical_size - NVTX_FOOTER_SIZE), SEEK_SET) == 0 &&
            fread(&footer, sizeof(footer), 1, fp) == 1 &&
            nvtx_validate_footer(&footer, physical_size) == NVTX_STATUS_SUCCESS &&
            memcmp(footer.file_uuid, header.log_uuid, 16) == 0) {
            data_end -= NVTX_FOOTER_SIZE;
        } else {
            fprintf(stderr, "Warning: invalid NVTX footer in '%s'\n", input_path);
            g_extract_error = 1;
            data_end -= NVTX_FOOTER_SIZE;
        }
    }
    if (data_end < NVTX_FILE_HEADER_SIZE) {
        g_extract_error = 1;
        return -1;
    }
    if ((data_end - NVTX_FILE_HEADER_SIZE) % NVTX_CHUNK_SIZE != 0) {
        fprintf(stderr, "Warning: incomplete trailing NVTX chunk in '%s'\n",
                input_path);
        g_extract_error = 1;
        data_end = NVTX_FILE_HEADER_SIZE +
            ((data_end - NVTX_FILE_HEADER_SIZE) / NVTX_CHUNK_SIZE) *
                NVTX_CHUNK_SIZE;
    }

    if (fprintf(out, "Sequence,Timestamp,EventCode,OSCode,Severity,Failure,ErrorCode,"
                     "Component,Source,Task,PID,CPUID,BootSessionID,Message\n") < 0)
        return -1;

    char os_code[sizeof(header.os_code) + 1];
    memcpy(os_code, header.os_code, sizeof(header.os_code));
    os_code[sizeof(header.os_code)] = '\0';

    uint32_t count = 0;
    for (uint32_t chunk_offset = header.first_chunk_offset;
         chunk_offset <= data_end &&
         NVTX_CHUNK_SIZE <= data_end - chunk_offset;
         chunk_offset += NVTX_CHUNK_SIZE) {
        struct nvtx_chunk_header chunk;
        int chunk_status = validate_chunk(fp, chunk_offset, data_end, &chunk);
        if (chunk_status < 0)
            return -1;
        if (chunk_status == 0) {
            fprintf(stderr, "Warning: rejected corrupt chunk at 0x%08x\n",
                    chunk_offset);
            g_extract_error = 1;
            continue;
        }

        uint32_t record_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        uint32_t records_end = record_offset + chunk.records_data_size;
        while (record_offset <= records_end &&
               NVTX_RECORD_MIN_SIZE <= records_end - record_offset) {
            uint8_t fixed[NVTX_RECORD_MIN_SIZE];
            if (fseek(fp, (long)record_offset, SEEK_SET) != 0 ||
                fread(fixed, 1, sizeof(fixed), fp) != sizeof(fixed))
                return -1;

            if (memcmp(fixed, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                memcpy(&free_size, fixed + 4, sizeof(free_size));
                uint32_t remaining = records_end - record_offset;
                if (free_size < NVTX_RECORD_MIN_SIZE ||
                    free_size > remaining ||
                    free_size > UINT32_MAX - (NVTX_RECORD_ALIGN - 1)) {
                    g_extract_error = 1;
                    break;
                }
                uint32_t aligned_free = NVTX_ALIGN_RECORD(free_size);
                if (aligned_free > remaining) {
                    g_extract_error = 1;
                    break;
                }
                record_offset += aligned_free;
                continue;
            }

            uint16_t record_size = 0;
            memcpy(&record_size, fixed + 6, sizeof(record_size));
            if (record_size < NVTX_RECORD_MIN_SIZE ||
                record_size > NVTX_RECORD_MAX_SIZE ||
                record_size > records_end - record_offset) {
                g_extract_error = 1;
                record_offset += NVTX_RECORD_MIN_SIZE;
                continue;
            }

            struct nvtx_record record;
            memset(&record, 0, sizeof(record));
            if (fseek(fp, (long)record_offset, SEEK_SET) != 0 ||
                fread(&record, 1, record_size, fp) != record_size)
                return -1;
            if (nvtx_validate_record(&record, record_offset) != NVTX_STATUS_SUCCESS) {
                g_extract_error = 1;
                record_offset += record_size;
                continue;
            }
            nvtx_record_unpack_footer(&record);

            struct nvtx_record_resolved resolved;
            nvtx_record_resolve(&header, &record, &resolved);
            char timestamp[64], boot_uuid[37];
            format_timestamp(record.timestamp_utc_us, timestamp, sizeof(timestamp));
            nvtx_uuid_to_string(record.boot_session_id, boot_uuid, sizeof(boot_uuid));

            if (fprintf(out, "%u,", record.sequence) < 0 ||
                print_csv_field(out, timestamp, strlen(timestamp)) != 0 ||
                fputc(',', out) == EOF ||
                print_csv_field(out, record.event_code, sizeof(record.event_code)) != 0 ||
                fputc(',', out) == EOF ||
                print_csv_field(out, os_code, strlen(os_code)) != 0 ||
                fputc(',', out) == EOF) return -1;

            const char *severity =
                nvtx_severity_string((enum nvtx_severity)record.severity);
            if (print_csv_field(out, severity, strlen(severity)) != 0 ||
                fprintf(out, ",%u,%u,", record.failure, record.error_code) < 0 ||
                print_csv_field(out, resolved.component, strlen(resolved.component)) != 0 ||
                fputc(',', out) == EOF ||
                print_csv_field(out, resolved.source, strlen(resolved.source)) != 0 ||
                fputc(',', out) == EOF ||
                print_csv_field(out, resolved.task, strlen(resolved.task)) != 0 ||
                fprintf(out, ",%u,%u,", record.pid, record.cpu_id) < 0 ||
                print_csv_field(out, boot_uuid, strlen(boot_uuid)) != 0 ||
                fputc(',', out) == EOF ||
                print_csv_field(out, record.message, record.message_length) != 0 ||
                fputc('\n', out) == EOF)
                return -1;

            count++;
            record_offset += record_size;
        }
    }

    fprintf(stderr, "Extracted %u valid records\n", count);
    return 0;
}

static int sync_parent_directory(const char *path)
{
    char directory[1024];
    size_t length = strlen(path);
    if (length == 0 || length >= sizeof(directory))
        return -1;
    memcpy(directory, path, length + 1);
    char *slash = strrchr(directory, '/');
    if (!slash) {
        memcpy(directory, ".", 2);
    } else if (slash == directory) {
        slash[1] = '\\0';
    } else {
        *slash = '\\0';
    }
    int fd = open(directory, O_RDONLY);
    if (fd < 0)
        return -1;
    int result = fsync(fd);
    if (close(fd) != 0)
        result = -1;
    return result;
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <input.nvtx> [output.csv]\n", argv[0]);
        return 1;
    }

    const char *input_path = argv[1];
    const char *output_path = argc == 3 ? argv[2] : NULL;
    FILE *input = fopen(input_path, "rb");
    if (!input) {
        fprintf(stderr, "Error: cannot open '%s'\n", input_path);
        return 1;
    }

    if (output_path) {
        struct stat in_stat, out_stat;
        if (stat(input_path, &in_stat) == 0 &&
            stat(output_path, &out_stat) == 0 &&
            in_stat.st_dev == out_stat.st_dev && in_stat.st_ino == out_stat.st_ino) {
            fprintf(stderr, "Error: input and output refer to the same file\n");
            fclose(input);
            return 1;
        }
    }

    /* Validate the input before truncating/creating the output file. */
    if (fseek(input, 0, SEEK_END) != 0) {
        fclose(input);
        return 1;
    }
    long input_size = ftell(input);
    if (input_size < (long)NVTX_FILE_HEADER_SIZE ||
        (unsigned long)input_size > UINT32_MAX) {
        fprintf(stderr, "Error: invalid input size\n");
        fclose(input);
        return 1;
    }

    FILE *output = stdout;
    char temp_path[1024] = {0};
    int temp_fd = -1;
    if (output_path) {
        int n = snprintf(temp_path, sizeof(temp_path), "%s.tmp.XXXXXX", output_path);
        if (n < 0 || (size_t)n >= sizeof(temp_path)) {
            fprintf(stderr, "Error: output path is too long\\n");
            fclose(input);
            return 1;
        }
        temp_fd = mkstemp(temp_path);
        if (temp_fd < 0) {
            fprintf(stderr, "Error: cannot create temporary output for '%s'\\n",
                    output_path);
            fclose(input);
            return 1;
        }
        output = fdopen(temp_fd, "w");
        if (!output) {
            close(temp_fd);
            unlink(temp_path);
            fclose(input);
            return 1;
        }
    }

    int result = extract_file(input, output, input_path);
    if (fflush(output) != 0)
        result = -1;
    if (output != stdout) {
        if (result == 0 && !g_extract_error &&
            fsync(fileno(output)) != 0)
            result = -1;
        if (fclose(output) != 0)
            result = -1;
    }
    if (fclose(input) != 0)
        result = -1;

    if (output_path) {
        if (result == 0 && !g_extract_error &&
            rename(temp_path, output_path) == 0) {
            if (sync_parent_directory(output_path) != 0)
                result = -1;
        } else {
            unlink(temp_path);
            result = -1;
        }
    }
    return result == 0 && !g_extract_error ? 0 : 1;
}
