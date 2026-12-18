/**
 * nvtxdump.c - NVTX binary log full dumper tool
 *
 * Reads Nebulon's native NVTX chunked binary log files and displays
 * them in human-readable text and Windows Event XML formats. Supports variable-length records.
 */

#include "nvtx.h"
#include "nvtx_format.h"
#include "nvtx_builtin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <input.nvtx> [options]\n", prog);
    fprintf(stderr, "Output formats (default: XML):\n");
    fprintf(stderr, "  -L, --legacy      Output in legacy text format\n");
    fprintf(stderr, "  -j, --json        Output in JSON format\n");
    fprintf(stderr, "  -x, --xml         Output in XML format (default)\n");
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  --all             Show all records across all boot logs\n");
    fprintf(stderr, "  -v, --verbose     Show full header/footer/chunk details (text mode)\n");
    fprintf(stderr, "  -r, --raw         Show raw hex dump of each record (text mode)\n");
    fprintf(stderr, "  -s <severity>     Filter by severity (INFO, WARN, CRITICAL)\n");
    fprintf(stderr, "  -e <event_code>   Filter by event code (e.g. BOOT0001)\n");
    fprintf(stderr, "  --start <epoch_us>  Filter: records after this timestamp\n");
    fprintf(stderr, "  --end <epoch_us>    Filter: records before this timestamp\n");
    fprintf(stderr, "  -k, --integrity-key <file>  32-byte NVTX HMAC key (mode 0600)\n");
}

static void print_hex(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        printf("%02x ", data[i]);
        if ((i + 1) % 16 == 0 && i + 1 < len)
            printf("\n  ");
    }
}

static void format_timestamp(uint64_t us, char *buf, size_t buf_size)
{
    uint64_t seconds = us / UINT64_C(1000000);
    time_t sec = (time_t)seconds;
    struct tm tm_value;
    memset(&tm_value, 0, sizeof(tm_value));
    if ((uint64_t)sec != seconds || !gmtime_r(&sec, &tm_value)) {
        /* Invalid/out-of-range timestamps must not produce uninitialized XML. */
        (void)snprintf(buf, buf_size, "1970-01-01T00:00:00.000000");
        return;
    }
    (void)snprintf(buf, buf_size, "%04d-%02d-%02dT%02d:%02d:%02d.%06lu",
                   tm_value.tm_year + 1900, tm_value.tm_mon + 1,
                   tm_value.tm_mday, tm_value.tm_hour, tm_value.tm_min,
                   tm_value.tm_sec, (unsigned long)(us % UINT64_C(1000000)));
}

static void print_header(const struct nvtx_file_header *hdr, int verbose)
{
    char uuid_str[37];

    printf("=== NVTX File Header ===\n");
    printf("  Magic:            %.4s\n", hdr->magic);
    printf("  Version:          %u.%u\n", hdr->format_version_major, hdr->format_version_minor);
    printf("  Record version:   %u\n", hdr->record_version);
    printf("  Header size:      %u bytes\n", hdr->header_size);
    printf("  OS Code:          %.16s\n", hdr->os_code);
    printf("  Architecture:     %u (0=x86_64)\n", hdr->architecture);
    printf("  Endianness:       %u (0=LE)\n", hdr->endianness);
    printf("  Total records:    %u\n", hdr->total_record_count);
    printf("  Global sequence:  %lu\n", (unsigned long)hdr->global_sequence);
    printf("  Chunk count:      %u\n", hdr->chunk_count);

    nvtx_uuid_to_string(hdr->log_uuid, uuid_str, sizeof(uuid_str));
    printf("  Log UUID:         %s\n", uuid_str);

    nvtx_uuid_to_string(hdr->boot_uuid, uuid_str, sizeof(uuid_str));
    printf("  Boot UUID:        %s\n", uuid_str);

    nvtx_uuid_to_string(hdr->machine_uuid, uuid_str, sizeof(uuid_str));
    printf("  Machine UUID:     %s\n", uuid_str);

    if (verbose) {
        char ts_buf[64];
        format_timestamp(hdr->creation_time_utc_us, ts_buf, sizeof(ts_buf));
        printf("  Created:          %s\n", ts_buf);

        format_timestamp(hdr->modification_time_utc_us, ts_buf, sizeof(ts_buf));
        printf("  Modified:         %s\n", ts_buf);

        printf("  First chunk at:   0x%08x\n", hdr->first_chunk_offset);
        printf("  Last chunk at:    0x%08x\n", hdr->last_chunk_offset);
        printf("  File size:        %u bytes\n", hdr->file_size);
        printf("  Registry version: %u\n", hdr->registry_version);
        printf("  Header checksum:  0x%08x\n", hdr->header_checksum);
        printf("  Flags:            0x%04x%s\n", hdr->flags,
               (hdr->flags & 1) ? " (DIRTY)" : "");
    }

    printf("\n");
}

static void print_chunk_header(const struct nvtx_chunk_header *ch, int index, int verbose)
{
    char uuid_str[37];
    printf("  --- Chunk %d ---\n", index);
    printf("    Magic:          %.4s\n", ch->magic);
    printf("    Size:           %u bytes\n", ch->chunk_size);
    printf("    Header size:    %u bytes\n", ch->header_size);
    printf("    Records:        %u (data %u bytes)\n", ch->record_count, ch->records_data_size);
    printf("    Record IDs:     %lu..%lu\n",
           (unsigned long)ch->first_record_id, (unsigned long)ch->last_record_id);

    if (verbose) {
        nvtx_uuid_to_string(ch->chunk_uuid, uuid_str, sizeof(uuid_str));
        printf("    Chunk UUID:     %s\n", uuid_str);
        printf("    Header CRC32:   0x%08x\n", ch->header_crc32);
        printf("    Records CRC32:  0x%08x\n", ch->records_crc32);
        printf("    Flags:          0x%04x%s\n", ch->flags,
               (ch->flags & 1) ? " (DIRTY)" : "");
        char ts_buf[64];
        format_timestamp(ch->chunk_creation_utc_us, ts_buf, sizeof(ts_buf));
        printf("    Created:        %s\n", ts_buf);
    }
}

static void print_record(const struct nvtx_file_header *header,
                         const struct nvtx_record *rec, uint16_t disk_size,
                         int index, int verbose, int raw)
{
    char ts_buf[64];

    if (raw) {
        printf("  [RAW %04d size=%u] ", index, disk_size);
        print_hex((const uint8_t *)rec, disk_size);
        printf("\n");
        return;
    }

    format_timestamp(rec->timestamp_utc_us, ts_buf, sizeof(ts_buf));

    struct nvtx_record_resolved resolved;
    nvtx_record_resolve(header, rec, &resolved);

    /* Print only the actual message bytes */
    char msg_buf[NVTX_MAX_MESSAGE_LENGTH + 1];
    uint16_t msg_len = rec->message_length;
    if (msg_len > NVTX_MAX_MESSAGE_LENGTH)
        msg_len = NVTX_MAX_MESSAGE_LENGTH;
    memcpy(msg_buf, rec->message, msg_len);
    msg_buf[msg_len] = '\0';

    printf("  [%04d] %s  %-8s %-8s %-16s  %s",
           index, ts_buf,
           nvtx_severity_string((enum nvtx_severity)rec->severity),
           resolved.component,
           resolved.task[0] ? resolved.task : "-",
           msg_buf[0] ? msg_buf : "");

    if (rec->failure)
        printf("  [FAIL err=%u]", rec->error_code);

    if (verbose) {
        printf("  seq=%u pid=%u cpu=%u fl=0x%04x sz=%u",
               rec->sequence, rec->pid, rec->cpu_id, rec->flags, disk_size);

        char uuid_str[37];
        nvtx_uuid_to_string(rec->boot_session_id, uuid_str, sizeof(uuid_str));
        printf("  boot=%s", uuid_str);

        printf("  crc=0x%08x", rec->record_checksum);
    }

    printf("\n");
}

static void xml_print_escaped(const char *text)
{
    if (!text)
        return;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = 0;
        size_t width = 0;
        if (*p < 0x80u) {
            cp = *p;
            width = 1;
        } else if (*p >= 0xC2u && *p <= 0xDFu &&
                   (p[1] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(p[0] & 0x1Fu) << 6) |
                 (uint32_t)(p[1] & 0x3Fu);
            width = 2;
        } else if (*p >= 0xE0u && *p <= 0xEFu &&
                   p[1] != 0 && p[2] != 0 &&
                   (p[1] & 0xC0u) == 0x80u &&
                   (p[2] & 0xC0u) == 0x80u &&
                   !(*p == 0xE0u && p[1] < 0xA0u) &&
                   !(*p == 0xEDu && p[1] >= 0xA0u)) {
            cp = ((uint32_t)(p[0] & 0x0Fu) << 12) |
                 ((uint32_t)(p[1] & 0x3Fu) << 6) |
                 (uint32_t)(p[2] & 0x3Fu);
            width = 3;
        } else if (*p >= 0xF0u && *p <= 0xF4u &&
                   p[1] != 0 && p[2] != 0 && p[3] != 0 &&
                   (p[1] & 0xC0u) == 0x80u &&
                   (p[2] & 0xC0u) == 0x80u &&
                   (p[3] & 0xC0u) == 0x80u &&
                   !(*p == 0xF0u && p[1] < 0x90u) &&
                   !(*p == 0xF4u && p[1] > 0x8Fu)) {
            cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                 ((uint32_t)(p[1] & 0x3Fu) << 12) |
                 ((uint32_t)(p[2] & 0x3Fu) << 6) |
                 (uint32_t)(p[3] & 0x3Fu);
            width = 4;
        } else {
            fputs("&#xFFFD;", stdout);
            ++p;
            continue;
        }

        if ((cp < 0x20u && cp != 0x09u && cp != 0x0Au && cp != 0x0Du) ||
            cp == 0xFFFEu || cp == 0xFFFFu) {
            fputs("&#xFFFD;", stdout);
            p += width;
            continue;
        }

        if (width == 1) {
            switch ((unsigned char)cp) {
            case '&':  fputs("&amp;", stdout); break;
            case '<':  fputs("&lt;", stdout); break;
            case '>':  fputs("&gt;", stdout); break;
            case '"':  fputs("&quot;", stdout); break;
            case '\'': fputs("&apos;", stdout); break;
            default:   fputc((int)cp, stdout); break;
            }
        } else {
            (void)fwrite(p, 1, width, stdout);
        }
        p += width;
    }
}

static unsigned int xml_event_id(const char event_code[8])
{
    unsigned int value = 0;
    unsigned int base = 10;
    for (size_t i = 4; i < 8; ++i) {
        if ((event_code[i] >= 'A' && event_code[i] <= 'F') ||
            (event_code[i] >= 'a' && event_code[i] <= 'f')) {
            base = 16;
            break;
        }
    }
    for (size_t i = 4; i < 8; ++i) {
        unsigned int digit;
        if (event_code[i] >= '0' && event_code[i] <= '9')
            digit = (unsigned int)(event_code[i] - '0');
        else if (event_code[i] >= 'A' && event_code[i] <= 'F')
            digit = (unsigned int)(event_code[i] - 'A') + 10u;
        else if (event_code[i] >= 'a' && event_code[i] <= 'f')
            digit = (unsigned int)(event_code[i] - 'a') + 10u;
        else
            return 0;
        value = value * base + digit;
    }
    return value;
}

static unsigned int xml_event_level(uint8_t severity)
{
    switch (severity) {
    case NVTX_SEVERITY_CRITICAL: return 1; /* Windows Critical */
    case NVTX_SEVERITY_WARN:     return 3; /* Windows Warning */
    case NVTX_SEVERITY_INFO:     return 4; /* Windows Information */
    default:                     return 0; /* LogAlways / unspecified */
    }
}

/*
 * Emit the Windows Event schema's query/export XML shape. This is an
 * interoperable XML export, not a native Microsoft .evtx binary encoder.
 */
static void print_record_xml(const struct nvtx_file_header *header,
                             const struct nvtx_record *rec, int index)
{
    (void)index;
    char timestamp[64];
    char boot_uuid[37];
    char machine_uuid[37];
    char fallback_provider[32];
    char number[64];
    char keyword_text[32];
    char event_code[9];
    memcpy(event_code, rec->event_code, 8);
    event_code[8] = '\0';

    struct nvtx_record_resolved resolved;
    nvtx_record_resolve(header, rec, &resolved);
    format_timestamp(rec->timestamp_utc_us, timestamp, sizeof(timestamp));
    nvtx_uuid_to_string(rec->boot_session_id, boot_uuid, sizeof(boot_uuid));
    nvtx_uuid_to_string(header->machine_uuid, machine_uuid, sizeof(machine_uuid));

    const nvtx_event_manifest *event =
        nvtx_builtin_find_event(event_code);
    const nvtx_provider_manifest *provider =
        event ? nvtx_builtin_find_provider(event->provider_guid) : NULL;

    (void)snprintf(fallback_provider, sizeof(fallback_provider),
                   "Nebulon-%.*s", (int)sizeof(resolved.component),
                   resolved.component);
    const char *provider_name = provider ? provider->name : fallback_provider;
    const char *provider_guid = provider ? provider->guid : "";
    const char *channel_name = event ? event->channel_name : "Nebulon/Boot";
    unsigned int event_id = event ? event->event_id :
        xml_event_id(event_code);
    unsigned int version = event ? event->version : 0u;
    unsigned int level = event ? event->level : xml_event_level(rec->severity);
    unsigned int task = event ? event->task : 0u;
    unsigned int opcode = event ? event->opcode : 0u;
    unsigned long long keywords = event ?
        (unsigned long long)event->keywords : 0ULL;

    char message[NVTX_MAX_MESSAGE_LENGTH + 1];
    size_t message_length = rec->message_length;
    if (message_length > NVTX_MAX_MESSAGE_LENGTH)
        message_length = NVTX_MAX_MESSAGE_LENGTH;
    memcpy(message, rec->message, message_length);
    message[message_length] = '\0';

    printf("  <Event xmlns=\"http://schemas.microsoft.com/win/2004/08/events/event\">\n");
    printf("    <System>\n");
    printf("      <Provider Name=\"");
    xml_print_escaped(provider_name);
    printf("\"");
    if (provider_guid[0]) {
        printf(" Guid=\"{");
        xml_print_escaped(provider_guid);
        printf("}\"");
    }
    printf(" />\n");
    printf("      <EventID>%u</EventID>\n", event_id);
    printf("      <Version>%u</Version>\n", version);
    printf("      <Level>%u</Level>\n", level);
    printf("      <Task>%u</Task>\n", task);
    printf("      <Opcode>%u</Opcode>\n", opcode);
    (void)snprintf(keyword_text, sizeof(keyword_text), "0x%llX", keywords);
    printf("      <Keywords>%s</Keywords>\n", keyword_text);
    printf("      <TimeCreated SystemTime=\"%sZ\" />\n", timestamp);
    printf("      <EventRecordID>%u</EventRecordID>\n", rec->sequence);
    printf("      <Correlation ActivityID=\"{%s}\" />\n", boot_uuid);
    printf("      <Execution ProcessID=\"%u\" />\n", rec->pid);
    printf("      <Channel>");
    xml_print_escaped(channel_name);
    printf("</Channel>\n");
    printf("      <Computer>Nebulon-%s</Computer>\n", machine_uuid);
    printf("      <Security />\n");
    printf("    </System>\n");
    printf("    <EventData>\n");
#define NVTX_XML_DATA(name, value) do { \
        printf("      <Data Name=\"" name "\">"); \
        xml_print_escaped(value); \
        printf("</Data>\n"); \
    } while (0)
    NVTX_XML_DATA("EventCode", event_code);
    NVTX_XML_DATA("ProviderGuid", provider_guid);
    NVTX_XML_DATA("ProviderName", provider_name);
    (void)snprintf(number, sizeof(number), "%u", event_id);
    NVTX_XML_DATA("EventId", number);
    NVTX_XML_DATA("OSCode", header->os_code);
    NVTX_XML_DATA("Severity", nvtx_severity_string((enum nvtx_severity)rec->severity));
    NVTX_XML_DATA("Component", resolved.component);
    NVTX_XML_DATA("Source", resolved.source);
    NVTX_XML_DATA("TaskName", resolved.task);
    if (event && event->message_template && event->message_template[0])
        NVTX_XML_DATA("MessageTemplate", event->message_template);
    (void)snprintf(number, sizeof(number), "%u", rec->failure ? 1u : 0u);
    NVTX_XML_DATA("Failure", number);
    (void)snprintf(number, sizeof(number), "%u", rec->error_code);
    NVTX_XML_DATA("ErrorCode", number);
    NVTX_XML_DATA("Message", message);
    NVTX_XML_DATA("BootSessionID", boot_uuid);
    (void)snprintf(number, sizeof(number), "%u", rec->cpu_id);
    NVTX_XML_DATA("CPU", number);
    (void)snprintf(number, sizeof(number), "%u", rec->sequence);
    NVTX_XML_DATA("Sequence", number);
#undef NVTX_XML_DATA
    printf("    </EventData>\n");
    printf("  </Event>\n");
}

static void print_footer(const struct nvtx_file_footer *ftr, int verbose)
{
    printf("\n=== NVTX File Footer ===\n");
    printf("  Magic:            %.4s\n", ftr->magic);
    printf("  Footer size:      %u bytes\n", ftr->footer_size);
    printf("  Valid records:    %u\n", ftr->valid_record_count);
    printf("  Highest sequence: %u\n", ftr->highest_sequence);

    if (verbose) {
        char uuid_str[37];
        nvtx_uuid_to_string(ftr->file_uuid, uuid_str, sizeof(uuid_str));
        printf("  File UUID:        %s\n", uuid_str);

        char ts_buf[64];
        format_timestamp(ftr->last_event_time_utc_us, ts_buf, sizeof(ts_buf));
        printf("  Last event at:    %s\n", ts_buf);

        printf("  Last valid rec id:%lu\n", (unsigned long)ftr->last_valid_record_id);
        printf("  Footer checksum:  0x%08x\n", ftr->footer_checksum);
        printf("  Commit marker:    %.4s\n", ftr->commit_marker);
    }
}

static int nvtxdump_host_open(const char *path, void **handle)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return -1;
    *handle = fp;
    return 0;
}
static int nvtxdump_host_read(void *handle, uint32_t offset, void *buf, uint32_t size)
{
    FILE *fp = (FILE *)handle;
    return fseek(fp, (long)offset, SEEK_SET) == 0 &&
           fread(buf, 1, size, fp) == size ? 0 : -1;
}
static int nvtxdump_host_write(void *handle, uint32_t offset, const void *buf, uint32_t size)
{
    (void)handle; (void)offset; (void)buf; (void)size;
    return -1;
}
static int nvtxdump_host_truncate(void *handle, uint32_t size)
{
    (void)handle; (void)size;
    return -1;
}
static int nvtxdump_host_sync(void *handle)
{
    (void)handle;
    return -1;
}
static int nvtxdump_host_close(void *handle)
{
    return fclose((FILE *)handle) == 0 ? 0 : -1;
}
static int nvtxdump_host_size(void *handle, uint32_t *size)
{
    FILE *fp = (FILE *)handle;
    long old = ftell(fp);
    if (!size || old < 0 || fseek(fp, 0, SEEK_END) != 0)
        return -1;
    long end = ftell(fp);
    if (end < 0 || (unsigned long)end > UINT32_MAX ||
        fseek(fp, old, SEEK_SET) != 0)
        return -1;
    *size = (uint32_t)end;
    return 0;
}
static uint64_t nvtxdump_time(void *context) { (void)context; return 0; }
static void nvtxdump_uuid(uint8_t out[16], void *context)
{
    (void)context;
    memset(out, 0, 16);
}
static const nvtx_file_ops nvtxdump_file_ops = {
    nvtxdump_host_open, nvtxdump_host_read, nvtxdump_host_write,
    nvtxdump_host_truncate, nvtxdump_host_sync, nvtxdump_host_close,
    nvtxdump_host_size, NULL, NULL
};

static int verify_log_authentication(const char *path, const uint8_t *key)
{
    NVTX_LOGGER *logger = NULL;
    nvtx_timestamp_provider ts = { nvtxdump_time, NULL };
    nvtx_uuid_provider uuid = { nvtxdump_uuid, NULL };
    enum nvtx_status status = nvtx_init(&logger, &nvtxdump_file_ops, ts, uuid);
    if (status != NVTX_STATUS_SUCCESS)
        return -1;
    if (key) {
        status = nvtx_set_integrity_key(logger, key);
        if (status != NVTX_STATUS_SUCCESS) {
            nvtx_destroy(logger);
            return -1;
        }
    }
    status = nvtx_open(logger, path);
    if (status != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: NVTX authentication/validation failed for '%s' (status %d)\n",
                path, status);
        nvtx_destroy(logger);
        return -1;
    }
    nvtx_destroy(logger);
    return 0;
}

static int load_integrity_key(const char *path, uint8_t key[32])
{
    struct stat st;
    FILE *fp;
    uint8_t extra;
    if (stat(path, &st) != 0 || (st.st_mode & 0077) != 0) {
        fprintf(stderr, "Error: integrity key must exist and have mode 0600 or stricter\n");
        return -1;
    }
    fp = fopen(path, "rb");
    if (!fp)
        return -1;
    int ok = fread(key, 1, 32, fp) == 32 &&
             fread(&extra, 1, 1, fp) == 0 && !ferror(fp);
    if (fclose(fp) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

static int g_dump_error = 0;

/* Dump a single .nvtx file. Returns number of records read. */
static int dump_file(const char *path, int verbose, int raw, int json, int xml,
                     const char *filter_severity, const char *filter_event,
                     uint64_t start_time, uint64_t end_time, int xml_boot_num,
                     const char *xml_boot_file, const uint8_t *integrity_key)
{
    (void)xml_boot_num;
    (void)xml_boot_file;
    if (verify_log_authentication(path, integrity_key) != 0) {
        g_dump_error = 1;
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "Error: cannot open '%s'\n", path);
        return 0;
    }

    struct nvtx_file_header header;
    if (fread(&header, sizeof(header), 1, fp) != 1) {
        fprintf(stderr, "Error: cannot read header from '%s'\n", path);
        fclose(fp);
        return 0;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fprintf(stderr, "Error: cannot size '%s'\n", path);
        g_dump_error = 1;
        fclose(fp);
        return 0;
    }
    long physical_size_long = ftell(fp);
    if (physical_size_long < (long)NVTX_FILE_HEADER_SIZE ||
        (unsigned long)physical_size_long > UINT32_MAX) {
        fprintf(stderr, "Error: invalid file size in '%s'\n", path);
        g_dump_error = 1;
        fclose(fp);
        return 0;
    }
    uint32_t physical_size = (uint32_t)physical_size_long;
    enum nvtx_status st = nvtx_validate_header(&header, physical_size);
    if (st != NVTX_STATUS_SUCCESS) {
        fprintf(stderr, "Error: invalid header in '%s' (status %d)\n", path, st);
        g_dump_error = 1;
        fclose(fp);
        return 0;
    }

    uint32_t data_end = physical_size;
    if (physical_size >= NVTX_FILE_HEADER_SIZE + NVTX_FOOTER_SIZE) {
        struct nvtx_file_footer footer;
        if (fseek(fp, (long)(physical_size - NVTX_FOOTER_SIZE), SEEK_SET) == 0 &&
            fread(&footer, sizeof(footer), 1, fp) == 1 &&
            nvtx_validate_footer(&footer, physical_size) == NVTX_STATUS_SUCCESS &&
            memcmp(footer.file_uuid, header.log_uuid, 16) == 0)
            data_end -= NVTX_FOOTER_SIZE;
    }

    if (!xml)
        print_header(&header, verbose);

    int record_count = 0;
    int chunk_index = 0;
    uint32_t chunk_offset = header.first_chunk_offset;

    while (chunk_offset <= data_end &&
           NVTX_CHUNK_SIZE <= data_end - chunk_offset) {
        struct nvtx_chunk_header chunk_hdr;
        if (fseek(fp, chunk_offset, SEEK_SET) != 0 ||
            fread(&chunk_hdr, sizeof(chunk_hdr), 1, fp) != 1) {
            g_dump_error = 1;
            break;
        }

        struct nvtx_chunk_header check_hdr = chunk_hdr;
        uint32_t stored_header_crc = check_hdr.header_crc32;
        check_hdr.header_crc32 = 0;
        uint32_t header_crc = nvtx_crc32_finalize(
            nvtx_crc32_update(nvtx_crc32_init(), &check_hdr, sizeof(check_hdr)));
        if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0 ||
            chunk_hdr.chunk_size != NVTX_CHUNK_SIZE ||
            chunk_hdr.header_size != NVTX_CHUNK_HEADER_SIZE ||
            (chunk_hdr.flags & (uint16_t)~0x0001u) != 0 ||
            chunk_hdr.records_data_size > NVTX_CHUNK_DATA_SIZE ||
            chunk_hdr.records_data_size > data_end - chunk_offset - NVTX_CHUNK_HEADER_SIZE ||
            header_crc != stored_header_crc) {
            fprintf(stderr, "Warning: rejected corrupt NVTX chunk at 0x%08x\n", chunk_offset);
            g_dump_error = 1;
            chunk_offset += NVTX_CHUNK_SIZE;
            chunk_index++;
            continue;
        }

        uint8_t crc_buffer[1024];
        uint32_t data_crc = nvtx_crc32_init();
        uint32_t crc_remaining = chunk_hdr.records_data_size;
        uint32_t crc_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        int crc_failed = 0;
        while (crc_remaining > 0) {
            uint32_t amount = crc_remaining < sizeof(crc_buffer) ?
                              crc_remaining : (uint32_t)sizeof(crc_buffer);
            if (fseek(fp, (long)crc_offset, SEEK_SET) != 0 ||
                fread(crc_buffer, 1, amount, fp) != amount) {
                crc_failed = 1;
                break;
            }
            data_crc = nvtx_crc32_update(data_crc, crc_buffer, amount);
            crc_offset += amount;
            crc_remaining -= amount;
        }
        if (crc_failed || nvtx_crc32_finalize(data_crc) != chunk_hdr.records_crc32) {
            fprintf(stderr, "Warning: rejected NVTX chunk data at 0x%08x\n", chunk_offset);
            g_dump_error = 1;
            chunk_offset += NVTX_CHUNK_SIZE;
            chunk_index++;
            continue;
        }

        if (verbose && !xml)
            print_chunk_header(&chunk_hdr, chunk_index, verbose);

        uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        uint32_t rec_end = rec_offset + chunk_hdr.records_data_size;

        while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
               rec_offset + NVTX_RECORD_MIN_SIZE <= data_end) {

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
                uint32_t remaining = rec_end - rec_offset;
                if (free_size < NVTX_RECORD_MIN_SIZE ||
                    free_size > remaining ||
                    free_size > UINT32_MAX - (NVTX_RECORD_ALIGN - 1)) {
                    rec_offset = rec_end;
                    continue;
                }
                uint32_t aligned_free = NVTX_ALIGN_RECORD(free_size);
                if (aligned_free > remaining) {
                    rec_offset = rec_end;
                    continue;
                }
                rec_offset += aligned_free;
                continue;
            }

            /* Get on-disk size */
            uint16_t on_disk_size = 0;
            memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));

            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE ||
                rec_offset + on_disk_size > rec_end ||
                rec_offset + on_disk_size > data_end) {
                rec_offset += NVTX_RECORD_MIN_SIZE;
                continue;
            }

            struct nvtx_record rec;
            memset(&rec, 0, sizeof(rec));

            /* Re-read the fixed part we already have, then read the rest */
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

            /* Unpack CRC+marker from message buffer for display */
            nvtx_record_unpack_footer(&rec);

            /* Apply filters */
            if (filter_severity) {
                enum nvtx_severity filt = nvtx_parse_severity(filter_severity);
                if ((enum nvtx_severity)rec.severity != filt) {
                    rec_offset += on_disk_size;
                    continue;
                }
            }
            if (filter_event && strncmp(rec.event_code, filter_event, 8) != 0) {
                rec_offset += on_disk_size;
                continue;
            }
            if (start_time > 0 && rec.timestamp_utc_us < start_time) {
                rec_offset += on_disk_size;
                continue;
            }
            if (end_time > 0 && rec.timestamp_utc_us > end_time) {
                rec_offset += on_disk_size;
                continue;
            }

            if (json) {
                char ts_buf[64];
                format_timestamp(rec.timestamp_utc_us, ts_buf, sizeof(ts_buf));

                struct nvtx_record_resolved resolved;
                nvtx_record_resolve(&header, &rec, &resolved);

                /* Escape message for JSON */
                char msg_buf[NVTX_MAX_MESSAGE_LENGTH * 2 + 1];
                uint16_t msg_len = rec.message_length;
                if (msg_len > NVTX_MAX_MESSAGE_LENGTH)
                    msg_len = NVTX_MAX_MESSAGE_LENGTH;
                int mi = 0;
                for (uint16_t i = 0; i < msg_len; i++) {
                    char c = rec.message[i];
                    if (c == '"' || c == '\\') {
                        msg_buf[mi++] = '\\';
                        msg_buf[mi++] = c;
                    } else if (c == '\n') {
                        msg_buf[mi++] = '\\';
                        msg_buf[mi++] = 'n';
                    } else if (c == '\r') {
                        msg_buf[mi++] = '\\';
                        msg_buf[mi++] = 'r';
                    } else if (c == '\t') {
                        msg_buf[mi++] = '\\';
                        msg_buf[mi++] = 't';
                    } else {
                        msg_buf[mi++] = c;
                    }
                }
                msg_buf[mi] = '\0';

                printf("{\"seq\":%u,\"time\":\"%s\",\"event\":\"%.8s\",\"severity\":\"%s\","
                       "\"os_code\":\"%.16s\","
                       "\"component\":\"%s\",\"source\":\"%s\",\"task\":\"%s\","
                       "\"pid\":%u,\"cpu\":%u,\"failure\":%u,\"err\":%u,\"msg\":\"%s\"}\n",
                       rec.sequence, ts_buf, rec.event_code,
                       nvtx_severity_string((enum nvtx_severity)rec.severity),
                       header.os_code,
                       resolved.component, resolved.source, resolved.task,
                       rec.pid, rec.cpu_id, rec.failure, rec.error_code, msg_buf);
            } else if (xml) {
                print_record_xml(&header, &rec, record_count);
            } else {
                print_record(&header, &rec, on_disk_size, record_count, verbose, raw);
            }

            record_count++;
            rec_offset += on_disk_size;
        }

        chunk_index++;
        chunk_offset += NVTX_CHUNK_SIZE;
    }

    if (xml) {
        /* Windows Event XML elements are emitted directly under <Events>. */
    } else {
        /* Print only a validated, identity-matched footer. */
        struct nvtx_file_footer footer;
        if (data_end < physical_size &&
            fseek(fp, (long)data_end, SEEK_SET) == 0 &&
            fread(&footer, sizeof(footer), 1, fp) == 1 &&
            nvtx_validate_footer(&footer, physical_size) == NVTX_STATUS_SUCCESS &&
            memcmp(footer.file_uuid, header.log_uuid, 16) == 0)
            print_footer(&footer, verbose);
    }

    fclose(fp);
    return record_count;
}

/* Comparator for qsort: sort files by creation time (oldest first) */
static int cmp_file_entry(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    const char *input_path = NULL;
    int verbose = 0;
    int raw = 0;
    int json = 0;
    int xml = 0;
    int legacy = 0;
    int show_all = 0;
    const char *filter_severity = NULL;
    const char *filter_event = NULL;
    const char *integrity_key_path = NULL;
    uint8_t integrity_key[32];
    int have_integrity_key = 0;
    uint64_t start_time = 0;
    uint64_t end_time = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0)
            verbose = 1;
        else if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--raw") == 0)
            raw = 1;
        else if (strcmp(argv[i], "-j") == 0 || strcmp(argv[i], "--json") == 0)
            json = 1;
        else if (strcmp(argv[i], "-x") == 0 || strcmp(argv[i], "--xml") == 0)
            xml = 1;
        else if (strcmp(argv[i], "-L") == 0 || strcmp(argv[i], "--legacy") == 0)
            legacy = 1;
        else if (strcmp(argv[i], "--all") == 0) {
            show_all = 1;
            verbose = 1;
        }
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
            filter_severity = argv[++i];
        else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc)
            filter_event = argv[++i];
        else if (strcmp(argv[i], "--start") == 0 && i + 1 < argc)
            start_time = (uint64_t)strtoull(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--end") == 0 && i + 1 < argc)
            end_time = (uint64_t)strtoull(argv[++i], NULL, 10);
        else if ((strcmp(argv[i], "-k") == 0 ||
                  strcmp(argv[i], "--integrity-key") == 0) && i + 1 < argc)
            integrity_key_path = argv[++i];
        else if (argv[i][0] != '-')
            input_path = argv[i];
    }

    if (!input_path) {
        fprintf(stderr, "Error: no input file specified\n");
        return 1;
    }
    if (integrity_key_path) {
        if (load_integrity_key(integrity_key_path, integrity_key) != 0) {
            fprintf(stderr, "Error: cannot read a 32-byte protected integrity key\n");
            return 1;
        }
        have_integrity_key = 1;
    }

    /* Default is XML. --legacy/-L forces text. -j forces JSON. -x explicitly XML. */
    if (!xml && !json && !legacy)
        xml = 1;
    if (legacy) {
        xml = 0;
        json = 0;
    }

    if (xml && json) {
        fprintf(stderr, "Error: --json and --xml cannot be used together\n");
        return 1;
    }

    if (show_all) {
        /* Collect all .nvtx files from the same directory */
        char dir_buf[4096];
        size_t input_len = strlen(input_path);
        if (input_len >= sizeof(dir_buf)) {
            fprintf(stderr, "Error: input path is too long\n");
            return 1;
        }
        memcpy(dir_buf, input_path, input_len + 1);

        /* Find directory */
        char *last_slash = strrchr(dir_buf, '/');
        char dir_path[4096];
        if (last_slash) {
            *last_slash = '\0';
            memcpy(dir_path, dir_buf, strlen(dir_buf) + 1);
        } else {
            memcpy(dir_path, ".", 2);
        }

        DIR *d = opendir(dir_path);
        if (!d) {
            fprintf(stderr, "Error: cannot open directory '%s'\n", dir_path);
            return 1;
        }

        /* Collect all .nvtx files */
        char *files[1024];
        int file_count = 0;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && file_count < 1024) {
            size_t nlen = strlen(ent->d_name);
            if (nlen > 5 && strcmp(ent->d_name + nlen - 5, ".nvtx") == 0) {
                char full_path[4096];
                int path_len;
                if (strcmp(dir_path, ".") == 0)
                    path_len = snprintf(full_path, sizeof(full_path), "%s", ent->d_name);
                else
                    path_len = snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, ent->d_name);
                if (path_len < 0 || (size_t)path_len >= sizeof(full_path)) {
                    fprintf(stderr, "Warning: skipping overlong log path\n");
                    continue;
                }
                files[file_count] = strdup(full_path);
                if (!files[file_count]) {
                    fprintf(stderr, "Error: out of memory collecting log files\n");
                    closedir(d);
                    for (int k = 0; k < file_count; k++)
                        free(files[k]);
                    return 1;
                }
                file_count++;
            }
        }
        closedir(d);

        /* Sort by name (timestamp-based names sort chronologically) */
        qsort(files, file_count, sizeof(char *), cmp_file_entry);

        if (file_count == 0) {
            fprintf(stderr, "No .nvtx files found in '%s'\n", dir_path);
            return 1;
        }

        if (xml)
            printf("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Events>\n");

        int total_records = 0;
        for (int fi = 0; fi < file_count; fi++) {
            int boot_num = fi + 1;

            if (xml) {
                total_records += dump_file(files[fi], verbose, raw, json, xml,
                                           filter_severity, filter_event,
                                           start_time, end_time,
                                           boot_num, files[fi],
                                           have_integrity_key ? integrity_key : NULL);
            } else {
                printf("\n");
                printf("========================================\n");
                printf("  Boot %d: %s\n", boot_num, files[fi]);
                printf("========================================\n\n");

                total_records += dump_file(files[fi], verbose, raw, json, xml,
                                           filter_severity, filter_event,
                                           start_time, end_time, 0, NULL,
                                           have_integrity_key ? integrity_key : NULL);
            }
            free(files[fi]);
        }

        if (xml)
            printf("</Events>\n");
        else if (!json)
            printf("\nTotal records across all boots: %d\n", total_records);
    } else {
        if (xml) {
            printf("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Events>\n");
            dump_file(input_path, verbose, raw, json, xml,
                      filter_severity, filter_event,
                      start_time, end_time, 1, input_path,
                      have_integrity_key ? integrity_key : NULL);
            printf("</Events>\n");
        } else {
            dump_file(input_path, verbose, raw, json, xml,
                      filter_severity, filter_event,
                      start_time, end_time, 0, NULL,
                      have_integrity_key ? integrity_key : NULL);
        }
    }

    return g_dump_error ? 1 : 0;
}
