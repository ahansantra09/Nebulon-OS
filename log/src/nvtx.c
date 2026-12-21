/**
 * nvtx.c - NVTX static library implementation (format v5, record v4)
 *
 * NVTX-native chunked architecture; not binary-compatible with Windows EVTX:
 *   - File: [NVTX FileHeader 4096B] [NVTX Chunk 64KB] ... [NVTX FileFooter 64B]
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
#include "hkdf.h"
#include "sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * Keep NVTX's record/string copies inside this module. Stage-2's relocated
 * GNU-EFI image must not dispatch these calls through an unresolved memcpy
 * GOT entry. Volatile accesses prevent the compiler from folding this helper
 * back into an external memcpy call.
 */
static void nvtx_copy_bytes(void *destination, const void *source, size_t size)
{
    volatile uint8_t *dst = (volatile uint8_t *)destination;
    const volatile uint8_t *src = (const volatile uint8_t *)source;
    for (size_t i = 0; i < size; ++i)
        dst[i] = src[i];
}

static int nvtx_join_path(char *out, size_t out_size,
                          const char *directory, const char *filename)
{
    size_t dir_len;
    size_t name_len;
    if (!out || !directory || !filename || out_size == 0)
        return -1;
    dir_len = strlen(directory);
    name_len = strlen(filename);
    if (dir_len + 1U + name_len + 1U > out_size)
        return -1;
    nvtx_copy_bytes(out, directory, dir_len);
    out[dir_len] = '/';
    nvtx_copy_bytes(out + dir_len + 1U, filename, name_len + 1U);
    return 0;
}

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
    uint8_t                    integrity_key[32];
    uint8_t                    integrity_key_id[16];
    uint8_t                    last_chunk_mac[32];
    uint8_t                    current_chunk_previous_mac[32];
    int                        integrity_enabled;
};

#define NVTX_FLAG_DIRTY          0x0001u
#define NVTX_FLAG_AUTHENTICATED  0x0002u
#define NVTX_AUTH_ALGORITHM_HMAC_SHA256 1u

static const uint8_t nvtx_header_mac_label[] = "NEBULON-NVTX-HEADER-v5";
static const uint8_t nvtx_chunk_mac_label[] = "NEBULON-NVTX-CHUNK-v5";

static int nvtx_constant_time_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t difference = 0;
    for (size_t i = 0; i < n; ++i)
        difference |= (uint8_t)(a[i] ^ b[i]);
    return difference == 0;
}

static void nvtx_secure_zero(void *buffer, size_t size)
{
    volatile uint8_t *p = (volatile uint8_t *)buffer;
    while (size--)
        *p++ = 0;
}

static void nvtx_compute_header_mac(const NVTX_LOGGER *logger,
                                    const struct nvtx_file_header *header,
                                    uint8_t out[32])
{
    struct nvtx_file_header copy = *header;
    HMAC_SHA256_CTX hmac;
    copy.header_checksum = 0;
    memset(copy.auth_header_mac, 0, sizeof(copy.auth_header_mac));
    hmac_sha256_init(&hmac, logger->integrity_key, sizeof(logger->integrity_key));
    hmac_sha256_update(&hmac, nvtx_header_mac_label, sizeof(nvtx_header_mac_label) - 1);
    hmac_sha256_update(&hmac, (const uint8_t *)&copy, sizeof(copy));
    hmac_sha256_final(&hmac, out);
    nvtx_secure_zero(&copy, sizeof(copy));
}

static int nvtx_refresh_header_auth(NVTX_LOGGER *logger)
{
    uint8_t mac[32];
    if (!(logger->header.flags & NVTX_FLAG_AUTHENTICATED))
        return 0;
    if (!logger->integrity_enabled ||
        logger->header.auth_algorithm != NVTX_AUTH_ALGORITHM_HMAC_SHA256 ||
        logger->header.auth_flags != 1)
        return -1;
    nvtx_compute_header_mac(logger, &logger->header, mac);
    nvtx_copy_bytes(logger->header.auth_header_mac, mac, sizeof(mac));
    nvtx_secure_zero(mac, sizeof(mac));
    return 0;
}

static int nvtx_verify_header_auth(NVTX_LOGGER *logger)
{
    uint8_t mac[32];
    if (!(logger->header.flags & NVTX_FLAG_AUTHENTICATED))
        return logger->integrity_enabled ? -1 : 0;
    if (!logger->integrity_enabled ||
        logger->header.auth_algorithm != NVTX_AUTH_ALGORITHM_HMAC_SHA256 ||
        logger->header.auth_flags != 1 ||
        !nvtx_constant_time_equal(logger->integrity_key_id,
                                  logger->header.auth_key_id, 16))
        return -1;
    nvtx_compute_header_mac(logger, &logger->header, mac);
    int valid = nvtx_constant_time_equal(mac, logger->header.auth_header_mac, 32);
    nvtx_secure_zero(mac, sizeof(mac));
    return valid ? 0 : -1;
}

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

static int nvtx_uuid_is_zero(const uint8_t uuid[16])
{
    uint8_t value = 0;
    for (size_t i = 0; i < 16; i++)
        value |= uuid[i];
    return value == 0;
}

void nvtx_uuid_to_string(const uint8_t uuid[16], char *out, size_t out_size)
{
    if (out_size < 37) {
        if (out_size > 0)
            out[0] = '\0';
        return;
    }
    static const char hex[] = "0123456789abcdef";
    static const uint8_t hyphens[] = {8, 13, 18, 23};
    size_t src = 0;
    size_t dst = 0;
    for (size_t i = 0; i < 36; ++i) {
        int is_hyphen = 0;
        for (size_t h = 0; h < sizeof(hyphens); ++h) {
            if (i == hyphens[h]) {
                is_hyphen = 1;
                break;
            }
        }
        if (is_hyphen) {
            out[dst++] = '-';
            continue;
        }
        uint8_t byte = uuid[src / 2];
        out[dst++] = (src & 1U) ? hex[byte & 0x0FU] : hex[byte >> 4];
        ++src;
    }
    out[dst] = '\0';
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
    nvtx_copy_bytes(&count, pool, sizeof(count));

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
    nvtx_copy_bytes(pool + end + 1, str, str_len);

    count++;
    nvtx_copy_bytes(pool, &count, sizeof(count));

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
    nvtx_copy_bytes(&count, pool, sizeof(count));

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

    nvtx_copy_bytes(out_buf, pool + offset + 1, copy_len);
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
    nvtx_copy_bytes(hdr->magic, NVTX_FILE_MAGIC, 4);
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
        nvtx_copy_bytes(hdr->log_uuid, log_uuid, 16);
    if (machine_uuid)
        nvtx_copy_bytes(hdr->machine_uuid, machine_uuid, 16);
}

static void nvtx_default_init_footer(struct nvtx_file_footer *ftr,
                                     const uint8_t file_uuid[16])
{
    memset(ftr, 0, sizeof(*ftr));
    nvtx_copy_bytes(ftr->magic, NVTX_FOOTER_MAGIC, 4);
    ftr->footer_size = (uint32_t)NVTX_FOOTER_SIZE;
    nvtx_copy_bytes(ftr->commit_marker, NVTX_FOOTER_MAGIC, 4);
    if (file_uuid)
        nvtx_copy_bytes(ftr->file_uuid, file_uuid, 16);
}

static void nvtx_init_chunk_header(struct nvtx_chunk_header *ch,
                                   uint64_t first_id,
                                   uint64_t chunk_creation_us,
                                   const uint8_t chunk_uuid[16])
{
    memset(ch, 0, sizeof(*ch));
    nvtx_copy_bytes(ch->magic, NVTX_CHUNK_MAGIC, 4);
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
        nvtx_copy_bytes(ch->chunk_uuid, chunk_uuid, 16);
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
    nvtx_copy_bytes(rec->message + msg_len, &crc, sizeof(crc));
    nvtx_copy_bytes(rec->message + msg_len + 4, NVTX_COMMIT_MARKER, 4);
}

void nvtx_record_unpack_footer(struct nvtx_record *rec)
{
    uint16_t msg_len = rec->message_length;
    if ((size_t)msg_len + 8u <= sizeof(rec->message)) {
        nvtx_copy_bytes(&rec->record_checksum, rec->message + msg_len, sizeof(rec->record_checksum));
        nvtx_copy_bytes(rec->commit_marker, rec->message + msg_len + 4, 4);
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

    int authenticated = (logger->header.flags & NVTX_FLAG_AUTHENTICATED) != 0;
    if (authenticated && !logger->integrity_enabled)
        return NVTX_STATUS_AUTH_REQUIRED;
    if (authenticated)
        nvtx_copy_bytes(ch->previous_mac, logger->current_chunk_previous_mac, 32);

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

    uint8_t computed_mac[32];
    if (authenticated) {
        struct nvtx_chunk_header mac_header = *ch;
        HMAC_SHA256_CTX hmac;
        mac_header.header_crc32 = 0;
        memset(mac_header.chunk_mac, 0, sizeof(mac_header.chunk_mac));
        hmac_sha256_init(&hmac, logger->integrity_key, sizeof(logger->integrity_key));
        hmac_sha256_update(&hmac, nvtx_chunk_mac_label,
                           sizeof(nvtx_chunk_mac_label) - 1);
        hmac_sha256_update(&hmac, (const uint8_t *)&mac_header, sizeof(mac_header));
        nvtx_secure_zero(&mac_header, sizeof(mac_header));

        remaining = data_size;
        offset = logger->current_chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        while (remaining > 0) {
            uint32_t amount = remaining < sizeof(records_buf) ?
                              remaining : (uint32_t)sizeof(records_buf);
            if (logger->ops->read(logger->file_handle, offset, records_buf, amount) != 0) {
                nvtx_secure_zero(&hmac, sizeof(hmac));
                return NVTX_STATUS_IO_ERROR;
            }
            hmac_sha256_update(&hmac, records_buf, amount);
            offset += amount;
            remaining -= amount;
        }
        hmac_sha256_final(&hmac, computed_mac);
        nvtx_copy_bytes(ch->chunk_mac, computed_mac, sizeof(ch->chunk_mac));
    } else {
        memset(ch->previous_mac, 0, sizeof(ch->previous_mac));
        memset(ch->chunk_mac, 0, sizeof(ch->chunk_mac));
    }

    ch->header_crc32 = nvtx_compute_chunk_header_checksum(ch);
    if (logger->ops->write(logger->file_handle, logger->current_chunk_offset,
                           ch, sizeof(*ch)) != 0) {
        nvtx_secure_zero(computed_mac, sizeof(computed_mac));
        return NVTX_STATUS_IO_ERROR;
    }
    if (logger->ops->sync && logger->ops->sync(logger->file_handle) != 0) {
        nvtx_secure_zero(computed_mac, sizeof(computed_mac));
        return NVTX_STATUS_IO_ERROR;
    }
    if (authenticated) {
        /* Advance the chain head only after the chunk and its CRC are durable. */
        nvtx_copy_bytes(logger->last_chunk_mac, computed_mac, sizeof(logger->last_chunk_mac));
        nvtx_secure_zero(computed_mac, sizeof(computed_mac));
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
        !ops->truncate || !ops->sync || !ops->close || !ops->get_size ||
        !timestamp.get_utc_us || !uuid.generate)
        return NVTX_STATUS_INVALID_PARAM;

    NVTX_LOGGER *l = (NVTX_LOGGER *)calloc(1, sizeof(NVTX_LOGGER));
    if (!l)
        return NVTX_STATUS_ERROR;

    /* Explicitly establish the closed, unauthenticated initial state. */
    l->file_handle = NULL;
    l->file_size = 0;
    l->current_chunk_offset = 0;
    l->record_count = 0;
    l->next_sequence = 1;
    l->is_open = 0;
    l->owns_handle = 0;
    l->integrity_enabled = 0;
    memset(l->integrity_key, 0, sizeof(l->integrity_key));
    memset(l->integrity_key_id, 0, sizeof(l->integrity_key_id));
    memset(l->last_chunk_mac, 0, sizeof(l->last_chunk_mac));
    memset(l->current_chunk_previous_mac, 0,
           sizeof(l->current_chunk_previous_mac));

    l->ops       = ops;
    l->timestamp = timestamp;
    l->uuid      = uuid;

    *out_logger = l;
    return NVTX_STATUS_SUCCESS;
}

enum nvtx_status nvtx_set_integrity_key(NVTX_LOGGER *logger,
                                               const uint8_t key[32])
{
    uint8_t digest[32];
    if (!logger || !key)
        return NVTX_STATUS_INVALID_PARAM;
    if (logger->is_open)
        return NVTX_STATUS_ERROR;
    uint8_t nonzero = 0;
    for (size_t i = 0; i < 32; ++i)
        nonzero |= key[i];
    if (nonzero == 0)
        return NVTX_STATUS_INVALID_PARAM;
    nvtx_copy_bytes(logger->integrity_key, key, sizeof(logger->integrity_key));
    neb_sha256(logger->integrity_key, sizeof(logger->integrity_key), digest);
    nvtx_copy_bytes(logger->integrity_key_id, digest, sizeof(logger->integrity_key_id));
    nvtx_secure_zero(digest, sizeof(digest));
    logger->integrity_enabled = 1;
    return NVTX_STATUS_SUCCESS;
}

static int nvtx_validate_chunk_disk(NVTX_LOGGER *logger, uint32_t offset,
                                    struct nvtx_chunk_header *out_header)
{
    struct nvtx_chunk_header chunk;
    int authenticated;
    HMAC_SHA256_CTX hmac;
    uint8_t computed_mac[32];
    if (!logger || !logger->file_handle || offset < NVTX_FILE_HEADER_SIZE ||
        offset > logger->file_size ||
        NVTX_CHUNK_SIZE > logger->file_size - offset)
        return 0;
    authenticated = (logger->header.flags & NVTX_FLAG_AUTHENTICATED) != 0;
    if (logger->ops->read(logger->file_handle, offset, &chunk, sizeof(chunk)) != 0)
        return authenticated ? -1 : 0;
    if (memcmp(chunk.magic, NVTX_CHUNK_MAGIC, 4) != 0 ||
        chunk.chunk_size != NVTX_CHUNK_SIZE ||
        chunk.header_size != NVTX_CHUNK_HEADER_SIZE ||
        chunk.records_data_size > NVTX_CHUNK_DATA_SIZE ||
        chunk.records_data_size > NVTX_CHUNK_SIZE - NVTX_CHUNK_HEADER_SIZE ||
        (chunk.flags & (uint16_t)~0x0001u) != 0 ||
        chunk.record_count > chunk.records_data_size / NVTX_RECORD_MIN_SIZE ||
        (chunk.record_count == 0 && chunk.last_record_id != 0) ||
        nvtx_compute_chunk_header_checksum(&chunk) != chunk.header_crc32)
        return authenticated ? -1 : 0;

    if (authenticated) {
        if (!logger->integrity_enabled)
            return -1;
        if (!nvtx_constant_time_equal(chunk.previous_mac,
                                     logger->last_chunk_mac, 32))
            return -2;
        if (chunk.records_data_size == 0 && chunk.record_count == 0) {
            uint8_t zero_mac[32] = {0};
            return nvtx_constant_time_equal(chunk.chunk_mac, zero_mac, 32) ? 2 : -1;
        }
        struct nvtx_chunk_header mac_header = chunk;
        mac_header.header_crc32 = 0;
        memset(mac_header.chunk_mac, 0, sizeof(mac_header.chunk_mac));
        hmac_sha256_init(&hmac, logger->integrity_key, sizeof(logger->integrity_key));
        hmac_sha256_update(&hmac, nvtx_chunk_mac_label,
                           sizeof(nvtx_chunk_mac_label) - 1);
        hmac_sha256_update(&hmac, (const uint8_t *)&mac_header, sizeof(mac_header));
        nvtx_secure_zero(&mac_header, sizeof(mac_header));
    }

    uint8_t buffer[1024];
    uint32_t crc = nvtx_crc32_init();
    uint32_t remaining = chunk.records_data_size;
    uint32_t data_offset = offset + NVTX_CHUNK_HEADER_SIZE;
    while (remaining > 0) {
        uint32_t amount = remaining < sizeof(buffer) ?
                          remaining : (uint32_t)sizeof(buffer);
        if (logger->ops->read(logger->file_handle, data_offset, buffer, amount) != 0) {
            if (authenticated)
                nvtx_secure_zero(&hmac, sizeof(hmac));
            return authenticated ? -1 : 0;
        }
        crc = nvtx_crc32_update(crc, buffer, amount);
        if (authenticated)
            hmac_sha256_update(&hmac, buffer, amount);
        data_offset += amount;
        remaining -= amount;
    }
    if (nvtx_crc32_finalize(crc) != chunk.records_crc32) {
        if (authenticated)
            nvtx_secure_zero(&hmac, sizeof(hmac));
        return authenticated ? -4 : 0;
    }
    if (authenticated) {
        hmac_sha256_final(&hmac, computed_mac);
        int valid = nvtx_constant_time_equal(computed_mac, chunk.chunk_mac, 32);
        nvtx_secure_zero(computed_mac, sizeof(computed_mac));
        if (!valid)
            return -3;
        nvtx_copy_bytes(logger->last_chunk_mac, chunk.chunk_mac, 32);
    }
    if (out_header)
        *out_header = chunk;
    return 1;
}

int nvtx_is_authenticated(NVTX_LOGGER *logger)
{
    return logger && logger->is_open &&
           (logger->header.flags & NVTX_FLAG_AUTHENTICATED) != 0 &&
           logger->integrity_enabled;
}

const uint8_t *nvtx_get_integrity_key_id(NVTX_LOGGER *logger)
{
    return nvtx_is_authenticated(logger) ? logger->header.auth_key_id : NULL;
}

void nvtx_discard(NVTX_LOGGER *logger)
{
    if (!logger)
        return;
    /* nvtx_open closes and clears its handle before returning any failure.
     * Do not re-enter a firmware file callback while unwinding that failure. */
    logger->is_open = 0;
    logger->owns_handle = 0;
    logger->file_handle = NULL;
    nvtx_secure_zero(logger->integrity_key, sizeof(logger->integrity_key));
    nvtx_secure_zero(logger->integrity_key_id, sizeof(logger->integrity_key_id));
    nvtx_secure_zero(logger->last_chunk_mac, sizeof(logger->last_chunk_mac));
    free(logger);
}

void nvtx_destroy(NVTX_LOGGER *logger)
{
    if (!logger)
        return;
    if (logger->is_open && logger->owns_handle && logger->file_handle && logger->ops->close)
        logger->ops->close(logger->file_handle);
    nvtx_secure_zero(logger->integrity_key, sizeof(logger->integrity_key));
    nvtx_secure_zero(logger->integrity_key_id, sizeof(logger->integrity_key_id));
    nvtx_secure_zero(logger->last_chunk_mac, sizeof(logger->last_chunk_mac));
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

    if (file_size == 0) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_NOT_FOUND;
    }
    if (file_size < NVTX_FILE_HEADER_SIZE ||
        file_size > NVTX_MAX_FILE_SIZE + NVTX_FOOTER_SIZE) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }

    if (logger->ops->read(handle, 0, &logger->header, sizeof(logger->header)) != 0) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_IO_ERROR;
    }
    if (nvtx_validate_header(&logger->header, file_size) != NVTX_STATUS_SUCCESS) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }
    if ((logger->header.flags & NVTX_FLAG_AUTHENTICATED) &&
        !logger->integrity_enabled) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_AUTH_REQUIRED;
    }
    if (!(logger->header.flags & NVTX_FLAG_AUTHENTICATED) &&
        logger->integrity_enabled) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_AUTH_REQUIRED;
    }
    if (nvtx_verify_header_auth(logger) != 0) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_AUTH_FAILED;
    }
    memset(logger->last_chunk_mac, 0, sizeof(logger->last_chunk_mac));
    memset(logger->current_chunk_previous_mac, 0,
           sizeof(logger->current_chunk_previous_mac));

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

    if (logger->file_size < NVTX_FILE_HEADER_SIZE) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }
    /* An incomplete trailing extent has no committed chunk header and is
     * excluded from the writable region. It is overwritten by the next
     * allocation, never mistaken for a complete chunk. */
    logger->file_size = NVTX_FILE_HEADER_SIZE +
        ((logger->file_size - NVTX_FILE_HEADER_SIZE) / NVTX_CHUNK_SIZE) *
            NVTX_CHUNK_SIZE;

    /* Rebuild the chunk index from fixed extents. This recovers a committed
     * chunk even if power failed after its chunk commit but before the file
     * header index was updated. Corrupt chunks are skipped, never rewritten. */
    uint32_t physical_chunks =
        (logger->file_size - NVTX_FILE_HEADER_SIZE) / NVTX_CHUNK_SIZE;
    if (physical_chunks > (NVTX_MAX_FILE_SIZE / NVTX_CHUNK_SIZE) ||
        ((logger->header.flags & NVTX_FLAG_AUTHENTICATED) &&
         physical_chunks < logger->header.chunk_count)) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_CORRUPTED;
    }

    uint32_t declared_chunks = logger->header.chunk_count;
    uint32_t valid_chunks = 0;
    uint32_t first_valid_offset = NVTX_FILE_HEADER_SIZE;
    uint32_t last_valid_offset = NVTX_FILE_HEADER_SIZE;
    uint32_t last_valid_index = UINT32_MAX;
    logger->header.chunk_count = 0;
    logger->header.first_chunk_offset = NVTX_FILE_HEADER_SIZE;
    logger->header.last_chunk_offset = NVTX_FILE_HEADER_SIZE;
    logger->record_count = 0;
    uint32_t max_sequence = 0;
    logger->current_chunk_offset = 0;
    memset(&logger->current_chunk, 0, sizeof(logger->current_chunk));

    for (uint32_t i = 0; i < physical_chunks; i++) {
        uint32_t chunk_offset = NVTX_FILE_HEADER_SIZE + i * NVTX_CHUNK_SIZE;
        struct nvtx_chunk_header chunk;
        int chunk_status = nvtx_validate_chunk_disk(logger, chunk_offset, &chunk);
        if (chunk_status < 0 || (chunk_status == 2 && i + 1 != physical_chunks)) {
            if (logger->ops->close)
                (void)logger->ops->close(handle);
            logger->file_handle = NULL;
            logger->is_open = 0;
            if (chunk_status == -2)
                return NVTX_STATUS_AUTH_CHAIN_FAILED;
            if (chunk_status == -3)
                return NVTX_STATUS_AUTH_MAC_FAILED;
            if (chunk_status == -4)
                return NVTX_STATUS_AUTH_INTEGRITY_FAILED;
            return NVTX_STATUS_AUTH_FAILED;
        }
        if (chunk_status == 2)
            break; /* uncommitted empty final extent after a power loss */
        if (chunk_status == 0)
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
        if (valid_chunks == 0)
            first_valid_offset = chunk_offset;
        valid_chunks++;
        last_valid_offset = chunk_offset;
        last_valid_index = i;
        logger->current_chunk_offset = chunk_offset;
        logger->current_chunk = chunk;
        nvtx_copy_bytes(logger->current_chunk_previous_mac, chunk.previous_mac, 32);
        logger->current_chunk.flags |= 0x0001;
    }

    if ((logger->header.flags & NVTX_FLAG_AUTHENTICATED) &&
        valid_chunks < declared_chunks) {
        if (logger->ops->close)
            (void)logger->ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        return NVTX_STATUS_AUTH_INTEGRITY_FAILED;
    }
    logger->header.chunk_count = valid_chunks;
    logger->header.first_chunk_offset = first_valid_offset;
    logger->header.last_chunk_offset = last_valid_offset;
    if (last_valid_index == UINT32_MAX ||
        last_valid_index + 1 != physical_chunks) {
        /* Do not append into an older chunk if a torn final extent exists. */
        logger->current_chunk_offset = 0;
        memset(&logger->current_chunk, 0, sizeof(logger->current_chunk));
        nvtx_copy_bytes(logger->current_chunk_previous_mac, logger->last_chunk_mac, 32);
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
        !config->timestamp.get_utc_us || !config->uuid.generate ||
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

    uint8_t log_uuid[16] = {0};
    uint8_t boot_uuid[16] = {0};
    uint8_t machine_uuid[16] = {0};

    logger->uuid.generate(log_uuid, logger->uuid.context);
    logger->uuid.generate(boot_uuid, logger->uuid.context);
    if (nvtx_uuid_is_zero(log_uuid) || nvtx_uuid_is_zero(boot_uuid)) {
        (void)config->file_ops->close(handle);
        logger->file_handle = NULL;
        logger->is_open = 0;
        logger->owns_handle = 0;
        return NVTX_STATUS_ERROR;
    }

    if (config->machine_uuid_str) {
        const char *p = config->machine_uuid_str;
        size_t out = 0;
        unsigned high = 0;
        int have_high = 0;
        while (*p && out < sizeof(machine_uuid)) {
            unsigned value;
            if (*p >= '0' && *p <= '9') value = (unsigned)(*p - '0');
            else if (*p >= 'a' && *p <= 'f') value = (unsigned)(*p - 'a' + 10);
            else if (*p >= 'A' && *p <= 'F') value = (unsigned)(*p - 'A' + 10);
            else if (*p == '-') { ++p; continue; }
            else {
                (void)config->file_ops->close(handle);
                logger->file_handle = NULL;
                logger->is_open = 0;
                logger->owns_handle = 0;
                return NVTX_STATUS_INVALID_PARAM;
            }
            if (!have_high) {
                high = value;
                have_high = 1;
            } else {
                machine_uuid[out++] = (uint8_t)((high << 4) | value);
                have_high = 0;
            }
            ++p;
        }
        if (out != sizeof(machine_uuid) || have_high || *p != '\0') {
            (void)config->file_ops->close(handle);
            logger->file_handle = NULL;
            logger->is_open = 0;
            logger->owns_handle = 0;
            return NVTX_STATUS_INVALID_PARAM;
        }
    }

    nvtx_default_init_header(&logger->header, log_uuid, machine_uuid);
    nvtx_copy_bytes(logger->header.boot_uuid, boot_uuid, sizeof(boot_uuid));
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

    if (logger->integrity_enabled) {
        logger->header.flags |= NVTX_FLAG_AUTHENTICATED;
        logger->header.auth_algorithm = NVTX_AUTH_ALGORITHM_HMAC_SHA256;
        logger->header.auth_flags = 1;
        nvtx_copy_bytes(logger->header.auth_key_id, logger->integrity_key_id, 16);
    }
    if (nvtx_refresh_header_auth(logger) != 0)
        return NVTX_STATUS_AUTH_REQUIRED;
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

static int nvtx_event_code_bytes_valid(const char code[8]);

enum nvtx_status nvtx_validate_header(
    const struct nvtx_file_header *header,
    uint32_t file_size)
{
    if (!header)
        return NVTX_STATUS_INVALID_PARAM;

    if (memcmp(header->magic, NVTX_FILE_MAGIC, 4) != 0)
        return NVTX_STATUS_CORRUPTED;

    if ((header->format_version_major != 4 &&
         header->format_version_major != NVTX_FORMAT_VERSION_MAJOR) ||
        header->format_version_minor != NVTX_FORMAT_VERSION_MINOR)
        return NVTX_STATUS_VERSION_MISMATCH;

    if (header->header_size != NVTX_FILE_HEADER_SIZE ||
        header->first_chunk_offset != NVTX_FILE_HEADER_SIZE)
        return NVTX_STATUS_CORRUPTED;

    if (header->architecture != NVTX_ARCH_X86_64 ||
        header->endianness != NVTX_ENDIAN_LITTLE ||
        header->record_version != NVTX_RECORD_VERSION ||
        header->reserved_h0 != 0 ||
        (header->flags & (uint16_t)~(header->format_version_major >= 5 ? 0x0003u : 0x0001u)) != 0)
        return NVTX_STATUS_CORRUPTED;
    if (header->format_version_major == 4 &&
        (header->flags & NVTX_FLAG_AUTHENTICATED))
        return NVTX_STATUS_CORRUPTED;
    if (header->format_version_major >= 5 &&
        (header->flags & NVTX_FLAG_AUTHENTICATED) &&
        (header->auth_algorithm != NVTX_AUTH_ALGORITHM_HMAC_SHA256 ||
         header->auth_flags != 1))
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
    if (!footer)
        return NVTX_STATUS_INVALID_PARAM;
    if (file_size < NVTX_FILE_HEADER_SIZE + NVTX_FOOTER_SIZE)
        return NVTX_STATUS_CORRUPTED;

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

    if (offset != 0 &&
        (offset < NVTX_FILE_HEADER_SIZE || (offset % NVTX_RECORD_ALIGN) != 0))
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
        record->reserved0 != 0 || record->reserved1 != 0 || record->flags != 0 ||
        !nvtx_event_code_bytes_valid(record->event_code))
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

static enum nvtx_status nvtx_cursor_verify_chunk_auth(
    NVTX_LOGGER *logger, nvtx_cursor_t *cursor, uint32_t offset,
    const struct nvtx_chunk_header *chunk)
{
    if (!(logger->header.flags & NVTX_FLAG_AUTHENTICATED))
        return NVTX_STATUS_SUCCESS;
    if (!logger->integrity_enabled)
        return NVTX_STATUS_AUTH_REQUIRED;
    if (!nvtx_constant_time_equal(chunk->previous_mac,
                                  cursor->last_chunk_mac, 32))
        return NVTX_STATUS_AUTH_CHAIN_FAILED;

    if (chunk->records_data_size == 0 && chunk->record_count == 0) {
        uint8_t zero_mac[32] = {0};
        return nvtx_constant_time_equal(chunk->chunk_mac, zero_mac, 32) ?
            NVTX_STATUS_SUCCESS : NVTX_STATUS_AUTH_MAC_FAILED;
    }

    struct nvtx_chunk_header mac_header = *chunk;
    mac_header.header_crc32 = 0;
    memset(mac_header.chunk_mac, 0, sizeof(mac_header.chunk_mac));
    HMAC_SHA256_CTX hmac;
    hmac_sha256_init(&hmac, logger->integrity_key,
                     sizeof(logger->integrity_key));
    hmac_sha256_update(&hmac, nvtx_chunk_mac_label,
                       sizeof(nvtx_chunk_mac_label) - 1u);
    hmac_sha256_update(&hmac, (const uint8_t *)&mac_header,
                       sizeof(mac_header));
    nvtx_secure_zero(&mac_header, sizeof(mac_header));

    uint8_t buffer[1024];
    uint32_t remaining = chunk->records_data_size;
    uint32_t data_offset = offset + NVTX_CHUNK_HEADER_SIZE;
    while (remaining > 0) {
        uint32_t amount = remaining < sizeof(buffer) ?
            remaining : (uint32_t)sizeof(buffer);
        if (logger->ops->read(logger->file_handle, data_offset,
                              buffer, amount) != 0) {
            nvtx_secure_zero(&hmac, sizeof(hmac));
            nvtx_secure_zero(buffer, sizeof(buffer));
            return NVTX_STATUS_IO_ERROR;
        }
        hmac_sha256_update(&hmac, buffer, amount);
        data_offset += amount;
        remaining -= amount;
    }
    uint8_t computed[32];
    hmac_sha256_final(&hmac, computed);
    int valid = nvtx_constant_time_equal(computed, chunk->chunk_mac, 32);
    nvtx_secure_zero(computed, sizeof(computed));
    nvtx_secure_zero(buffer, sizeof(buffer));
    if (!valid)
        return NVTX_STATUS_AUTH_MAC_FAILED;
    nvtx_copy_bytes(cursor->last_chunk_mac, chunk->chunk_mac,
           sizeof(cursor->last_chunk_mac));
    return NVTX_STATUS_SUCCESS;
}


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
    memset(cursor->last_chunk_mac, 0, sizeof(cursor->last_chunk_mac));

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
                (chunk_hdr.flags & (uint16_t)~0x0001u) != 0 ||
                chunk_hdr.record_count > chunk_hdr.records_data_size / NVTX_RECORD_MIN_SIZE ||
                chunk_hdr.records_data_size > NVTX_CHUNK_DATA_SIZE ||
                cursor->current_offset > l->file_size ||
                NVTX_CHUNK_HEADER_SIZE + chunk_hdr.records_data_size >
                    l->file_size - cursor->current_offset) {
                if (l->header.flags & NVTX_FLAG_AUTHENTICATED) {
                    cursor->is_valid = 0;
                    return NVTX_STATUS_AUTH_FAILED;
                }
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
                if (l->header.flags & NVTX_FLAG_AUTHENTICATED) {
                    cursor->is_valid = 0;
                    return NVTX_STATUS_AUTH_INTEGRITY_FAILED;
                }
                cursor->current_offset += NVTX_CHUNK_SIZE;
                continue;
            }

            enum nvtx_status auth_status = nvtx_cursor_verify_chunk_auth(
                l, cursor, cursor->current_offset, &chunk_hdr);
            if (auth_status != NVTX_STATUS_SUCCESS) {
                cursor->is_valid = 0;
                return auth_status;
            }

            cursor->record_offset = cursor->current_offset + NVTX_CHUNK_HEADER_SIZE;
            cursor->records_end = cursor->record_offset + chunk_hdr.records_data_size;
        }

        while (cursor->record_offset + NVTX_RECORD_MIN_SIZE <= cursor->records_end &&
               cursor->record_offset + NVTX_RECORD_MIN_SIZE <= l->file_size) {

            uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
            if (l->ops->read(l->file_handle, cursor->record_offset,
                             fixed_buf, NVTX_RECORD_MIN_SIZE) != 0) {
                if (l->header.flags & NVTX_FLAG_AUTHENTICATED) {
                    cursor->is_valid = 0;
                    return NVTX_STATUS_IO_ERROR;
                }
                cursor->record_offset += NVTX_RECORD_MIN_SIZE;
                cursor->record_index++;
                continue;
            }

            if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                nvtx_copy_bytes(&free_size, fixed_buf + 4, sizeof(free_size));
                uint32_t remaining = cursor->records_end - cursor->record_offset;
                if (free_size < NVTX_RECORD_MIN_SIZE ||
                    free_size > remaining ||
                    free_size > UINT32_MAX - (NVTX_RECORD_ALIGN - 1)) {
                    cursor->record_offset = cursor->records_end;
                    continue;
                }
                uint32_t aligned_free = NVTX_ALIGN_RECORD(free_size);
                if (aligned_free > remaining) {
                    cursor->record_offset = cursor->records_end;
                    continue;
                }
                cursor->record_offset += aligned_free;
                cursor->record_index++;
                continue;
            }

            uint16_t on_disk_size = 0;
            nvtx_copy_bytes(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));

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
                if (l->header.flags & NVTX_FLAG_AUTHENTICATED) {
                    cursor->is_valid = 0;
                    return NVTX_STATUS_IO_ERROR;
                }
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

static int nvtx_event_code_bytes_valid(const char code[8])
{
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

static int nvtx_event_code_valid(const char *code)
{
    return code && strlen(code) == 8 &&
           nvtx_event_code_bytes_valid(code);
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
    if (logger->record_count == UINT32_MAX ||
        logger->next_sequence == 0 || logger->next_sequence == UINT32_MAX)
        return NVTX_STATUS_FULL;
    if (!event_code || !component || !source)
        return NVTX_STATUS_INVALID_PARAM;
    if (!nvtx_event_code_valid(event_code))
        return NVTX_STATUS_INVALID_PARAM;
    if (severity > NVTX_SEVERITY_CRITICAL)
        return NVTX_STATUS_INVALID_PARAM;
    if (failure > 1)
        return NVTX_STATUS_INVALID_PARAM;
    if (strlen(component) > 7 || strlen(source) > 15 ||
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

    nvtx_copy_bytes(rec.magic, NVTX_RECORD_MAGIC, 4);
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
        nvtx_copy_bytes(rec.event_code, event_code, copy_len);
    }

    /* String-pool exhaustion must never silently erase event metadata.
     * Roll back all partial interning so a rejected event changes no state. */
    struct nvtx_file_header header_before_intern = logger->header;
    rec.component_idx = nvtx_string_pool_intern(&logger->header, component);
    rec.source_idx = nvtx_string_pool_intern(&logger->header, source);
    rec.task_idx = nvtx_string_pool_intern(&logger->header, task);
    if ((component[0] && rec.component_idx == 0) ||
        (source[0] && rec.source_idx == 0) ||
        (task && task[0] && rec.task_idx == 0)) {
        logger->header = header_before_intern;
        return NVTX_STATUS_FULL;
    }
    rec.reserved1 = 0;

    rec.message_length = 0;
    if (message) {
        size_t msg_len = strlen(message);
        if (msg_len > NVTX_MAX_MESSAGE_LENGTH)
            msg_len = NVTX_MAX_MESSAGE_LENGTH;
        rec.message_length = (uint16_t)msg_len;
        if (msg_len > 0)
            nvtx_copy_bytes(rec.message, message, msg_len);
    }

    if (boot_session_id)
        nvtx_copy_bytes(rec.boot_session_id, boot_session_id, 16);
    else
        nvtx_copy_bytes(rec.boot_session_id, logger->header.boot_uuid, 16);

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
        nvtx_copy_bytes(logger->current_chunk_previous_mac, logger->last_chunk_mac, 32);
        if (logger->header.flags & NVTX_FLAG_AUTHENTICATED)
            nvtx_copy_bytes(logger->current_chunk.previous_mac, logger->last_chunk_mac, 32);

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

    if (nvtx_refresh_header_auth(logger) != 0)
        return NVTX_STATUS_AUTH_REQUIRED;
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
    /* The footer must be durable before the header advertises a clean file. */
    if (!logger->ops->sync ||
        logger->ops->sync(logger->file_handle) != 0)
        return NVTX_STATUS_IO_ERROR;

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
    uint8_t machine_uuid[16];
    uint8_t boot_uuid[16];
    char os_code[16];
    uint32_t registry_version;
    if (!logger || !logger->is_open || !logger->file_handle ||
        !logger->ops->truncate)
        return NVTX_STATUS_INVALID_PARAM;
    nvtx_copy_bytes(machine_uuid, logger->header.machine_uuid, sizeof(machine_uuid));
    nvtx_copy_bytes(boot_uuid, logger->header.boot_uuid, sizeof(boot_uuid));
    nvtx_copy_bytes(os_code, logger->header.os_code, sizeof(os_code));
    registry_version = logger->header.registry_version;
    if (logger->uuid.generate)
        logger->uuid.generate(log_uuid, logger->uuid.context);
    if (nvtx_uuid_is_zero(log_uuid))
        return NVTX_STATUS_ERROR;
    if (logger->ops->truncate(logger->file_handle, 0) != 0)
        return NVTX_STATUS_IO_ERROR;
    memset(&logger->header, 0, sizeof(logger->header));
    nvtx_default_init_header(&logger->header, log_uuid, machine_uuid);
    nvtx_copy_bytes(logger->header.boot_uuid, boot_uuid, sizeof(boot_uuid));
    logger->header.registry_version = registry_version;
    nvtx_copy_bytes(logger->header.os_code, os_code, sizeof(os_code));
    if (logger->timestamp.get_utc_us)
        logger->header.creation_time_utc_us =
            logger->timestamp.get_utc_us(logger->timestamp.context);
    if (logger->integrity_enabled) {
        logger->header.flags |= NVTX_FLAG_AUTHENTICATED;
        logger->header.auth_algorithm = NVTX_AUTH_ALGORITHM_HMAC_SHA256;
        logger->header.auth_flags = 1;
        nvtx_copy_bytes(logger->header.auth_key_id, logger->integrity_key_id, 16);
    }
    if (nvtx_refresh_header_auth(logger) != 0)
        return NVTX_STATUS_AUTH_REQUIRED;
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
    memset(logger->last_chunk_mac, 0, sizeof(logger->last_chunk_mac));
    memset(logger->current_chunk_previous_mac, 0,
           sizeof(logger->current_chunk_previous_mac));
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

    /* Rotation without an archive destination would discard history. Require
     * callers to use nvtx_rotate_backup() instead of silently resetting. */
    return NVTX_STATUS_FULL;
}

/* ================================================================
 *  Log Rotation with Backup
 * ================================================================ */

static void nvtx_format_boot_filename(uint64_t us, const uint8_t file_uuid[16],
                                       char *buf, size_t buf_size)
{
    static const char hex[] = "0123456789abcdef";
    static const char prefix[] = "Boot_";
    static const char suffix[] = ".nvtx";
    size_t pos = 0;

    if (!buf || buf_size == 0) return;
    for (size_t i = 0; i < sizeof(prefix) - 1 && pos + 1 < buf_size; ++i)
        buf[pos++] = prefix[i];

    for (int shift = 60; shift >= 0 && pos + 1 < buf_size; shift -= 4)
        buf[pos++] = hex[(us >> shift) & 0x0fU];
    if (pos + 1 < buf_size) buf[pos++] = '_';

    for (size_t i = 0; i < 16 && pos + 2 < buf_size; ++i) {
        buf[pos++] = hex[file_uuid[i] >> 4];
        buf[pos++] = hex[file_uuid[i] & 0x0fU];
    }

    for (size_t i = 0; i < sizeof(suffix) - 1 && pos + 1 < buf_size; ++i)
        buf[pos++] = suffix[i];
    buf[pos] = '\0';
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
    /* Retention must never silently degrade into unlimited archive growth.
     * The directory API is bounded to 256 entries, so the retained count
     * must be strictly smaller than that bound. */
    if (max_backups &&
        (!logger->ops->list_dir || !logger->ops->delete_file ||
         max_backups >= 256u))
        return NVTX_STATUS_INVALID_PARAM;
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
    nvtx_format_boot_filename(now, logger->header.log_uuid,
                               name, sizeof(name));
    if (nvtx_join_path(path, sizeof(path), backup_dir, name) != 0)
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
        const uint32_t limit = 256;
        char (*names)[256] = (char (*)[256])calloc(limit, 256);
        if (!names)
            return NVTX_STATUS_ERROR;

        /* Re-enumerate while the directory is full: a bounded listing may
         * represent only the oldest 256 files, not the entire archive. */
        for (;;) {
            uint32_t count = 0;
            if (logger->ops->list_dir(backup_dir, ".nvtx", names,
                                      limit, &count) != 0) {
                free(names);
                return NVTX_STATUS_IO_ERROR;
            }
            if (count <= max_backups)
                break;

            for (uint32_t i = 0; i < count; i++) {
                uint32_t oldest = i;
                for (uint32_t j = i + 1; j < count; j++)
                    if (strcmp(names[j], names[oldest]) < 0)
                        oldest = j;
                if (oldest != i) {
                    char tmp[256];
                    nvtx_copy_bytes(tmp, names[i], sizeof(tmp));
                    nvtx_copy_bytes(names[i], names[oldest], sizeof(tmp));
                    nvtx_copy_bytes(names[oldest], tmp, sizeof(tmp));
                }
            }

            uint32_t remove_count = count - max_backups;
            for (uint32_t i = 0; i < remove_count; i++) {
                char old_path[512];
                if (nvtx_join_path(old_path, sizeof(old_path),
                                   backup_dir, names[i]) != 0 ||
                    logger->ops->delete_file(old_path) != 0) {
                    free(names);
                    return NVTX_STATUS_IO_ERROR;
                }
            }
            if (count < limit)
                break;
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
    if (!logger || !logger->is_open || target_size < NVTX_FILE_HEADER_SIZE)
        return NVTX_STATUS_INVALID_PARAM;
    if (logger->file_size <= target_size)
        return NVTX_STATUS_SUCCESS;

    /* Fixed-size 64 KiB chunk extents cannot be reclaimed safely in-place.
     * The old implementation overwrote records with free markers without
     * updating the chunk data CRC and could report success without shrinking.
     * Refuse the operation until transactional rewrite/rename support exists. */
    return NVTX_STATUS_FULL;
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
    if (!logger->is_open || !logger->file_handle)
        return NVTX_STATUS_ERROR;

    if (total_events) *total_events = 0;
    if (valid_events) *valid_events = 0;
    if (corrupted_events) *corrupted_events = 0;

    uint32_t total = 0;
    uint32_t valid = 0;
    uint32_t corrupted = 0;
    int authenticated = (logger->header.flags & NVTX_FLAG_AUTHENTICATED) != 0;
    uint8_t saved_chain[32];
    if (authenticated) {
        nvtx_copy_bytes(saved_chain, logger->last_chunk_mac, sizeof(saved_chain));
        memset(logger->last_chunk_mac, 0, sizeof(logger->last_chunk_mac));
    }

    for (uint32_t chunk_offset = NVTX_FILE_HEADER_SIZE;
         chunk_offset <= logger->file_size &&
         NVTX_CHUNK_SIZE <= logger->file_size - chunk_offset;
         chunk_offset += NVTX_CHUNK_SIZE) {
        struct nvtx_chunk_header chunk_hdr;
        int chunk_status = nvtx_validate_chunk_disk(
            logger, chunk_offset, &chunk_hdr);

        if (authenticated && chunk_status < 0) {
            if (authenticated)
                nvtx_copy_bytes(logger->last_chunk_mac, saved_chain, sizeof(saved_chain));
            switch (chunk_status) {
            case -2: return NVTX_STATUS_AUTH_CHAIN_FAILED;
            case -3: return NVTX_STATUS_AUTH_MAC_FAILED;
            case -4: return NVTX_STATUS_AUTH_INTEGRITY_FAILED;
            default: return NVTX_STATUS_AUTH_FAILED;
            }
        }
        if (authenticated && chunk_status == 0) {
            nvtx_copy_bytes(logger->last_chunk_mac, saved_chain, sizeof(saved_chain));
            return NVTX_STATUS_AUTH_FAILED;
        }
        if (chunk_status == 2)
            continue; /* committed empty terminal extent */
        if (chunk_status != 1) {
            /* Unauthenticated logs retain best-effort corruption accounting. */
            if (logger->ops->read(logger->file_handle, chunk_offset,
                                  &chunk_hdr, sizeof(chunk_hdr)) == 0 &&
                memcmp(chunk_hdr.magic, NVTX_CHUNK_MAGIC, 4) == 0 &&
                chunk_hdr.record_count > 0 &&
                chunk_hdr.record_count <=
                    NVTX_CHUNK_DATA_SIZE / NVTX_RECORD_MIN_SIZE) {
                total += chunk_hdr.record_count;
                corrupted += chunk_hdr.record_count;
            } else {
                total++;
                corrupted++;
            }
            continue;
        }

        uint32_t rec_offset = chunk_offset + NVTX_CHUNK_HEADER_SIZE;
        uint32_t rec_end = rec_offset + chunk_hdr.records_data_size;
        while (rec_offset <= rec_end &&
               NVTX_RECORD_MIN_SIZE <= rec_end - rec_offset) {
            uint8_t fixed_buf[NVTX_RECORD_MIN_SIZE];
            if (logger->ops->read(logger->file_handle, rec_offset,
                                  fixed_buf, sizeof(fixed_buf)) != 0) {
                if (authenticated)
                    nvtx_copy_bytes(logger->last_chunk_mac, saved_chain, sizeof(saved_chain));
                return NVTX_STATUS_IO_ERROR;
            }

            if (memcmp(fixed_buf, NVTX_FREE_RECORD_MAGIC, 4) == 0) {
                uint32_t free_size = 0;
                nvtx_copy_bytes(&free_size, fixed_buf + 4, sizeof(free_size));
                uint32_t remaining = rec_end - rec_offset;
                if (free_size < NVTX_RECORD_MIN_SIZE ||
                    free_size > remaining ||
                    free_size > UINT32_MAX - (NVTX_RECORD_ALIGN - 1)) {
                    total++;
                    corrupted++;
                    break;
                }
                uint32_t aligned_free = NVTX_ALIGN_RECORD(free_size);
                if (aligned_free > remaining) {
                    total++;
                    corrupted++;
                    break;
                }
                rec_offset += aligned_free;
                continue;
            }

            uint16_t on_disk_size = 0;
            nvtx_copy_bytes(&on_disk_size, fixed_buf + 6, sizeof(on_disk_size));
            if (on_disk_size < NVTX_RECORD_MIN_SIZE ||
                on_disk_size > NVTX_RECORD_MAX_SIZE ||
                on_disk_size > rec_end - rec_offset) {
                total++;
                corrupted++;
                rec_offset += NVTX_RECORD_MIN_SIZE;
                continue;
            }

            struct nvtx_record record;
            memset(&record, 0, sizeof(record));
            if (logger->ops->read(logger->file_handle, rec_offset,
                                  &record, on_disk_size) != 0) {
                if (authenticated)
                    nvtx_copy_bytes(logger->last_chunk_mac, saved_chain, sizeof(saved_chain));
                return NVTX_STATUS_IO_ERROR;
            }

            total++;
            if (nvtx_validate_record(&record, rec_offset) == NVTX_STATUS_SUCCESS)
                valid++;
            else
                corrupted++;
            rec_offset += on_disk_size;
        }
    }

    if (authenticated)
        nvtx_copy_bytes(logger->last_chunk_mac, saved_chain, sizeof(saved_chain));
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

const uint8_t *nvtx_get_log_uuid(NVTX_LOGGER *logger)
{
    if (!logger)
        return NULL;
    return logger->header.log_uuid;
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
    if (filter) {
        if ((filter->filter_severity &&
             strcmp(filter->filter_severity, "INFO") != 0 &&
             strcmp(filter->filter_severity, "WARN") != 0 &&
             strcmp(filter->filter_severity, "CRITICAL") != 0) ||
            (filter->filter_event &&
             (strlen(filter->filter_event) == 0 ||
              strlen(filter->filter_event) > 8)) ||
            (filter->start_time && filter->end_time &&
             filter->start_time > filter->end_time) ||
            (filter->after_sequence && filter->before_sequence &&
             filter->after_sequence >= filter->before_sequence))
            return NVTX_STATUS_INVALID_PARAM;
    }

    uint32_t count = 0;
    nvtx_cursor_t cursor;

    enum nvtx_status st = nvtx_cursor_init(logger, &cursor);
    if (st != NVTX_STATUS_SUCCESS)
        return st;

    struct nvtx_record rec;
    while (count < max_results) {
        st = nvtx_cursor_next(&cursor, &rec);
        if (st == NVTX_STATUS_NOT_FOUND)
            break;
        if (st != NVTX_STATUS_SUCCESS) {
            /* Never turn an integrity/I/O failure into a successful partial
             * query. Discard partial results so callers cannot mistake them
             * for a complete authenticated view. */
            if (count != 0)
                memset(results, 0, (size_t)count * sizeof(results[0]));
            if (out_count)
                *out_count = 0;
            return st;
        }

        if (filter) {
            if (filter->after_sequence > 0 &&
                rec.sequence <= filter->after_sequence)
                continue;
            if (filter->before_sequence > 0 &&
                rec.sequence >= filter->before_sequence)
                continue;
            if (filter->failures_only && !rec.failure)
                continue;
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
                size_t event_prefix_length = strlen(filter->filter_event);
                if (event_prefix_length == 0 || event_prefix_length > 8 ||
                    strncmp(rec.event_code, filter->filter_event,
                            event_prefix_length) != 0)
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
