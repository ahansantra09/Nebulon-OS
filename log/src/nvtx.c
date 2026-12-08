/**
 * nvtx.c - NVTX static library implementation (v4)
 *
 * Chunk-based architecture matching Windows EVTX:
 *   - File: [FileHeader 4096B] [Chunk 64KB] ... [FileFooter 64B]
 *   - Each chunk: [ChunkHeader 512B] [Records packed] [FreeSpace]
 *   - Every record is written + fsynced immediately
 *   - Each chunk has its own CRC32 for header and data
 *   - Dirty flags at file and chunk level for crash recovery
 *   - Free-space records (0xDEADDEAD) for deleted record carving
 *   - Variable-length records: 72B (empty msg) to 576B (500-char msg)
 *   - v4: string pool in file header for component/source/task
 */

#include "nvtx.h"
#include "nvtx_format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ================================================================
 *  Logger Context (internal)
 * ================================================================ */

struct nvtx_logger {
    const nvtx_file_ops       *ops;
    nvtx_timestamp_provider   timestamp;
    nvtx_uuid_provider        uuid;
    void                      *file_handle;
    char                       file_path[512];
    struct nvtx_file_header    header;
    struct nvtx_file_footer    footer;
    struct nvtx_chunk_header   current_chunk;
    uint32_t                   current_chunk_offset;
    uint32_t                   record_count;
    uint32_t                   next_sequence;
    uint32_t                   file_size;
    int                        is_open;
    int                        owns_handle;
};

/* ================================================================
 *  CRC32 (IEEE 802.3 polynomial)
 * ================================================================ */

static uint32_t crc32_table[256];
static int      crc32_table_ready = 0;

static void crc32_build_table(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t crc = i;
        for (int j = 0; j < 8; j++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
        crc32_table[i] = crc;
    }
    crc32_table_ready = 1;
}

uint32_t nvtx_crc32_init(void)
{
    if (!crc32_table_ready)
        crc32_build_table();
    return 0xFFFFFFFFu;
}

uint32_t nvtx_crc32_update(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    if (!crc32_table_ready)
        crc32_build_table();
    for (size_t i = 0; i < size; i++)
        crc = crc32_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

uint32_t nvtx_crc32_finalize(uint32_t crc)
{
    return crc ^ 0xFFFFFFFFu;
}

uint32_t nvtx_field_checksum(const void *data, size_t size)
{
    uint32_t crc = nvtx_crc32_init();
    crc = nvtx_crc32_update(crc, data, size);
    return nvtx_crc32_finalize(crc);
}

/* ================================================================
 *  UUID Utilities
 * ================================================================ */

void nvtx_uuid_to_string(const uint8_t uuid[16], char *out, size_t out_size)
{
    if (out_size < 37) {
        if (out_size > 0)
            out[0] = '\0';
        return;
    }
    snprintf(out, out_size,
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        uuid[0], uuid[1], uuid[2], uuid[3],
        uuid[4], uuid[5], uuid[6], uuid[7],
        uuid[8], uuid[9], uuid[10], uuid[11],
        uuid[12], uuid[13], uuid[14], uuid[15]);
}

/* ================================================================
 *  Severity Utilities
 * ================================================================ */

enum nvtx_severity nvtx_parse_severity(const char *str)
{
    if (!str)
        return NVTX_SEVERITY_INFO;
    if (strcmp(str, "INFO") == 0)
        return NVTX_SEVERITY_INFO;
    if (strcmp(str, "WARN") == 0)
        return NVTX_SEVERITY_WARN;
    if (strcmp(str, "CRITICAL") == 0)
        return NVTX_SEVERITY_CRITICAL;
    return NVTX_SEVERITY_INFO;
}

const char *nvtx_severity_string(enum nvtx_severity severity)
{
    switch (severity) {
        case NVTX_SEVERITY_INFO:     return "INFO";
        case NVTX_SEVERITY_WARN:     return "WARN";
        case NVTX_SEVERITY_CRITICAL: return "CRITICAL";
        default:                     return "UNKNOWN";
    }
}

/* ================================================================
 *  String Pool Management (v4)
 * ================================================================ */

static uint8_t nvtx_string_pool_intern(struct nvtx_file_header *header, const char *str)
{
    if (!header || !str || str[0] == '\0')
        return 0;

    uint8_t *pool = header->extended;
    uint16_t count;
    memcpy(&count, pool, sizeof(count));

    uint32_t offset = 4;
    for (uint16_t i = 0; i < count; i++) {
        if (offset >= NVTX_STRING_POOL_MAX_SIZE)
            break;
        uint8_t len = pool[offset];
        offset++;
        if (offset + len > NVTX_STRING_POOL_MAX_SIZE)
            break;
        if (strlen(str) == (size_t)len && memcmp(pool + offset, str, len) == 0)
            return (uint8_t)(i + 1);
        offset += len;
    }

    size_t input_len = strlen(str);
    if (input_len > NVTX_STRING_MAX_LEN || count >= UINT8_MAX)
        return 0;
    uint8_t str_len = (uint8_t)input_len;

    uint32_t end = 4;
    for (uint16_t i = 0; i < count; i++) {
        if (end >= NVTX_STRING_POOL_MAX_SIZE)
            return 0;
        uint8_t l = pool[end];
        end++;
        end += l;
    }

    uint32_t needed = 1 + str_len;
    if (end + needed > NVTX_STRING_POOL_MAX_SIZE)
        return 0;

    pool[end] = str_len;
    memcpy(pool + end + 1, str, str_len);

    count++;
    memcpy(pool, &count, sizeof(count));

    return (uint8_t)count;
}

static const char *nvtx_string_pool_resolve(const struct nvtx_file_header *header, uint8_t idx,
                                            char *out_buf, uint32_t out_size)
{
    if (!header || idx == 0 || !out_buf || out_size == 0) {
        if (out_buf && out_size > 0)
            out_buf[0] = '\0';
        return out_buf ? out_buf : "";
    }

    const uint8_t *pool = header->extended;
    uint16_t count;
    memcpy(&count, pool, sizeof(count));

    if (idx > count) {
        out_buf[0] = '\0';
        return out_buf;
    }

    uint32_t offset = 4;
    for (uint16_t i = 1; i < idx; i++) {
        if (offset >= NVTX_STRING_POOL_MAX_SIZE) {
            out_buf[0] = '\0';
            return out_buf;
        }
        uint8_t len = pool[offset];
        offset++;
        offset += len;
    }

    if (offset >= NVTX_STRING_POOL_MAX_SIZE) {
        out_buf[0] = '\0';
        return out_buf;
    }

    uint8_t len = pool[offset];
    if (offset + 1 + len > NVTX_STRING_POOL_MAX_SIZE) {
        out_buf[0] = '\0';
        return out_buf;
    }

    uint32_t copy_len = len;
    if (copy_len >= out_size)
        copy_len = out_size - 1;

    memcpy(out_buf, pool + offset + 1, copy_len);
    out_buf[copy_len] = '\0';
    return out_buf;
}

/* ================================================================
 *  Static Helpers
 * ================================================================ */

static void nvtx_default_init_header(struct nvtx_file_header *hdr,
                                     const uint8_t log_uuid[16],
                                     const uint8_t machine_uuid[16])
{
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->magic, NVTX_FILE_MAGIC, 4);
    hdr->format_version_major = NVTX_FORMAT_VERSION_MAJOR;
    hdr->format_version_minor = NVTX_FORMAT_VERSION_MINOR;
    hdr->header_size          = (uint16_t)NVTX_FILE_HEADER_SIZE;
    hdr->record_version       = NVTX_RECORD_VERSION;
    hdr->architecture         = NVTX_ARCH_X86_64;
    hdr->endianness           = NVTX_ENDIAN_LITTLE;
    hdr->first_chunk_offset   = (uint32_t)NVTX_FILE_HEADER_SIZE;
    hdr->last_chunk_offset    = (uint32_t)NVTX_FILE_HEADER_SIZE;
    hdr->file_size            = (uint32_t)NVTX_FILE_HEADER_SIZE;
    hdr->flags                = 0x0001;
    hdr->global_sequence      = 0;
    hdr->total_record_count   = 0;
    hdr->registry_version     = 0;

    if (log_uuid)
        memcpy(hdr->log_uuid, log_uuid, 16);
    if (machine_uuid)
        memcpy(hdr->machine_uuid, machine_uuid, 16);
}

static void nvtx_default_init_footer(struct nvtx_file_footer *ftr,
                                     const uint8_t file_uuid[16])
{
    memset(ftr, 0, sizeof(*ftr));
    memcpy(ftr->magic, NVTX_FOOTER_MAGIC, 4);
    ftr->footer_size = (uint32_t)NVTX_FOOTER_SIZE;
    memcpy(ftr->commit_marker, NVTX_FOOTER_MAGIC, 4);
    if (file_uuid)
        memcpy(ftr->file_uuid, file_uuid, 16);
}

static void nvtx_init_chunk_header(struct nvtx_chunk_header *ch,
                                   uint64_t first_id,
                                   uint64_t chunk_creation_us,
                                   const uint8_t chunk_uuid[16])
{
    memset(ch, 0, sizeof(*ch));
    memcpy(ch->magic, NVTX_CHUNK_MAGIC, 4);
    ch->chunk_size            = NVTX_CHUNK_SIZE;
    ch->header_size           = (uint16_t)NVTX_CHUNK_HEADER_SIZE;
    ch->flags                 = 0x0001;
    ch->first_record_id       = first_id;
    ch->last_record_id        = 0;
    ch->record_count          = 0;
    ch->records_data_size     = 0;
    ch->records_crc32         = 0;
    ch->header_crc32          = 0;
    ch->chunk_creation_utc_us = chunk_creation_us;
    if (chunk_uuid)
        memcpy(ch->chunk_uuid, chunk_uuid, 16);
}

static uint32_t nvtx_compute_header_checksum(const struct nvtx_file_header *hdr)
{
    struct nvtx_file_header tmp = *hdr;
    tmp.header_checksum = 0;
    return nvtx_field_checksum(&tmp, sizeof(tmp));
}

static uint32_t nvtx_compute_footer_checksum(const struct nvtx_file_footer *ftr)
{
    struct nvtx_file_footer tmp = *ftr;
    tmp.footer_checksum = 0;
    return nvtx_field_checksum(&tmp, sizeof(tmp));
}

static uint32_t nvtx_compute_chunk_header_checksum(const struct nvtx_chunk_header *ch)
{
    struct nvtx_chunk_header tmp = *ch;
    tmp.header_crc32 = 0;
    return nvtx_field_checksum(&tmp, sizeof(tmp));
}

static uint16_t nvtx_record_disk_size(uint16_t message_length)
{
    uint32_t raw = NVTX_RECORD_HEADER_SIZE + message_length + NVTX_RECORD_FOOTER_SIZE;
    return (uint16_t)NVTX_ALIGN_RECORD(raw);
}

static uint32_t nvtx_record_checksum(const struct nvtx_record *rec)
{
    uint32_t data_len = NVTX_RECORD_HEADER_SIZE + rec->message_length;
    return nvtx_field_checksum(rec, data_len);
}

static void nvtx_pack_record_footer(struct nvtx_record *rec)
{
    uint16_t msg_len = rec->message_length;
    uint32_t crc = nvtx_record_checksum(rec);
    memcpy(rec->message + msg_len, &crc, sizeof(crc));
    memcpy(rec->message + msg_len + 4, NVTX_COMMIT_MARKER, 4);
}

void nvtx_record_unpack_footer(struct nvtx_record *rec)
{
    uint16_t msg_len = rec->message_length;
    if ((size_t)msg_len + 8u <= sizeof(rec->message)) {
        memcpy(&rec->record_checksum, rec->message + msg_len, sizeof(rec->record_checksum));
        memcpy(rec->commit_marker, rec->message + msg_len + 4, 4);
    }
}

static enum nvtx_status nvtx_flush_current_chunk(NVTX_LOGGER *logger)
{
    if (!logger || !logger->file_handle)
        return NVTX_STATUS_ERROR;

    struct nvtx_chunk_header *ch = &logger->current_chunk;

    uint32_t data_size = ch->records_data_size;
    if (data_size > NVTX_CHUNK_DATA_SIZE)
        return NVTX_STATUS_CORRUPTED;

    /* Bound temporary storage; this logger also runs with a small UEFI stack. */
    uint8_t records_buf[1024];
    uint32_t crc = nvtx_crc32_init();
    uint32_t remaining = data_size;
    uint32_t offset = logger->current_chunk_offset + NVTX_CHUNK_HEADER_SIZE;
    while (remaining > 0) {
        uint32_t amount = remaining < sizeof(records_buf) ?
                          remaining : (uint32_t)sizeof(records_buf);
        if (logger->ops->read(logger->file_handle, offset, records_buf, amount) != 0)
            return NVTX_STATUS_IO_ERROR;
        crc = nvtx_crc32_update(crc, records_buf, amount);
        offset += amount;
        remaining -= amount;
    }
    ch->records_crc32 = data_size ? nvtx_crc32_finalize(crc) : 0;

    ch->header_crc32 = nvtx_compute_chunk_header_checksum(ch);

    if (logger->ops->write(logger->file_handle, logger->current_chunk_offset,
                           ch, sizeof(*ch)) != 0)
        return NVTX_STATUS_IO_ERROR;

    if (logger->ops->sync && logger->ops->sync(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;

    return NVTX_STATUS_SUCCESS;
}

static uint32_t nvtx_count_records_in_chunk(NVTX_LOGGER *logger, uint32_t chunk_offset)
{
    struct nvtx_chunk_header chunk_hdr;
    if (logger->ops->read(logger->file_handle, chunk_offset,
                          &chunk_hdr, sizeof(chunk_hdr)) != 0)
        return 0;

    uint32_t count = 0;
    uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
    uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                       chunk_hdr.records_data_size;

    while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
           rec_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {
        uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
        if (logger->ops->read(logger->file_handle, rec_offset,
                              fixed_buf, NVTX_RECORD_MIN_SIZE) != 0)
            break;

        if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
            uint32_t free_size = 0;
            memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
            if (free_size == 0)
                free_size = NVTX_RECORD_MIN_SIZE;
            rec_offset += NVTX_ALIGN_RECORD(free_size);
            count++;
            continue;
        }

        uint16_t on_disk_size = 0;
        memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));
        if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
            on_disk_size > NVTX_RECORD_MAX_SIZE)
            break;
        rec_offset += on_disk_size;
        count++;
    }

    return count;
}

static void nvtx_write_free_record_at(void *buf, uint16_t size)
{
    memset(buf, 0, size);
    memcpy(buf, NVTX_FREE_RECORD_MAGIC, 4);
    uint32_t free_size = size;
    memcpy((uint8_t *)buf + 4, &free_size, sizeof(free_size));
}

static enum nvtx_status nvtx_coalesce_free_records(NVTX_LOGGER *logger,
                                                    uint32_t chunk_offset)
{
    struct nvtx_chunk_header chunk_hdr;
    if (logger->ops->read(logger->file_handle, chunk_offset,
                          &chunk_hdr, sizeof(chunk_hdr)) != 0)
        return NVTX_STATUS_IO_ERROR;

    uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
    uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                       chunk_hdr.records_data_size;

    while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
           rec_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {
        uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
        if (logger->ops->read(logger->file_handle, rec_offset,
                              fixed_buf, NVTX_RECORD_MIN_SIZE) != 0)
            break;

        if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) != 0) {
            uint16_t on_disk_size = 0;
            memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));
            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE)
                break;
            rec_offset += on_disk_size;
            continue;
        }

        uint32_t free_size = 0;
        memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
        if (free_size == 0)
            free_size = NVTX_RECORD_MIN_SIZE;
        uint32_t aligned_size = NVTX_ALIGN_RECORD(free_size);

        uint32_t next_offset = rec_offset + aligned_size;
        uint32_t total_free = aligned_size;

        while (next_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
               next_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {
            uint8_t next_buf[NVTX_RECORD_MIN_SIZE];
            if (logger->ops->read(logger->file_handle, next_offset,
                                  next_buf, NVTX_RECORD_MIN_SIZE) != 0)
                break;

            if (memcmp(next_buf, NVTX_FREE_RECORD_MAGIC, 4) != 0)
                break;

            uint32_t next_free_size = 0;
            memcpy(&next_free_size, next_buf + 4, sizeof(next_free_size));
            if (next_free_size == 0)
                next_free_size = NVTX_RECORD_MIN_SIZE;
            uint32_t next_aligned = NVTX_ALIGN_RECORD(next_free_size);

            total_free += next_aligned;
            next_offset += next_aligned;
        }

        if (total_free > aligned_size) {
            uint8_t hdr[8] = {0};
            memcpy(hdr, NVTX_FREE_RECORD_MAGIC, 4);
            uint32_t merged_size = total_free;
            memcpy(hdr + 4, &merged_size, sizeof(merged_size));
            if (logger->ops->write(logger->file_handle, rec_offset,
                                    hdr, 8) != 0)
                return NVTX_STATUS_IO_ERROR;
        }

        rec_offset += total_free;
    }

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Logger Lifecycle
 * ================================================================ */

enum nvtx_status nvtx_init(
    NVTX_LOGGER **out_logger,
    const nvtx_file_ops *ops,
    nvtx_timestamp_provider timestamp,
    nvtx_uuid_provider uuid)
{
    if (!out_logger || !ops || !ops->open || !ops->read || !ops->write ||
        !ops->truncate || !ops->sync || !ops->close || !ops->get_size)
        return NVTX_STATUS_INVALID_PARAM;

    NVTX_LOGGER *l = (NVTX_LOGGER *)calloc(1, sizeof(NVTX_LOGGER));
    if (!l)
        return NVTX_STATUS_ERROR;

    l->ops       = ops;
    l->timestamp = timestamp;
    l->uuid      = uuid;

    *out_logger = l;
    return NVTX_STATUS_SUCCESS;
}

static int nvtx_validate_chunk_disk(NVTX_LOGGER *logger, uint32_t offset,
                                    struct nvtx_chunk_header *out_header)
{
    struct nvtx_chunk_header chunk;
    if (!logger || !logger->file_handle || offset < NVTX_FILE_HEADER_SIZE ||
        offset > logger->file_size ||
        NVTX_CHUNK_SIZE > logger->file_size - offset)
        return 0;
    if (logger->ops->read(logger->file_handle, offset, &chunk, sizeof(chunk)) != 0)
        return 0;
    if (memcmp(chunk.magic, NVTX_CHUNK_MAGIC, 4) != 0 ||
        chunk.chunk_size != NVTX_CHUNK_SIZE ||
        chunk.header_size != NVTX_CHUNK_HEADER_SIZE ||
        chunk.records_data_size > NVTX_CHUNK_DATA_SIZE ||
        chunk.records_data_size > NVTX_CHUNK_SIZE - NVTX_CHUNK_HEADER_SIZE ||
        nvtx_compute_chunk_header_checksum(&chunk) != chunk.header_crc32)
        return 0;

    uint8_t buffer[1024];
    uint32_t crc = nvtx_crc32_init();
    uint32_t remaining = chunk.records_data_size;
    uint32_t data_offset = offset + NVTX_CHUNK_HEADER_SIZE;
    while (remaining > 0) {
        uint32_t amount = remaining < sizeof(buffer) ?
                          remaining : (uint32_t)sizeof(buffer);
        if (logger->ops->read(logger->file_handle, data_offset, buffer, amount) != 0)
            return 0;
        crc = nvtx_crc32_update(crc, buffer, amount);
        data_offset += amount;
        remaining -= amount;
    }
    if (nvtx_crc32_finalize(crc) != chunk.records_crc32)
        return 0;
    if (out_header)
        *out_header = chunk;
    return 1;
}

void nvtx_destroy(NVTX_LOGGER *logger)
{
    if (!logger)
        return;
    if (logger->is_open && logger->owns_handle && logger->file_handle && logger->ops->close)
        logger->ops->close(logger->file_handle);
    free(logger);
}

/* ================================================================
 *  File Open / Create
 * ================================================================ */

enum nvtx_status nvtx_open(
    NVTX_LOGGER *logger,
    const char *path)
{
    if (!logger || !path || strlen(path) >= sizeof(logger->file_path))
        return NVTX_STATUS_INVALID_PARAM;
    if (logger->is_open)
        return NVTX_STATUS_ERROR;

    void *handle = NULL;
    int rc = logger->ops->open(path, &handle);
    if (rc != 0 || !handle)
        return NVTX_STATUS_NOT_FOUND;

    logger->file_handle  = handle;
    strncpy(logger->file_path, path, sizeof(logger->file_path) - 1);
    logger->file_path[sizeof(logger->file_path) - 1] = '\0';
    logger->owns_handle  = 1;
    logger->is_open      = 1;

    uint32_t file_size = 0;
    if (!logger->ops->get_size ||
        logger->ops->get_size(handle, &file_size) != 0) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_IO_ERROR;
    }

    if (file_size < NVTX_FILE_HEADER_SIZE ||
        file_size > NVTX_MAX_FILE_SIZE + NVTX_FOOTER_SIZE) {
        if (logger->ops->close)
            logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open     = 0;
        return NVTX_STATUS_NOT_FOUND;
    }

    if (logger->ops->read(handle, 0, &logger->header, sizeof(logger->header)) != 0)
        return NVTX_STATUS_IO_ERROR;
    if (nvtx_validate_header(&logger->header, file_size) != NVTX_STATUS_SUCCESS) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }

    logger->record_count  = logger->header.total_record_count;
    logger->next_sequence = (uint32_t)logger->header.global_sequence + 1;

    /* A footer is excluded only after its commit marker, checksum and
     * file identity validate. Never drop bytes merely because the header is dirty. */
    logger->file_size = file_size;
    nvtx_default_init_footer(&logger->footer, logger->header.log_uuid);
    if (file_size >= NVTX_FILE_HEADER_SIZE + NVTX_FOOTER_SIZE) {
        struct nvtx_file_footer disk_footer;
        if (logger->ops->read(handle, file_size - NVTX_FOOTER_SIZE,
                              &disk_footer, sizeof(disk_footer)) == 0 &&
            nvtx_validate_footer(&disk_footer, file_size) == NVTX_STATUS_SUCCESS &&
            memcmp(disk_footer.file_uuid, logger->header.log_uuid, 16) == 0) {
            logger->footer = disk_footer;
            logger->file_size = file_size - NVTX_FOOTER_SIZE;
        }
    }

    if (logger->file_size < NVTX_FILE_HEADER_SIZE ||
        ((logger->file_size - NVTX_FILE_HEADER_SIZE) % NVTX_CHUNK_SIZE) != 0) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }

    /* Rebuild the chunk index from fixed extents. This recovers a committed
     * chunk even if power failed after its chunk commit but before the file
     * header index was updated. Corrupt chunks are skipped, never rewritten. */
    uint32_t physical_chunks =
        (logger->file_size - NVTX_FILE_HEADER_SIZE) / NVTX_CHUNK_SIZE;
    if (physical_chunks > (NVTX_MAX_FILE_SIZE / NVTX_CHUNK_SIZE)) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }

    logger->header.chunk_count = physical_chunks;
    logger->header.first_chunk_offset = NVTX_FILE_HEADER_SIZE;
    logger->header.last_chunk_offset = physical_chunks ?
        NVTX_FILE_HEADER_SIZE + (physical_chunks - 1) * NVTX_CHUNK_SIZE :
        NVTX_FILE_HEADER_SIZE;
    logger->record_count = 0;
    uint32_t max_sequence = 0;
    logger->current_chunk_offset = 0;

    for (uint32_t i = 0; i < physical_chunks; i++) {
        uint32_t chunk_offset = NVTX_FILE_HEADER_SIZE + i * NVTX_CHUNK_SIZE;
        struct nvtx_chunk_header chunk;
        if (!nvtx_validate_chunk_disk(logger, chunk_offset, &chunk))
            continue;
        if (UINT32_MAX - logger->record_count < chunk.record_count) {
            if (logger->ops->close)
                (void)logger->ops->close(handle);
            logger->file_handle = NULL;
            logger->is_open = 0;
            return NVTX_STATUS_CORRUPTED;
        }
        logger->record_count += chunk.record_count;
        if (chunk.last_record_id > max_sequence)
            max_sequence = (uint32_t)chunk.last_record_id;
        if (i == physical_chunks - 1) {
            logger->current_chunk_offset = chunk_offset;
            logger->current_chunk = chunk;
            logger->current_chunk.flags |= 0x0001;
        }
    }

    logger->next_sequence = max_sequence + 1;
    if (logger->next_sequence == 0)
        logger->next_sequence = 1;
    logger->header.total_record_count = logger->record_count;
    logger->header.global_sequence = max_sequence;
    logger->header.file_size = logger->file_size;

    return NVTX_STATUS_SUCCESS;
}

enum nvtx_status nvtx_create_file(
    NVTX_LOGGER *logger,
    const nvtx_builder_config *config)
{
    if (!logger || !config || !config->file_ops ||
        !config->file_ops->open || !config->file_ops->read ||
        !config->file_ops->write || !config->file_ops->truncate ||
        !config->file_ops->sync || !config->file_ops->close ||
        !config->file_ops->get_size || !config->output_path ||
        strlen(config->output_path) >= sizeof(logger->file_path))
        return NVTX_STATUS_INVALID_PARAM;

    void *handle = NULL;
    if (config->file_ops->open(config->output_path, &handle) != 0 || !handle)
        return NVTX_STATUS_IO_ERROR;

    logger->file_handle  = handle;
    strncpy(logger->file_path, config->output_path, sizeof(logger->file_path) - 1);
    logger->file_path[sizeof(logger->file_path) - 1] = '\0';
    logger->owns_handle  = 1;
    logger->is_open      = 1;
    logger->ops          = config->file_ops;
    logger->timestamp    = config->timestamp;
    logger->uuid         = config->uuid;

    uint8_t log_uuid[16]    = {0};
    uint8_t machine_uuid[16] = {0};

    if (logger->uuid.generate)
        logger->uuid.generate(log_uuid, logger->uuid.context);

    if (config->machine_uuid_str) {
        char tmp[37] = {0};
        strncpy(tmp, config->machine_uuid_str, 36);
        for (int i = 0; i < 16; i++) {
            unsigned byte = 0;
            sscanf(tmp + i * 2, "%2x", &byte);
            machine_uuid[i] = (uint8_t)byte;
        }
    }

    nvtx_default_init_header(&logger->header, log_uuid, machine_uuid);
    if (config->registry_version > 0)
        logger->header.registry_version = config->registry_version;

    if (config->os_code && config->os_code[0] != '\0') {
        strncpy(logger->header.os_code, config->os_code, sizeof(logger->header.os_code) - 1);
        logger->header.os_code[sizeof(logger->header.os_code) - 1] = '\0';
    } else {
        strncpy(logger->header.os_code, "NEBBOOT", sizeof(logger->header.os_code) - 1);
    }

    if (config->timestamp.get_utc_us)
        logger->header.creation_time_utc_us =
            config->timestamp.get_utc_us(config->timestamp.context);

    logger->header.header_checksum = nvtx_compute_header_checksum(&logger->header);

    if (config->file_ops->truncate &&
        config->file_ops->truncate(handle, NVTX_FILE_HEADER_SIZE) != 0)
        return NVTX_STATUS_IO_ERROR;
    if (config->file_ops->write(handle, 0, &logger->header, sizeof(logger->header)) != 0)
        return NVTX_STATUS_IO_ERROR;
    if (config->file_ops->sync && config->file_ops->sync(handle) != 0)
        return NVTX_STATUS_IO_ERROR;

    nvtx_default_init_footer(&logger->footer, log_uuid);
    logger->footer.footer_checksum = nvtx_compute_footer_checksum(&logger->footer);

    logger->file_size      = NVTX_FILE_HEADER_SIZE;
    logger->record_count   = 0;
    logger->next_sequence  = 1;
    logger->current_chunk_offset = 0;

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Header / Footer / Record Validation
 * ================================================================ */

enum nvtx_status nvtx_validate_header(
    const struct nvtx_file_header *header,
    uint32_t file_size)
{
    if (!header)
        return NVTX_STATUS_INVALID_PARAM;

    if (memcmp(header->magic, NVTX_FILE_MAGIC, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    if (header->format_version_major != NVTX_FORMAT_VERSION_MAJOR ||
        header->format_version_minor != NVTX_FORMAT_VERSION_MINOR)
        return NVTX_STATUS_VERSION_MISMATCH;

    if (header->header_size != NVTX_FILE_HEADER_SIZE)
        return NVTX_STATUS_CORRUPTED;

    if (header->architecture != NVTX_ARCH_X86_64 ||
        header->endianness != NVTX_ENDIAN_LITTLE ||
        header->record_version != NVTX_RECORD_VERSION ||
        header->reserved_h0 != 0 ||
        (header->flags & (uint16_t)~0x0001u) != 0)
        return NVTX_STATUS_CORRUPTED;

    if (header->file_size < NVTX_FILE_HEADER_SIZE ||
        (file_size > 0 && header->file_size > file_size))
        return NVTX_STATUS_CORRUPTED;

    uint32_t computed = nvtx_compute_header_checksum(header);
    if (computed != header->header_checksum)
        return NVTX_STATUS_CORRUPTED;

    return NVTX_STATUS_SUCCESS;
}

enum nvtx_status nvtx_validate_footer(
    const struct nvtx_file_footer *footer,
    uint32_t file_size)
{
    (void)file_size;
    if (!footer)
        return NVTX_STATUS_INVALID_PARAM;

    if (memcmp(footer->magic, NVTX_FOOTER_MAGIC, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    if (footer->footer_size != NVTX_FOOTER_SIZE)
        return NVTX_STATUS_CORRUPTED;

    if (memcmp(footer->commit_marker, NVTX_FOOTER_MAGIC, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    uint32_t computed = nvtx_compute_footer_checksum(footer);
    if (computed != footer->footer_checksum)
        return NVTX_STATUS_CORRUPTED;

    return NVTX_STATUS_SUCCESS;
}

enum nvtx_status nvtx_validate_record(
    const struct nvtx_record *record,
    uint32_t offset)
{
    if (!record)
        return NVTX_STATUS_INVALID_PARAM;

    if (offset != 0 && offset < NVTX_FILE_HEADER_SIZE)
        return NVTX_STATUS_CORRUPTED;

    if (memcmp(record->magic, NVTX_RECORD_MAGIC, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    if (record->version != NVTX_RECORD_VERSION)
        return NVTX_STATUS_CORRUPTED;

    if (record->record_size < NVTX_RECORD_MIN_SIZE ||
        record->record_size > NVTX_RECORD_MAX_SIZE)
        return NVTX_STATUS_CORRUPTED;

    if (record->record_size % NVTX_RECORD_ALIGN != 0)
        return NVTX_STATUS_CORRUPTED;

    if (record->message_length > NVTX_MAX_MESSAGE_LENGTH)
        return NVTX_STATUS_CORRUPTED;

    if (record->record_size != nvtx_record_disk_size(record->message_length))
        return NVTX_STATUS_CORRUPTED;

    if (record->severity > NVTX_SEVERITY_CRITICAL ||
        record->reserved0 != 0 || record->reserved1 != 0 || record->flags != 0)
        return NVTX_STATUS_CORRUPTED;

    if (record->failure > 1)
        return NVTX_STATUS_CORRUPTED;

    struct nvtx_record mutable_rec = *record;
    nvtx_record_unpack_footer(&mutable_rec);

    uint32_t computed = nvtx_record_checksum(&mutable_rec);
    if (computed != mutable_rec.record_checksum)
        return NVTX_STATUS_CORRUPTED;

    if (memcmp(mutable_rec.commit_marker, NVTX_COMMIT_MARKER, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Cursor Operations (chunk-aware, variable-length)
 * ================================================================ */

enum nvtx_status nvtx_cursor_init(NVTX_LOGGER *logger, nvtx_cursor_t *cursor)
{
    if (!logger || !cursor)
        return NVTX_STATUS_INVALID_PARAM;
    if (!logger->is_open)
        return NVTX_STATUS_ERROR;

    cursor->logger         = logger;
    cursor->current_offset = NVTX_FILE_HEADER_SIZE;
    cursor->record_offset  = 0;
    cursor->records_end    = 0;
    cursor->record_index   = 0;
    cursor->is_valid       = 1;

    return NVTX_STATUS_SUCCESS;
}

enum nvtx_status nvtx_cursor_next(nvtx_cursor_t *cursor, struct nvtx_record *record)
{
    if (!cursor || !record || !cursor->is_valid)
        return NVTX_STATUS_INVALID_PARAM;

    NVTX_LOGGER *l = cursor->logger;

    while (cursor->current_offset + NVTX_CHUNK_HEADER_SIZE <= l->file_size) {
        struct nvtx_chunk_header chunk_hdr;

        if (cursor->record_offset == 0 || cursor->records_end == 0) {
            if (l->ops->read(l->file_handle, cursor->current_offset,
                             &chunk_hdr, sizeof(chunk_hdr)) != 0) {
                cursor->is_valid = 0;
                return NVTX_STATUS_IO_ERROR;
            }

            if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0) {
                cursor->current_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            uint32_t computed_hdr_crc = nvtx_compute_chunk_header_checksum(&chunk_hdr);
            if (computed_hdr_crc != chunk_hdr.header_crc32 ||
                chunk_hdr.chunk_size != NVTX_CHUNK_SIZE ||
                chunk_hdr.header_size != NVTX_CHUNK_HEADER_SIZE ||
                chunk_hdr.records_data_size > NVTX_CHUNK_DATA_SIZE ||
                cursor->current_offset > l->file_size ||
                NVTX_CHUNK_HEADER_SIZE + chunk_hdr.records_data_size >
                    l->file_size - cursor->current_offset) {
                cursor->current_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            uint8_t crc_buf[1024];
            uint32_t crc = nvtx_crc32_init();
            uint32_t remaining = chunk_hdr.records_data_size;
            uint32_t crc_offset = cursor->current_offset + NVTX_CHUNK_HEADER_SIZE;
            int crc_io_error = 0;
            while (remaining > 0) {
                uint32_t amount = remaining < sizeof(crc_buf) ?
                                  remaining : (uint32_t)sizeof(crc_buf);
                if (l->ops->read(l->file_handle, crc_offset, crc_buf, amount) != 0) {
                    crc_io_error = 1;
                    break;
                }
                crc = nvtx_crc32_update(crc, crc_buf, amount);
                crc_offset += amount;
                remaining -= amount;
            }
            if (crc_io_error) {
                cursor->is_valid = 0;
                return NVTX_STATUS_IO_ERROR;
            }
            if (nvtx_crc32_finalize(crc) != chunk_hdr.records_crc32) {
                cursor->current_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            cursor->record_offset = cursor->current_offset + NVTX_CHUNK_HEADER_SIZE;
            cursor->records_end = cursor->record_offset + chunk_hdr.records_data_size;
        }

        while (cursor->record_offset + NVTX_RECORD_MIN_SIZE <= cursor->records_end &&
               cursor->record_offset + NVTX_RECORD_MIN_SIZE <= l->file_size) {

            uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
            if (l->ops->read(l->file_handle, cursor->record_offset,
                             fixed_buf, NVTX_RECORD_MIN_SIZE) != 0) {
                cursor->record_offset += NVTX_RECORD_MIN_SIZE;
                cursor->record_index++;
                continue;
            }

            if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
                if (free_size == 0)
                    free_size = NVTX_RECORD_MIN_SIZE;
                cursor->record_offset += NVTX_ALIGN_RECORD(free_size);
                cursor->record_index++;
                continue;
            }

            uint16_t on_disk_size = 0;
            memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));

            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE ||
                cursor->record_offset + on_disk_size > cursor->records_end ||
                cursor->record_offset + on_disk_size > l->file_size) {
                cursor->record_offset += NVTX_RECORD_MIN_SIZE;
                cursor->record_index++;
                continue;
            }

            memset(record, 0, sizeof(*record));
            if (l->ops->read(l->file_handle, cursor->record_offset,
                             record, on_disk_size) != 0) {
                cursor->record_offset += on_disk_size;
                cursor->record_index++;
                continue;
            }

            enum nvtx_status st = nvtx_validate_record(record, cursor->record_offset);
            cursor->record_offset += on_disk_size;
            cursor->record_index++;
            if (st == NVTX_STATUS_SUCCESS) {
                return NVTX_STATUS_SUCCESS;
            }
        }

        cursor->current_offset += NVTX_CHUNK_SIZE;
        cursor->record_offset = 0;
        cursor->records_end    = 0;
    }

    cursor->is_valid = 0;
    return NVTX_STATUS_NOT_FOUND;
}

/* ================================================================
 *  Record Resolve (v4 string pool lookup)
 * ================================================================ */

void nvtx_record_resolve(
    const struct nvtx_file_header *header,
    const struct nvtx_record *record,
    struct nvtx_record_resolved *out)
{
    if (!header || !record || !out)
        return;

    out->base = *record;

    char comp_buf[NVTX_STRING_MAX_LEN + 1];
    char src_buf[NVTX_STRING_MAX_LEN + 1];
    char task_buf[NVTX_STRING_MAX_LEN + 1];

    nvtx_string_pool_resolve(header, record->component_idx,
                             comp_buf, sizeof(comp_buf));
    strncpy(out->component, comp_buf, sizeof(out->component) - 1);
    out->component[sizeof(out->component) - 1] = '\0';

    nvtx_string_pool_resolve(header, record->source_idx,
                             src_buf, sizeof(src_buf));
    strncpy(out->source, src_buf, sizeof(out->source) - 1);
    out->source[sizeof(out->source) - 1] = '\0';

    nvtx_string_pool_resolve(header, record->task_idx,
                             task_buf, sizeof(task_buf));
    strncpy(out->task, task_buf, sizeof(out->task) - 1);
    out->task[sizeof(out->task) - 1] = '\0';
}

static int nvtx_event_code_valid(const char *code)
{
    if (!code || strlen(code) != 8)
        return 0;
    int prefix4 = 1;
    for (unsigned i = 0; i < 4; i++)
        if (code[i] < 'A' || code[i] > 'Z')
            prefix4 = 0;
    if (prefix4) {
        for (unsigned i = 4; i < 8; i++)
            if (code[i] < '0' || code[i] > '9')
                return 0;
        return 1;
    }
    for (unsigned i = 0; i < 3; i++)
        if (code[i] < 'A' || code[i] > 'Z')
            return 0;
    if (code[3] != '_')
        return 0;
    for (unsigned i = 4; i < 8; i++)
        if (code[i] < '0' || code[i] > '9')
            return 0;
    return 1;
}

/* ================================================================
 *  Write Event (chunk-aware, immediate flush, variable-length, v4)
 * ================================================================ */

enum nvtx_status nvtx_write_event(
    NVTX_LOGGER *logger,
    const char  *event_code,
    uint8_t     severity,
    uint8_t     failure,
    uint32_t    error_code,
    const char  *component,
    const char  *source,
    const char  *task,
    uint32_t    pid,
    uint16_t    cpu_id,
    const uint8_t *boot_session_id,
    const char  *message)
{
    if (!logger || !logger->is_open)
        return NVTX_STATUS_ERROR;
    if (!event_code || !component || !source)
        return NVTX_STATUS_INVALID_PARAM;
    if (!nvtx_event_code_valid(event_code))
        return NVTX_STATUS_INVALID_PARAM;
    if (severity > NVTX_SEVERITY_CRITICAL)
        return NVTX_STATUS_INVALID_PARAM;
    if (failure > 1)
        return NVTX_STATUS_INVALID_PARAM;
    if (strlen(component) > 7 || strlen(source) > 7 ||
        (task && strlen(task) > 15))
        return NVTX_STATUS_INVALID_PARAM;

    /* Mark the file dirty and persist that state before touching any
     * record bytes. A crash can then never leave newly committed records
     * hidden behind a stale clean footer/header state. */
    if ((logger->header.flags & 0x0001) == 0) {
        logger->header.flags |= 0x0001;
        logger->header.file_size = logger->file_size;
        enum nvtx_status dirty_status = nvtx_flush_header(logger);
        if (dirty_status != NVTX_STATUS_SUCCESS)
            return dirty_status;
        if (!logger->ops->sync ||
            logger->ops->sync(logger->file_handle) != 0)
            return NVTX_STATUS_IO_ERROR;
    }

    struct nvtx_record rec;
    memset(&rec, 0, sizeof(rec));

    memcpy(rec.magic, NVTX_RECORD_MAGIC, 4);
    rec.version      = NVTX_RECORD_VERSION;
    rec.reserved0    = 0;
    rec.severity     = severity;
    rec.failure      = failure;
    rec.error_code   = error_code;
    rec.pid          = pid;
    rec.cpu_id       = cpu_id;
    rec.sequence     = logger->next_sequence++;

    if (logger->timestamp.get_utc_us)
        rec.timestamp_utc_us = logger->timestamp.get_utc_us(logger->timestamp.context);

    {
        size_t len, copy_len;
        len = strlen(event_code);
        copy_len = len < sizeof(rec.event_code) ? len : sizeof(rec.event_code);
        memcpy(rec.event_code, event_code, copy_len);
    }

    rec.component_idx = nvtx_string_pool_intern(&logger->header, component);
    rec.source_idx    = nvtx_string_pool_intern(&logger->header, source);
    rec.task_idx      = nvtx_string_pool_intern(&logger->header, task);
    rec.reserved1     = 0;

    rec.message_length = 0;
    if (message) {
        size_t msg_len = strlen(message);
        if (msg_len > NVTX_MAX_MESSAGE_LENGTH)
            msg_len = NVTX_MAX_MESSAGE_LENGTH;
        rec.message_length = (uint16_t)msg_len;
        if (msg_len > 0)
            memcpy(rec.message, message, msg_len);
    }

    if (boot_session_id)
        memcpy(rec.boot_session_id, boot_session_id, 16);
    else if (logger->uuid.generate) {
        uint8_t session_id[16] = {0};
        logger->uuid.generate(session_id, logger->uuid.context);
        memcpy(rec.boot_session_id, session_id, 16);
    }

    rec.record_size = nvtx_record_disk_size(rec.message_length);

    nvtx_pack_record_footer(&rec);

    int need_new_chunk = 0;

    if (logger->current_chunk_offset == 0) {
        need_new_chunk = 1;
    } else {
        uint32_t used_in_chunk = logger->current_chunk.records_data_size + rec.record_size;
        if (used_in_chunk > NVTX_CHUNK_DATA_SIZE)
            need_new_chunk = 1;
    }

    if (need_new_chunk) {
        if (logger->file_size > NVTX_MAX_FILE_SIZE -
                                NVTX_CHUNK_SIZE - NVTX_FOOTER_SIZE ||
            logger->record_count == UINT32_MAX ||
            logger->next_sequence == 0 ||
            logger->next_sequence == UINT32_MAX)
            return NVTX_STATUS_FULL;
        if (logger->current_chunk_offset != 0) {
            enum nvtx_status st = nvtx_flush_current_chunk(logger);
            if (st != NVTX_STATUS_SUCCESS)
                return st;
        }

        logger->current_chunk_offset = logger->file_size;
        uint8_t chunk_uuid[16] = {0};
        if (logger->uuid.generate)
            logger->uuid.generate(chunk_uuid, logger->uuid.context);
        uint64_t now = 0;
        if (logger->timestamp.get_utc_us)
            now = logger->timestamp.get_utc_us(logger->timestamp.context);

        nvtx_init_chunk_header(&logger->current_chunk, rec.sequence, now, chunk_uuid);

        logger->current_chunk.header_crc32 =
            nvtx_compute_chunk_header_checksum(&logger->current_chunk);
        if (logger->ops->write(logger->file_handle, logger->current_chunk_offset,
                               &logger->current_chunk, sizeof(logger->current_chunk)) != 0)
            return NVTX_STATUS_IO_ERROR;

        /* Chunks occupy fixed 64 KiB extents, matching reader traversal. */
        logger->file_size = logger->current_chunk_offset + NVTX_CHUNK_SIZE;
        if (!logger->ops->truncate ||
            logger->ops->truncate(logger->file_handle, logger->file_size) != 0)
            return NVTX_STATUS_IO_ERROR;

        if (logger->header.chunk_count == 0)
            logger->header.first_chunk_offset = logger->current_chunk_offset;
        logger->header.last_chunk_offset = logger->current_chunk_offset;
        logger->header.chunk_count++;
    }

    uint32_t record_write_offset = logger->current_chunk_offset +
                                   NVTX_CHUNK_HEADER_SIZE +
                                   logger->current_chunk.records_data_size;
    if (logger->ops->write(logger->file_handle, record_write_offset,
                           &rec, rec.record_size) != 0)
        return NVTX_STATUS_IO_ERROR;

    logger->record_count++;

    logger->current_chunk.records_data_size += rec.record_size;
    logger->current_chunk.record_count++;
    logger->current_chunk.last_record_id = rec.sequence;

    /* Commit data, then its chunk checksum/metadata, then the file index. */
    enum nvtx_status flush_status = nvtx_flush_current_chunk(logger);
    if (flush_status != NVTX_STATUS_SUCCESS)
        return flush_status;

    logger->header.flags |= 0x0001;
    logger->header.total_record_count = logger->record_count;
    logger->header.global_sequence = rec.sequence;
    logger->header.file_size = logger->file_size;
    if (logger->timestamp.get_utc_us)
        logger->header.modification_time_utc_us =
            logger->timestamp.get_utc_us(logger->timestamp.context);
    flush_status = nvtx_flush_header(logger);
    if (flush_status != NVTX_STATUS_SUCCESS)
        return flush_status;
    if (logger->ops->sync && logger->ops->sync(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Flush
 * ================================================================ */

enum nvtx_status nvtx_flush_header(NVTX_LOGGER *logger)
{
    if (!logger || !logger->is_open)
        return NVTX_STATUS_ERROR;

    logger->header.header_checksum = nvtx_compute_header_checksum(&logger->header);
    return (logger->ops->write(logger->file_handle, 0,
                               &logger->header, sizeof(logger->header)) == 0)
        ? NVTX_STATUS_SUCCESS : NVTX_STATUS_IO_ERROR;
}

enum nvtx_status nvtx_flush_footer(NVTX_LOGGER *logger)
{
    if (!logger || !logger->is_open)
        return NVTX_STATUS_ERROR;

    logger->footer.footer_checksum = nvtx_compute_footer_checksum(&logger->footer);
    uint32_t footer_offset = logger->file_size;
    return (logger->ops->write(logger->file_handle, footer_offset,
                               &logger->footer, sizeof(logger->footer)) == 0)
        ? NVTX_STATUS_SUCCESS : NVTX_STATUS_IO_ERROR;
}

/* ================================================================
 *  Finalize
 * ================================================================ */

enum nvtx_status nvtx_finalize(NVTX_LOGGER *logger)
{
    if (!logger || !logger->is_open)
        return NVTX_STATUS_ERROR;

    if (logger->current_chunk_offset != 0) {
        logger->current_chunk.flags &= ~0x0001;
        enum nvtx_status st = nvtx_flush_current_chunk(logger);
        if (st != NVTX_STATUS_SUCCESS)
            return st;
    }

    logger->footer.last_valid_record_id = logger->next_sequence > 1 ?
                                           logger->next_sequence - 1 : 0;
    logger->footer.valid_record_count = logger->record_count;
    logger->footer.highest_sequence = logger->next_sequence > 1 ?
                                      logger->next_sequence - 1 : 0;
    enum nvtx_status st = nvtx_flush_footer(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;

    logger->header.file_size = logger->file_size + NVTX_FOOTER_SIZE;
    logger->header.total_record_count = logger->record_count;
    logger->header.global_sequence = logger->next_sequence - 1;
    logger->header.flags &= ~0x0001;

    st = nvtx_flush_header(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;

    if (logger->ops->sync && logger->ops->sync(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;

    if (logger->owns_handle && logger->ops->close &&
        logger->ops->close(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;

    logger->file_handle = NULL;
    logger->is_open = 0;
    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Rotation
 * ================================================================ */

static enum nvtx_status nvtx_start_new_log(NVTX_LOGGER *logger)
{
    uint8_t log_uuid[16] = {0};
    if (!logger || !logger->is_open || !logger->file_handle ||
        !logger->ops->truncate)
        return NVTX_STATUS_INVALID_PARAM;
    if (logger->uuid.generate)
        logger->uuid.generate(log_uuid, logger->uuid.context);
    if (logger->ops->truncate(logger->file_handle, 0) != 0)
        return NVTX_STATUS_IO_ERROR;
    memset(&logger->header, 0, sizeof(logger->header));
    nvtx_default_init_header(&logger->header, log_uuid, NULL);
    if (logger->timestamp.get_utc_us)
        logger->header.creation_time_utc_us =
            logger->timestamp.get_utc_us(logger->timestamp.context);
    logger->header.header_checksum = nvtx_compute_header_checksum(&logger->header);
    if (logger->ops->write(logger->file_handle, 0, &logger->header,
                           sizeof(logger->header)) != 0)
        return NVTX_STATUS_IO_ERROR;
    if (logger->ops->sync && logger->ops->sync(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;
    nvtx_default_init_footer(&logger->footer, log_uuid);
    logger->footer.footer_checksum = nvtx_compute_footer_checksum(&logger->footer);
    memset(&logger->current_chunk, 0, sizeof(logger->current_chunk));
    logger->file_size = NVTX_FILE_HEADER_SIZE;
    logger->record_count = 0;
    logger->next_sequence = 1;
    logger->current_chunk_offset = 0;
    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Rotation
 * ================================================================ */

enum nvtx_status nvtx_rotate(
    NVTX_LOGGER *logger,
    const nvtx_rotation_policy *policy)
{
    if (!logger || !policy)
        return NVTX_STATUS_INVALID_PARAM;
    if (!logger->is_open)
        return NVTX_STATUS_ERROR;
    int rotate = (policy->max_file_size && logger->file_size >= policy->max_file_size) ||
                 (policy->max_records && logger->record_count >= policy->max_records);
    if (!rotate && policy->max_age_seconds && logger->timestamp.get_utc_us) {
        uint64_t now = logger->timestamp.get_utc_us(logger->timestamp.context);
        rotate = now > logger->header.creation_time_utc_us &&
                 (now - logger->header.creation_time_utc_us) / 1000000ULL >=
                    policy->max_age_seconds;
    }
    if (!rotate)
        return NVTX_STATUS_SUCCESS;
    enum nvtx_status st = nvtx_finalize(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;
    void *handle = NULL;
    if (logger->ops->open(logger->file_path, &handle) != 0 || !handle)
        return NVTX_STATUS_IO_ERROR;
    logger->file_handle = handle;
    logger->is_open = 1;
    logger->owns_handle = 1;
    return nvtx_start_new_log(logger);
}

/* ================================================================
 *  Log Rotation with Backup
 * ================================================================ */

static void nvtx_format_boot_filename(uint64_t us, char *buf, size_t buf_size)
{
    snprintf(buf, buf_size, "Boot_%016llx.nvtx", (unsigned long long)us);
}

enum nvtx_status nvtx_rotate_backup(
    NVTX_LOGGER *logger,
    const char *backup_dir,
    uint32_t max_backups,
    const nvtx_rotation_policy *policy)
{
    if (!logger || !backup_dir || !policy)
        return NVTX_STATUS_INVALID_PARAM;
    if (!logger->is_open)
        return NVTX_STATUS_ERROR;
    int rotate = (policy->max_file_size && logger->file_size >= policy->max_file_size) ||
                 (policy->max_records && logger->record_count >= policy->max_records);
    if (!rotate && policy->max_age_seconds && logger->timestamp.get_utc_us) {
        uint64_t now = logger->timestamp.get_utc_us(logger->timestamp.context);
        rotate = now > logger->header.creation_time_utc_us &&
                 (now - logger->header.creation_time_utc_us) / 1000000ULL >=
                    policy->max_age_seconds;
    }
    if (!rotate)
        return NVTX_STATUS_SUCCESS;

    enum nvtx_status st = nvtx_finalize(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;
    void *source = NULL;
    if (logger->ops->open(logger->file_path, &source) != 0 || !source)
        return NVTX_STATUS_IO_ERROR;
    logger->file_handle = source;
    logger->is_open = 1;
    logger->owns_handle = 1;

    uint32_t disk_size = 0;
    if (!logger->ops->get_size ||
        logger->ops->get_size(source, &disk_size) != 0 ||
        disk_size < NVTX_FILE_HEADER_SIZE + NVTX_FOOTER_SIZE)
        return NVTX_STATUS_IO_ERROR;
    uint64_t now = logger->timestamp.get_utc_us ?
        logger->timestamp.get_utc_us(logger->timestamp.context) : 0;
    char name[64], path[512];
    nvtx_format_boot_filename(now, name, sizeof(name));
    int plen = snprintf(path, sizeof(path), "%s/%s", backup_dir, name);
    if (plen < 0 || (size_t)plen >= sizeof(path))
        return NVTX_STATUS_INVALID_PARAM;
    void *backup = NULL;
    if (logger->ops->open(path, &backup) != 0 || !backup)
        return NVTX_STATUS_IO_ERROR;
    if (logger->ops->truncate && logger->ops->truncate(backup, 0) != 0) {
        (void)logger->ops->close(backup);
        return NVTX_STATUS_IO_ERROR;
    }
    uint8_t buffer[4096];
    for (uint32_t off = 0; off < disk_size;) {
        uint32_t n = disk_size - off;
        if (n > sizeof(buffer)) n = (uint32_t)sizeof(buffer);
        if (logger->ops->read(source, off, buffer, n) != 0 ||
            logger->ops->write(backup, off, buffer, n) != 0) {
            (void)logger->ops->close(backup);
            return NVTX_STATUS_IO_ERROR;
        }
        off += n;
    }
    if ((logger->ops->sync && logger->ops->sync(backup) != 0) ||
        (logger->ops->close && logger->ops->close(backup) != 0))
        return NVTX_STATUS_IO_ERROR;

    st = nvtx_start_new_log(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;

    if (max_backups && logger->ops->list_dir && logger->ops->delete_file) {
        uint32_t limit = max_backups >= 255 ? 256 : max_backups + 1;
        char (*names)[256] = (char (*)[256])calloc(limit, 256);
        if (!names) return NVTX_STATUS_ERROR;
        uint32_t count = 0;
        if (logger->ops->list_dir(backup_dir, ".nvtx", names, limit, &count) != 0) {
            free(names);
            return NVTX_STATUS_IO_ERROR;
        }
        while (count > max_backups) {
            uint32_t oldest = 0;
            for (uint32_t i = 1; i < count; i++)
                if (strcmp(names[i], names[oldest]) < 0) oldest = i;
            char old_path[512];
            int n = snprintf(old_path, sizeof(old_path), "%s/%s",
                             backup_dir, names[oldest]);
            if (n < 0 || (size_t)n >= sizeof(old_path) ||
                logger->ops->delete_file(old_path) != 0) {
                free(names);
                return NVTX_STATUS_IO_ERROR;
            }
            if (oldest + 1 < count)
                memmove(names[oldest], names[oldest + 1],
                        (count - oldest - 1) * 256);
            count--;
        }
        free(names);
    }
    return NVTX_STATUS_SUCCESS;
}


/* ================================================================
 *  Log Compaction (delete oldest boot)
 * ================================================================ */

enum nvtx_status nvtx_compact(
    NVTX_LOGGER *logger,
    uint32_t target_size)
{
    if (!logger)
        return NVTX_STATUS_INVALID_PARAM;
    if (!logger->is_open)
        return NVTX_STATUS_ERROR;

    while (logger->file_size > target_size) {
        struct {
            uint8_t  id[16];
            uint64_t first_timestamp;
            int      found;
        } boots[256];
        uint32_t boot_count = 0;

        uint32_t chunk_offset = NVTX_FILE_HEADER_SIZE;
        while (chunk_offset + NVTX_CHUNK_HEADER_SIZE <= logger->file_size) {
            struct nvtx_chunk_header chunk_hdr;
            if (logger->ops->read(logger->file_handle, chunk_offset,
                                  &chunk_hdr, sizeof(chunk_hdr)) != 0) {
                chunk_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0) {
                chunk_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
            uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                               chunk_hdr.records_data_size;

            while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
                   rec_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {
                uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
                if (logger->ops->read(logger->file_handle, rec_offset,
                                      fixed_buf, NVTX_RECORD_MIN_SIZE) != 0) {
                    rec_offset += NVTX_RECORD_MIN_SIZE;
                    continue;
                }

                if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                    uint32_t free_size = 0;
                    memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
                    if (free_size == 0)
                        free_size = NVTX_RECORD_MIN_SIZE;
                    rec_offset += NVTX_ALIGN_RECORD(free_size);
                    continue;
                }

                uint16_t on_disk_size = 0;
                memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));
                if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                    on_disk_size > NVTX_RECORD_MAX_SIZE ||
                    rec_offset + on_disk_size > rec_end ||
                    rec_offset + on_disk_size > logger->file_size) {
                    rec_offset += NVTX_RECORD_MIN_SIZE;
                    continue;
                }

                struct nvtx_record rec;
                memset(&rec, 0, sizeof(rec));
                if (logger->ops->read(logger->file_handle, rec_offset,
                                      &rec, on_disk_size) != 0) {
                    rec_offset += on_disk_size;
                    continue;
                }

                if (nvtx_validate_record(&rec, rec_offset) == NVTX_STATUS_SUCCESS) {
                    int found = 0;
                    for (uint32_t b = 0; b < boot_count; b++) {
                        if (memcmp(boots[b].id, rec.boot_session_id, 16) == 0) {
                            found = 1;
                            break;
                        }
                    }
                    if (!found && boot_count < 256) {
                        memcpy(boots[boot_count].id, rec.boot_session_id, 16);
                        boots[boot_count].first_timestamp = rec.timestamp_utc_us;
                        boots[boot_count].found = 1;
                        boot_count++;
                    }
                }

                rec_offset += on_disk_size;
            }

            chunk_offset += NVTX_CHUNK_SIZE;
        }

        if (boot_count == 0)
            break;

        uint32_t oldest_boot = 0;
        for (uint32_t b = 1; b < boot_count; b++) {
            if (boots[b].first_timestamp < boots[oldest_boot].first_timestamp)
                oldest_boot = b;
        }

        uint8_t target_boot_id[16];
        memcpy(target_boot_id, boots[oldest_boot].id, 16);

        chunk_offset = NVTX_FILE_HEADER_SIZE;
        while (chunk_offset + NVTX_CHUNK_HEADER_SIZE <= logger->file_size) {
            struct nvtx_chunk_header chunk_hdr;
            if (logger->ops->read(logger->file_handle, chunk_offset,
                                  &chunk_hdr, sizeof(chunk_hdr)) != 0) {
                chunk_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0) {
                chunk_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
            uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                               chunk_hdr.records_data_size;

            while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
                   rec_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {
                uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
                if (logger->ops->read(logger->file_handle, rec_offset,
                                      fixed_buf, NVTX_RECORD_MIN_SIZE) != 0) {
                    rec_offset += NVTX_RECORD_MIN_SIZE;
                    continue;
                }

                if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                    uint32_t free_size = 0;
                    memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
                    if (free_size == 0)
                        free_size = NVTX_RECORD_MIN_SIZE;
                    rec_offset += NVTX_ALIGN_RECORD(free_size);
                    continue;
                }

                uint16_t on_disk_size = 0;
                memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));
                if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                    on_disk_size > NVTX_RECORD_MAX_SIZE ||
                    rec_offset + on_disk_size > rec_end ||
                    rec_offset + on_disk_size > logger->file_size) {
                    rec_offset += NVTX_RECORD_MIN_SIZE;
                    continue;
                }

                struct nvtx_record rec;
                memset(&rec, 0, sizeof(rec));
                if (logger->ops->read(logger->file_handle, rec_offset,
                                      &rec, on_disk_size) != 0) {
                    rec_offset += on_disk_size;
                    continue;
                }

                if (nvtx_validate_record(&rec, rec_offset) == NVTX_STATUS_SUCCESS) {
                    if (memcmp(rec.boot_session_id, target_boot_id, 16) == 0) {
                        uint8_t free_buf[NVTX_RECORD_MAX_SIZE];
                        nvtx_write_free_record_at(free_buf, on_disk_size);
                        logger->ops->write(logger->file_handle, rec_offset,
                                           free_buf, on_disk_size);
                    }
                }

                rec_offset += on_disk_size;
            }

            nvtx_coalesce_free_records(logger, chunk_offset);

            chunk_hdr.record_count = nvtx_count_records_in_chunk(logger, chunk_offset);
            chunk_hdr.header_crc32 = nvtx_compute_chunk_header_checksum(&chunk_hdr);

            logger->ops->write(logger->file_handle, chunk_offset,
                               &chunk_hdr, sizeof(chunk_hdr));

            if (logger->ops->sync)
                logger->ops->sync(logger->file_handle);

            chunk_offset += NVTX_CHUNK_SIZE;
        }
    }

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Reset
 * ================================================================ */

enum nvtx_status nvtx_reset(
    NVTX_LOGGER *logger)
{
    if (!logger || !logger->is_open)
        return NVTX_STATUS_ERROR;
    enum nvtx_status st = nvtx_start_new_log(logger);
    if (st != NVTX_STATUS_SUCCESS)
        return st;
    return nvtx_write_event(logger, "BOOT0028", NVTX_SEVERITY_WARN, 0, 0,
                            "NBLD", "boot", "log_clear", 0, 0, NULL,
                            "Event log was reset/cleared by operator");
}

/* ================================================================
 *  Statistics (chunk-aware, variable-length)
 * ================================================================ */

enum nvtx_status nvtx_get_stats(
    NVTX_LOGGER *logger,
    uint32_t *total_events,
    uint32_t *valid_events,
    uint32_t *corrupted_events)
{
    if (!logger)
        return NVTX_STATUS_INVALID_PARAM;

    uint32_t total = 0;
    uint32_t valid = 0;
    uint32_t corrupted = 0;

    uint32_t chunk_offset = NVTX_FILE_HEADER_SIZE;
    while (chunk_offset + NVTX_CHUNK_HEADER_SIZE <= logger->file_size) {
        struct nvtx_chunk_header chunk_hdr;
        if (logger->ops->read(logger->file_handle, chunk_offset,
                              &chunk_hdr, sizeof(chunk_hdr)) != 0) {
            chunk_offset += NVTX_CHUNK_SIZE;
            continue;
        }

        if (memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) != 0) {
            chunk_offset += NVTX_CHUNK_SIZE;
            continue;
        }

        uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        uint32_t rec_end = chunk_offset + NVTX_CHUNK_HEADER_SIZE +
                           chunk_hdr.records_data_size;

        while (rec_offset + NVTX_RECORD_MIN_SIZE <= rec_end &&
               rec_offset + NVTX_RECORD_MIN_SIZE <= logger->file_size) {

            uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
            if (logger->ops->read(logger->file_handle, rec_offset,
                                  fixed_buf, NVTX_RECORD_MIN_SIZE) != 0) {
                rec_offset += NVTX_RECORD_MIN_SIZE;
                total++;
                corrupted++;
                continue;
            }

            if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                memcpy(&free_size, fixed_buf + 4, sizeof(free_size));
                if (free_size == 0)
                    free_size = NVTX_RECORD_MIN_SIZE;
                rec_offset += NVTX_ALIGN_RECORD(free_size);
                continue;
            }

            uint16_t on_disk_size = 0;
            memcpy(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));

            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE ||
                rec_offset + on_disk_size > rec_end ||
                rec_offset + on_disk_size > logger->file_size) {
                rec_offset += NVTX_RECORD_MIN_SIZE;
                total++;
                corrupted++;
                continue;
            }

            struct nvtx_record rec;
            memset(&rec, 0, sizeof(rec));
            if (logger->ops->read(logger->file_handle, rec_offset,
                                  &rec, on_disk_size) != 0) {
                rec_offset += on_disk_size;
                total++;
                corrupted++;
                continue;
            }

            total++;
            if (nvtx_validate_record(&rec, rec_offset) == NVTX_STATUS_SUCCESS)
                valid++;
            else
                corrupted++;

            rec_offset += on_disk_size;
        }

        chunk_offset += NVTX_CHUNK_SIZE;
    }

    if (total_events)
        *total_events = total;
    if (valid_events)
        *valid_events = valid;
    if (corrupted_events)
        *corrupted_events = corrupted;

    return NVTX_STATUS_SUCCESS;
}

/* ================================================================
 *  Accessors
 * ================================================================ */

uint32_t nvtx_get_sequence(NVTX_LOGGER *logger)
{
    if (!logger)
        return 0;
    return logger->next_sequence > 0 ? logger->next_sequence - 1 : 0;
}

const uint8_t *nvtx_get_boot_session_id(NVTX_LOGGER *logger)
{
    if (!logger)
        return NULL;
    return logger->header.boot_uuid;
}

const char *nvtx_get_os_code(NVTX_LOGGER *logger)
{
    if (!logger)
        return NULL;
    return logger->header.os_code;
}

/* ================================================================
 *  Event Filtering / Query
 * ================================================================ */

enum nvtx_status nvtx_query_events(
    NVTX_LOGGER *logger,
    const nvtx_query_filter_t *filter,
    struct nvtx_record_resolved *results,
    uint32_t max_results,
    uint32_t *out_count)
{
    if (!logger || !results || max_results == 0)
        return NVTX_STATUS_INVALID_PARAM;
    if (!logger->is_open)
        return NVTX_STATUS_ERROR;

    uint32_t count = 0;
    nvtx_cursor_t cursor;

    enum nvtx_status st = nvtx_cursor_init(logger, &cursor);
    if (st != NVTX_STATUS_SUCCESS)
        return st;

    struct nvtx_record rec;
    while (count < max_results) {
        st = nvtx_cursor_next(&cursor, &rec);
        if (st != NVTX_STATUS_SUCCESS)
            break;

        if (filter) {
            if (filter->start_time > 0 && rec.timestamp_utc_us < filter->start_time)
                continue;
            if (filter->end_time > 0 && rec.timestamp_utc_us > filter->end_time)
                continue;

            if (filter->filter_severity) {
                enum nvtx_severity sev = nvtx_parse_severity(filter->filter_severity);
                if (rec.severity != (uint8_t)sev)
                    continue;
            }

            if (filter->filter_event) {
                if (strncmp(rec.event_code, filter->filter_event, 8) != 0)
                    continue;
            }

            if (filter->filter_component) {
                char comp_buf[NVTX_STRING_MAX_LEN + 1];
                nvtx_string_pool_resolve(&logger->header, rec.component_idx,
                                         comp_buf, sizeof(comp_buf));
                if (strcmp(comp_buf, filter->filter_component) != 0)
                    continue;
            }

            if (filter->max_results > 0 && count >= filter->max_results)
                break;
        }

        nvtx_record_resolve(&logger->header, &rec, &results[count]);
        count++;
    }

    if (out_count)
        *out_count = count;

    return count > 0 ? NVTX_STATUS_SUCCESS : NVTX_STATUS_NOT_FOUND;
}
