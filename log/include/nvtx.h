/**
 * nvtx.h - NVTX public API (v5)
 *
 * Platform-agnostic static library for writing, reading, and rotating
 * NVTX binary event logs. Callers provide timestamps and file I/O;
 * the library handles serialization, checksums, rotation, and validation.
 */

#ifndef NVTX_H
#define NVTX_H

#include "nvtx_format.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* ================================================================
 *  Status Codes
 * ================================================================ */

enum nvtx_status {
    NVTX_STATUS_SUCCESS         = 0,
    NVTX_STATUS_ERROR           = 1,
    NVTX_STATUS_INVALID_PARAM   = 2,
    NVTX_STATUS_IO_ERROR        = 3,
    NVTX_STATUS_CORRUPTED       = 4,
    NVTX_STATUS_FULL            = 5,
    NVTX_STATUS_NOT_FOUND       = 6,
    NVTX_STATUS_VERSION_MISMATCH= 7,
    NVTX_STATUS_AUTH_REQUIRED   = 8,
    NVTX_STATUS_AUTH_FAILED     = 9,
    NVTX_STATUS_AUTH_CHAIN_FAILED = 10,
    NVTX_STATUS_AUTH_MAC_FAILED = 11,
    NVTX_STATUS_AUTH_INTEGRITY_FAILED = 12,
};

/* ================================================================
 *  Logger Context (opaque to callers)
 * ================================================================ */

typedef struct nvtx_logger NVTX_LOGGER;

/* ================================================================
 *  Timestamp Provider
 * ================================================================ */

typedef uint64_t (*nvtx_timestamp_fn)(void *context);

typedef struct nvtx_timestamp_provider {
    nvtx_timestamp_fn get_utc_us;
    void              *context;
} nvtx_timestamp_provider;

/* ================================================================
 *  File I/O Callbacks (provided by caller)
 * ================================================================ */

typedef struct nvtx_file_ops {
    int   (*open)(const char *path, void **handle);
    int   (*read)(void *handle, uint32_t offset, void *buf, uint32_t size);
    int   (*write)(void *handle, uint32_t offset, const void *buf, uint32_t size);
    int   (*truncate)(void *handle, uint32_t new_size);
    int   (*sync)(void *handle);
    int   (*close)(void *handle);
    int   (*get_size)(void *handle, uint32_t *out_size);
    /* Optional directory operations (for rotate_backup) */
    int   (*list_dir)(const char *dir_path, const char *ext,
                      char names[][256], uint32_t max_names, uint32_t *out_count);
    int   (*delete_file)(const char *path);
} nvtx_file_ops;

/* ================================================================
 *  UUID Provider
 * ================================================================ */

typedef void (*nvtx_uuid_fn)(uint8_t out_uuid[16], void *context);

typedef struct nvtx_uuid_provider {
    nvtx_uuid_fn generate;
    void         *context;
} nvtx_uuid_provider;

/* ================================================================
 *  Builder Configuration
 * ================================================================ */

typedef struct nvtx_builder_config {
    const char                *output_path;
    const nvtx_file_ops       *file_ops;
    nvtx_timestamp_provider   timestamp;
    nvtx_uuid_provider        uuid;
    const char                *machine_uuid_str;
    uint32_t                  registry_version;
    const char                *os_code;          /* e.g. "NEBBOOT", "NEB1PRO" (NULL = "NEBBOOT") */
} nvtx_builder_config;

/* ================================================================
 *  Extraction Configuration
 * ================================================================ */

typedef struct nvtx_extract_config {
    const char                *input_path;
    const nvtx_file_ops       *file_ops;
    nvtx_timestamp_provider   timestamp;
    nvtx_uuid_provider        uuid;
} nvtx_extract_config;

/* ================================================================
 *  Cursor for reading records
 * ================================================================ */

typedef struct nvtx_cursor {
    NVTX_LOGGER *logger;
    uint32_t    current_offset;
    uint32_t    record_offset;
    uint32_t    records_end;
    uint32_t    record_index;
    uint8_t     is_valid;
    uint8_t     last_chunk_mac[32]; /* authenticated sequential cursor chain */
} nvtx_cursor_t;

/* ================================================================
 *  Text Output Configuration
 * ================================================================ */

typedef struct nvtx_text_config {
    int         verbose;
    int         show_raw;
    int         json_output;
    const char *filter_severity;
    const char *filter_event;
    uint64_t    start_time;
    uint64_t    end_time;
} nvtx_text_config;

/* ================================================================
 *  Rotation Policy
 * ================================================================ */

typedef struct nvtx_rotation_policy {
    uint32_t max_file_size;
    uint32_t max_records;
    uint32_t max_age_seconds;
} nvtx_rotation_policy;

/* ================================================================
 *  Resolved Record (v4 string pool lookup result)
 * ================================================================ */

struct nvtx_record_resolved {
    struct nvtx_record base;           /* the raw record with indices */
    char component[8];                 /* resolved from string pool */
    char source[16];                   /* resolved from string pool */
    char task[16];                     /* resolved from string pool */
};

/* ================================================================
 *  Initialization / Finalization
 * ================================================================ */

enum nvtx_status nvtx_init(
    NVTX_LOGGER **out_logger,
    const nvtx_file_ops *ops,
    nvtx_timestamp_provider timestamp,
    nvtx_uuid_provider uuid
);

/* Configure mandatory device-bound log authentication before open/create.
 * The 32-byte key must be obtained from the platform's protected key provider. */
enum nvtx_status nvtx_set_integrity_key(
    NVTX_LOGGER *logger,
    const uint8_t key[32]
);

void nvtx_destroy(NVTX_LOGGER *logger);
/* Release a logger after a failed open. nvtx_open closes its file handle
 * on every failure path; this avoids retrying a stale firmware handle. */
void nvtx_discard(NVTX_LOGGER *logger);
/* True only while an open log carries mandatory v5 HMAC authentication. */
int nvtx_is_authenticated(NVTX_LOGGER *logger);
const uint8_t *nvtx_get_integrity_key_id(NVTX_LOGGER *logger);

/* ================================================================
 *  Lifecycle
 * ================================================================ */

enum nvtx_status nvtx_open(
    NVTX_LOGGER *logger,
    const char *path
);

enum nvtx_status nvtx_finalize(NVTX_LOGGER *logger);

/* ================================================================
 *  File Operations
 * ================================================================ */

enum nvtx_status nvtx_create_file(
    NVTX_LOGGER *logger,
    const nvtx_builder_config *config
);

enum nvtx_status nvtx_validate_header(
    const struct nvtx_file_header *header,
    uint32_t file_size
);

enum nvtx_status nvtx_validate_footer(
    const struct nvtx_file_footer *footer,
    uint32_t file_size
);

enum nvtx_status nvtx_validate_record(
    const struct nvtx_record *record,
    uint32_t offset
);

void nvtx_record_unpack_footer(struct nvtx_record *record);

enum nvtx_status nvtx_flush_header(NVTX_LOGGER *logger);
enum nvtx_status nvtx_flush_footer(NVTX_LOGGER *logger);

/* ================================================================
 *  Record Operations
 * ================================================================ */

enum nvtx_status nvtx_cursor_init(NVTX_LOGGER *logger, nvtx_cursor_t *cursor);
enum nvtx_status nvtx_cursor_next(nvtx_cursor_t *cursor, struct nvtx_record *record);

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
    const char  *message
);

/* ================================================================
 *  Record Resolve (v4 string pool)
 * ================================================================ */

void nvtx_record_resolve(
    const struct nvtx_file_header *header,
    const struct nvtx_record *record,
    struct nvtx_record_resolved *out
);

/* ================================================================
 *  Rotation / Maintenance
 * ================================================================ */

enum nvtx_status nvtx_rotate(
    NVTX_LOGGER *logger,
    const nvtx_rotation_policy *policy
);

enum nvtx_status nvtx_rotate_backup(
    NVTX_LOGGER *logger,
    const char *backup_dir,
    uint32_t max_backups,
    const nvtx_rotation_policy *policy
);

enum nvtx_status nvtx_compact(
    NVTX_LOGGER *logger,
    uint32_t target_size
);

enum nvtx_status nvtx_reset(
    NVTX_LOGGER *logger
);

/* ================================================================
 *  Statistics
 * ================================================================ */

enum nvtx_status nvtx_get_stats(
    NVTX_LOGGER *logger,
    uint32_t *total_events,
    uint32_t *valid_events,
    uint32_t *corrupted_events
);

/* ================================================================
 *  Accessors
 * ================================================================ */

uint32_t       nvtx_get_sequence(NVTX_LOGGER *logger);
const uint8_t *nvtx_get_boot_session_id(NVTX_LOGGER *logger);
const uint8_t *nvtx_get_log_uuid(NVTX_LOGGER *logger);
const char    *nvtx_get_os_code(NVTX_LOGGER *logger);

/* ================================================================
 *  Utility Functions
 * ================================================================ */

#define NVTX_LOG(log, code, sev, fail, err, comp, src, task, pid, cpu, msg) \
    nvtx_write_event((log), (code), (sev), (fail), (err), \
                     (comp), (src), (task), (pid), (cpu), NULL, (msg))

uint32_t nvtx_crc32_init(void);
uint32_t nvtx_crc32_update(uint32_t crc, const void *data, size_t size);
uint32_t nvtx_crc32_finalize(uint32_t crc);

void nvtx_uuid_to_string(const uint8_t uuid[16], char *out, size_t out_size);

enum nvtx_severity nvtx_parse_severity(const char *str);
const char *nvtx_severity_string(enum nvtx_severity severity);

uint32_t nvtx_field_checksum(const void *data, size_t size);


/* ================================================================
 *  Event Filtering / Query
 * ================================================================ */

typedef struct nvtx_query_filter {
    const char *filter_severity;   /* "INFO", "WARN", "CRITICAL" or NULL */
    const char *filter_event;      /* event code prefix or NULL */
    const char *filter_component;  /* component name or NULL */
    uint64_t    start_time;        /* 0 = no lower bound */
    uint64_t    end_time;          /* 0 = no upper bound */
    uint32_t    max_results;       /* 0 = unlimited */
    uint32_t    after_sequence;    /* exclusive lower sequence bound; 0 = none */
    uint32_t    before_sequence;   /* exclusive upper sequence bound; 0 = none */
    uint8_t     failures_only;     /* nonzero returns only failure records */
} nvtx_query_filter_t;

enum nvtx_status nvtx_query_events(
    NVTX_LOGGER *logger,
    const nvtx_query_filter_t *filter,
    struct nvtx_record_resolved *results,
    uint32_t max_results,
    uint32_t *out_count
);

#endif /* NVTX_H */
