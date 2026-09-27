/**
 * nvtx_extractor.c - NVTX binary log to CSV extractor
 *
 * Reads NVTX binary log files (EVTX-grade chunked format) and extracts
 * records to CSV format. Supports variable-length messages up to 500 chars.
 */

#include "nvtx.h"
#include "nvtx_format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <input.nvtx> [output.csv]\n", prog);
    fprintf(stderr, "If output.csv is omitted, prints to stdout.\n");
}

static void format_timestamp(uint64_t us, char *buf, size_t buf_size)
{
    time_t sec = (time_t)(us / 1000000);
    struct tm tm;
    gmtime_r(&sec, &tm);
    snprintf(buf, buf_size, "%04d-%02d-%02dT%02d:%02d:%02d.%06lu",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec,
             (unsigned long)(us % 1000000));
}

/* Print a CSV-safe message (escape double quotes) */
static void print_csv_message(FILE *out, const char *msg, uint16_t len)
{
    int need_quote = 0;
    for (uint16_t i = 0; i < len; i++) {
        if (msg[i] == '"' || msg[i] == ',' || msg[i] == '\n' || msg[i] == '\r') {
            need_quote = 1;
            break;
        }
    }

    if (need_quote)
        fputc('"', out);

    for (uint16_t i = 0; i < len; i++) {
        if (msg[i] == '"')
            fputs("\"\"", out);
        else
            fputc(msg[i], out);
    }

    if (need_quote)
        fputc('"', out);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    const char *input_path  = argv[1];
    const char *output_path = (argc > 2) ? argv[2] : NULL;

    FILE *fp = fopen(input_path, "rb");
    if (!fp) {
        fprintf(stderr, "Error: cannot open '%s'\n", input_path);
        return 1;
    }

    FILE *out = stdout;
    if (output_path) {
        out = fopen(output_path, "w");
        if (!out) {
            fprintf(stderr, "Error: cannot open '%s' for writing\n", output_path);
            fclose(fp);
            return 1;
        }
    }

    /* Read file header */
    struct nvtx_file_header header;
    if (fread(&header, sizeof(header), 1, fp) != 1) {
        fprintf(stderr, "Error: cannot read header\n");
        fclose(fp);
        if (out != stdout) fclose(out);
        return 1;
    }

    enum nvtx_status st = nvtx_validate_header(&header, 0);
    if (st != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: invalid header (status %d)\n", st);
        fclose(fp);
        if (out != stdout) fclose(out);
        return 1;
    }

    /* Print CSV header */
    fprintf(out, "Sequence,Timestamp,EventCode,OSCode,Severity,Failure,ErrorCode,"
                 "Component,Source,Task,PID,CPUID,BootSessionID,Message\n");

    /* Iterate chunks and extract records */
    int count = 0;
    uint32_t chunk_offset = header.first_chunk_offset;

    while (chunk_offset + NVTX_CHUNK_HEADER_SIZE <= header.file_size) {
        struct nvtx_chunk_header chunk_hdr;
        if (fseek(fp, chunk_offset, SEEK_SET) != 0)
            break;
        if (fread(&chunk_hdr, sizeof(chunk_hdr), 1, fp) != 1)
            break;

        if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0) {
            chunk_offset += NVTX_CHUNK_SIZE;
            continue;
        }

        /* Read records in this chunk (variable-length) */
        uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                           chunk_hdr.records_data_size;

        while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
               rec_offset + NVTX_RECORD_MIN_SIZE <= header.file_size) {

            /* Read fixed header to get record_size */
            uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
            if (fseek(fp, rec_offset, SEEK_SET) != 0)
                break;
            if (fread(fixed_buf, NVTX_RECORD_MIN_SIZE, 1, fp) != 1)
                break;

            /* Skip free-space records */
            if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
                if (free_size == 0)
                    free_size = NVTX_RECORD_MIN_SIZE;
                rec_offset += NVTX_ALIGN_RECORD(free_size);
                continue;
            }

            /* Get on-disk size */
            uint16_t on_disk_size = 0;
            memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));

            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE ||
                rec_offset + on_disk_size > rec_end ||
                rec_offset + on_disk_size > header.file_size) {
                rec_offset += NVTX_RECORD_MIN_SIZE;
                continue;
            }

            struct nvtx_record rec;
            memset(&rec, 0, sizeof(rec));
            memcpy(&rec, fixed_buf, NVTX_RECORD_MIN_SIZE);
            if (on_disk_size > NVTX_RECORD_MIN_SIZE) {
                if (fseek(fp, rec_offset + NVTX_RECORD_MIN_SIZE, SEEK_SET) != 0)
                    break;
                if (fread((uint8_t *)&rec + NVTX_RECORD_MIN_SIZE,
                          on_disk_size - NVTX_RECORD_MIN_SIZE, 1, fp) != 1)
                    break;
            }

            st = nvtx_validate_record(&rec, rec_offset);
            if (st != NVTX_STATUS_SUCCESS) {
                rec_offset += on_disk_size;
                continue;
            }

            /* Unpack CRC+marker from message buffer */
            nvtx_record_unpack_footer(&rec);

            char ts_buf[64];
            char uuid_buf[37];
            format_timestamp(rec.timestamp_utc_us, ts_buf, sizeof(ts_buf));
            nvtx_uuid_to_string(rec.boot_session_id, uuid_buf, sizeof(uuid_buf));

            struct nvtx_record_resolved resolved;
            nvtx_record_resolve(&header, &rec, &resolved);

            /* Write CSV fields */
            fprintf(out, "%u,%s,%.8s,%.16s,%s,%u,%u,%s,%s,",
                    rec.sequence, ts_buf, rec.event_code,
                    header.os_code,
                    nvtx_severity_string((enum nvtx_severity)rec.severity),
                    rec.failure, rec.error_code,
                    resolved.component, resolved.source);

            /* Task */
            fprintf(out, "%s,", resolved.task);

            fprintf(out, "%u,%u,%s,",
                    rec.pid, rec.cpu_id, uuid_buf);

            /* Variable-length message */
            print_csv_message(out, rec.message, rec.message_length);
            fputc('\n', out);

            count++;
            rec_offset += on_disk_size;
        }

        chunk_offset += NVTX_CHUNK_SIZE;
    }

    fprintf(stderr, "Extracted %d records\n", count);

    fclose(fp);
    if (out != stdout) fclose(out);
    return 0;
}
