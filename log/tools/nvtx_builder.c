/**
 * nvtx_builder.c - NVTX binary log builder tool
 *
 * Creates NVTX binary log files from command-line events.
 * No default entries — every event must be provided via CLI.
 *
 * Usage:
 *   nvtx_builder -o output.nvtx -e BOOT0001 -s INFO -c NBLD -S boot -t init_start -m "Started"
 *   nvtx_builder -o output.nvtx --events BOOT0001,BOOT0002,BOOT0010
 */

#include "nvtx.h"
#include "nvtx_format.h"

#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>

static uint64_t get_current_time_us(void *ctx)
{
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static void generate_random_uuid(uint8_t out[16], void *ctx)
{
    (void)ctx;
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) {
        size_t got = fread(out, 1, 16, f);
        (void)fclose(f);
        if (got == 16)
            return;
    }
    /* UUID failure is explicit; never substitute predictable pseudo-randomness. */
    memset(out, 0, 16);
}

/* POSIX file I/O for host tools */
static int host_open(const char *path, void **handle)
{
    if (!path || !handle)
        return -1;
    FILE *f = fopen(path, "r+b");
    if (!f && errno == ENOENT)
        f = fopen(path, "w+b");
    if (!f)
        return -1;
    *handle = f;
    return 0;
}

static int host_read(void *handle, uint32_t offset, void *buf, uint32_t size)
{
    FILE *f = (FILE *)handle;
    if (fseek(f, offset, SEEK_SET) != 0)
        return -1;
    return (fread(buf, 1, size, f) == size) ? 0 : -1;
}

static int host_write(void *handle, uint32_t offset, const void *buf, uint32_t size)
{
    FILE *f = (FILE *)handle;
    if (fseek(f, offset, SEEK_SET) != 0)
        return -1;
    return (fwrite(buf, 1, size, f) == size) ? 0 : -1;
}

static int host_truncate(void *handle, uint32_t new_size)
{
    FILE *f = (FILE *)handle;
    return (ftruncate(fileno(f), new_size) == 0) ? 0 : -1;
}

static int host_sync(void *handle)
{
    FILE *fp = (FILE *)handle;
    return (fflush(fp) == 0 && fsync(fileno(fp)) == 0) ? 0 : -1;
}

static int host_close(void *handle)
{
    return (fclose((FILE *)handle) == 0) ? 0 : -1;
}

static int host_get_size(void *handle, uint32_t *out_size)
{
    FILE *f = (FILE *)handle;
    if (!f || !out_size)
        return -1;
    long cur = ftell(f);
    if (cur < 0 || fseek(f, 0, SEEK_END) != 0)
        return -1;
    long size = ftell(f);
    if (fseek(f, cur, SEEK_SET) != 0 || size < 0 ||
        (unsigned long)size > UINT32_MAX)
        return -1;
    *out_size = (uint32_t)size;
    return 0;
}

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage: %s -o <output.nvtx> [options]\n", prog);
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  -o <file>         Output NVTX file path\n");
    fprintf(stderr, "  -e <event_code>   Event code (e.g. BOOT0001)\n");
    fprintf(stderr, "  -s <severity>     Severity: INFO, WARN, CRITICAL\n");
    fprintf(stderr, "  -f <0|1>          Failure flag (0 or 1)\n");
    fprintf(stderr, "  -E <error_code>   Error code (integer)\n");
    fprintf(stderr, "  -c <component>    Component (e.g. NBLD, NBM_)\n");
    fprintf(stderr, "  -S <source>       Source (e.g. boot)\n");
    fprintf(stderr, "  -t <task>         Task (e.g. nbt_open)\n");
    fprintf(stderr, "  -p <pid>          Process ID (default 0)\n");
    fprintf(stderr, "  -C <cpuid>        CPU ID (default 0)\n");
    fprintf(stderr, "  -m <message>      Human-readable message\n");
    fprintf(stderr, "  --events <list>   Write multiple events from comma-separated list\n");
    fprintf(stderr, "                    Format: CODE:SEVERITY:COMPONENT:SOURCE:TASK:MESSAGE\n");
    fprintf(stderr, "  --stdin           Read events from stdin (one per line)\n");
    fprintf(stderr, "  --reset           Reset (clear) the output file before writing\n");
}

static int write_event_from_args(NVTX_LOGGER *logger,
                                 const char *event_code,
                                 const char *severity,
                                 int failure,
                                 uint32_t error_code,
                                 const char *component,
                                 const char *source,
                                 const char *task,
                                 uint32_t pid,
                                 uint16_t cpuid,
                                 const char *message)
{
    enum nvtx_severity sev = NVTX_SEVERITY_INFO;
    if (severity)
        sev = nvtx_parse_severity(severity);

    enum nvtx_status st = nvtx_write_event(
        logger, event_code, (uint8_t)sev, (uint8_t)failure, error_code,
        component ? component : "NBLD",
        source ? source : "boot",
        task ? task : "",
        pid, cpuid, NULL,
        message ? message : "");

    if (st != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error writing event %s: status %d\n", event_code, st);
        return 1;
    }
    return 0;
}

static int parse_and_write_csv_line(NVTX_LOGGER *logger, const char *line)
{
    /* Format: CODE:SEVERITY:COMPONENT:SOURCE:TASK:MESSAGE */
    char buf[256];
    strncpy(buf, line, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    /* strip trailing newline */
    size_t len = strlen(buf);
    while (len > 0 && (buf[len-1] == '\n' || buf[len-1] == '\r'))
        buf[--len] = '\0';

    if (len == 0)
        return 0;

    char *fields[6] = {0};
    int field_count = 0;
    char *tok = buf;
    char *sep;

    for (int i = 0; i < 6; i++) {
        fields[i] = tok;
        sep = strchr(tok, ':');
        if (sep) {
            *sep = '\0';
            tok = sep + 1;
        } else if (i < 5) {
            /* not enough fields — fill remaining with empty */
            for (int j = i + 1; j < 6; j++)
                fields[j] = "";
            field_count = 6;
            break;
        }
        field_count++;
    }

    if (field_count < 6)
        return 0;

    return write_event_from_args(logger,
        fields[0], fields[1], 0, 0,
        fields[2], fields[3], fields[4], 0, 0, fields[5]);
}

int main(int argc, char **argv)
{
    const char *output_path = NULL;
    const char *event_code  = NULL;
    const char *severity    = NULL;
    int failure             = 0;
    uint32_t error_code     = 0;
    const char *component   = NULL;
    const char *source      = NULL;
    const char *task        = NULL;
    uint32_t pid            = 0;
    uint16_t cpuid          = 0;
    const char *message     = NULL;
    const char *events_list = NULL;
    int read_stdin          = 0;
    int do_reset            = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
            output_path = argv[++i];
        else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc)
            event_code = argv[++i];
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
            severity = argv[++i];
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
            failure = atoi(argv[++i]);
        else if (strcmp(argv[i], "-E") == 0 && i + 1 < argc)
            error_code = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc)
            component = argv[++i];
        else if (strcmp(argv[i], "-S") == 0 && i + 1 < argc)
            source = argv[++i];
        else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc)
            task = argv[++i];
        else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc)
            pid = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "-C") == 0 && i + 1 < argc)
            cpuid = (uint16_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "-m") == 0 && i + 1 < argc)
            message = argv[++i];
        else if (strcmp(argv[i], "--events") == 0 && i + 1 < argc)
            events_list = argv[++i];
        else if (strcmp(argv[i], "--stdin") == 0)
            read_stdin = 1;
        else if (strcmp(argv[i], "--reset") == 0)
            do_reset = 1;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
    }

    if (!output_path) {
        fprintf(stderr, "Error: output path (-o) required\n");
        print_usage(argv[0]);
        return 1;
    }

    nvtx_file_ops ops = {
        .open     = host_open,
        .read     = host_read,
        .write    = host_write,
        .truncate = host_truncate,
        .sync     = host_sync,
        .close    = host_close,
        .get_size = host_get_size,
    };

    nvtx_timestamp_provider ts = { .get_utc_us = get_current_time_us, .context = NULL };
    nvtx_uuid_provider uuid = { .generate = generate_random_uuid, .context = NULL };

    NVTX_LOGGER *logger = NULL;
    enum nvtx_status st = nvtx_init(&logger, &ops, ts, uuid);
    if (st != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: nvtx_init failed (status %d)\n", st);
        return 1;
    }

    /* Open or create the file */
    if (do_reset) {
        /* Create fresh file */
        nvtx_builder_config cfg = {
            .output_path       = output_path,
            .file_ops          = &ops,
            .timestamp         = ts,
            .uuid              = uuid,
            .machine_uuid_str  = NULL,
            .registry_version  = 0,
        };
        st = nvtx_create_file(logger, &cfg);
        if (st != NVTX_STATUS_SUCCESS) {
            fprintf(stderr, "Error: nvtx_create_file failed (status %d)\n", st);
            nvtx_destroy(logger);
            return 1;
        }
    } else {
        /* Create only when the path is genuinely absent. Never turn an
         * I/O error, unsupported version, or corrupt log into destructive
         * recreation: preserve the original for forensic recovery. */
        st = nvtx_open(logger, output_path);
        if (st == NVTX_STATUS_NOT_FOUND) {
            nvtx_builder_config cfg = {
                .output_path       = output_path,
                .file_ops          = &ops,
                .timestamp         = ts,
                .uuid              = uuid,
                .machine_uuid_str  = NULL,
                .registry_version  = 0,
            };
            st = nvtx_create_file(logger, &cfg);
        }
        if (st != NVTX_STATUS_SUCCESS) {
            fprintf(stderr, "Error: refusing to overwrite '%s' (status %d)\n",
                    output_path, st);
            nvtx_destroy(logger);
            return 1;
        }
    }

    int errors = 0;

    /* Single event from CLI args */
    if (event_code) {
        errors += write_event_from_args(logger, event_code, severity, failure,
                                        error_code, component, source, task,
                                        pid, cpuid, message);
    }

    /* Multiple events from --events list */
    if (events_list) {
        char *list_copy = strdup(events_list);
        char *saveptr = NULL;
        char *token = strtok_r(list_copy, ",", &saveptr);
        while (token) {
            /* Format: CODE:SEVERITY:COMPONENT:SOURCE:TASK:MESSAGE */
            errors += parse_and_write_csv_line(logger, token);
            token = strtok_r(NULL, ",", &saveptr);
        }
        free(list_copy);
    }

    /* Read events from stdin */
    if (read_stdin) {
        char line[256];
        while (fgets(line, sizeof(line), stdin))
            errors += parse_and_write_csv_line(logger, line);
    }

    /* Finalize */
    st = nvtx_finalize(logger);
    if (st != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: nvtx_finalize failed (status %d)\n", st);
        errors++;
    }

    nvtx_destroy(logger);

    if (errors == 0)
        printf("Successfully wrote events to %s\n", output_path);

    return errors;
}
