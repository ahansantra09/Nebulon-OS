/*
 * nvtx_service.h - Nebulon Event Logging Service API.
 *
 * Policy/control plane above the NVTX native storage engine. NVTX remains
 * its own format; provider/channel metadata is supplied by registered
 * manifests and resolved at runtime.
 */
#ifndef NVTX_SERVICE_H
#define NVTX_SERVICE_H

#include "nvtx.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#error "NVTX service is a C17 interface"
#endif

#define NVTX_SERVICE_MAX_PROVIDERS 32u
#define NVTX_SERVICE_MAX_CHANNELS  16u
#define NVTX_SERVICE_MAX_EVENTS    256u
#define NVTX_SERVICE_MAX_QUEUE     64u
#define NVTX_SERVICE_MAX_SINKS     16u
#define NVTX_SERVICE_MAX_DELIVERIES 64u
#define NVTX_SERVICE_NAME_MAX      63u
#define NVTX_SERVICE_GUID_LENGTH   36u
#define NVTX_SERVICE_TEMPLATE_MAX  127u

#define NVTX_EVENT_AUDIT            0x0001u
#define NVTX_EVENT_SENSITIVE        0x0002u
#define NVTX_EVENT_NO_FORWARD       0x0004u
#define NVTX_EVENT_CRITICAL         0x0008u
#define NVTX_EVENT_NO_RATE_LIMIT    0x0010u

#define NVTX_CHANNEL_ENABLED        0x0001u
#define NVTX_CHANNEL_AUDIT          0x0002u
#define NVTX_CHANNEL_PROTECTED      0x0004u
#define NVTX_CHANNEL_NO_REMOTE      0x0008u
#define NVTX_CHANNEL_SYNC_ALL       0x0010u

enum nvtx_service_action {
    NVTX_ACTION_WRITE = 1,
    NVTX_ACTION_READ,
    NVTX_ACTION_CLEAR,
    NVTX_ACTION_CONFIGURE,
    NVTX_ACTION_EXPORT,
    NVTX_ACTION_FORWARD,
    NVTX_ACTION_SUBSCRIBE,
    NVTX_ACTION_FLUSH,
    NVTX_ACTION_SHUTDOWN
};

enum nvtx_service_status {
    NVTX_SERVICE_SUCCESS = 0,
    NVTX_SERVICE_INVALID = 100,
    NVTX_SERVICE_DENIED,
    NVTX_SERVICE_NOT_FOUND,
    NVTX_SERVICE_FULL,
    NVTX_SERVICE_DISABLED,
    NVTX_SERVICE_RATE_LIMITED,
    NVTX_SERVICE_STORAGE_ERROR,
    NVTX_SERVICE_POLICY_ERROR,
    NVTX_SERVICE_FORWARD_ERROR,
    NVTX_SERVICE_EXPORT_ERROR,
    NVTX_SERVICE_BUSY,
    NVTX_SERVICE_PENDING,
    NVTX_SERVICE_INTEGRITY_ERROR,
    NVTX_SERVICE_PERSISTED_WARNING,
    NVTX_SERVICE_SHUTTING_DOWN
};

typedef struct nvtx_service NVTX_SERVICE;

typedef int (*nvtx_service_authorize_fn)(
    void *context, uint64_t principal, enum nvtx_service_action action,
    const char *channel_name);
typedef void (*nvtx_service_lock_fn)(void *context);
typedef uint64_t (*nvtx_service_clock_fn)(void *context);
typedef int (*nvtx_service_identity_fn)(void *context, uint64_t principal,
                                       uint32_t *out_pid, uint16_t *out_cpu);
typedef int (*nvtx_service_redact_fn)(
    void *context, uint64_t principal, const char *provider_guid,
    const char *event_code, const char *message);
typedef int (*nvtx_service_forward_fn)(
    void *context, const char *channel_name,
    const char *provider_guid, uint16_t event_id, uint8_t version,
    uint8_t level, uint16_t task, uint8_t opcode, uint64_t keywords,
    const struct nvtx_record_resolved *record);
/* Subscribers are snapshotted into a bounded delivery queue after persistence.
 * Unsubscribe removes future snapshots; already queued callbacks may still run.
 * Keep contexts alive until dispatch is quiesced and the queue is drained. */
typedef void (*nvtx_service_subscriber_fn)(
    void *context, const char *channel_name,
    const char *provider_guid, uint16_t event_id, uint8_t version,
    uint8_t level, uint16_t task, uint8_t opcode, uint64_t keywords,
    const struct nvtx_record_resolved *record);

/* Durable queue backend. load/save exchange an opaque versioned snapshot.
 * save must be atomic and durable before returning success; load must reject
 * tampered/truncated data. The service provides at-least-once replay semantics. */
typedef int (*nvtx_service_queue_load_fn)(
    void *context, void *buffer, size_t capacity, size_t *out_size);
typedef int (*nvtx_service_queue_save_fn)(
    void *context, const void *buffer, size_t size);
typedef int (*nvtx_service_catalog_load_fn)(
    void *context, void *buffer, size_t capacity, size_t *out_size);
typedef int (*nvtx_service_catalog_save_fn)(
    void *context, const void *buffer, size_t size);

typedef struct nvtx_service_config {
    void *context;
    nvtx_service_authorize_fn authorize;
    nvtx_service_redact_fn redact;
    nvtx_service_lock_fn lock;
    nvtx_service_lock_fn unlock;
    nvtx_service_clock_fn now_seconds;
    nvtx_service_identity_fn resolve_identity; /* mandatory; trusted PID/CPU */
    uint32_t queue_capacity;       /* 1..NVTX_SERVICE_MAX_QUEUE */
    uint32_t default_rate_per_minute;
    nvtx_service_queue_load_fn queue_load; /* both callbacks or neither */
    nvtx_service_queue_save_fn queue_save; /* atomic durable snapshot */
    uint8_t require_durable_queue;
    nvtx_service_catalog_load_fn catalog_load; /* both callbacks or neither */
    nvtx_service_catalog_save_fn catalog_save; /* atomic authenticated snapshot */
    uint8_t require_durable_catalog;
} nvtx_service_config;

typedef struct nvtx_provider_manifest {
    const char *guid;              /* stable RFC 4122 textual GUID */
    const char *name;
    uint32_t flags;              /* reserved; must be zero in v1 */
} nvtx_provider_manifest;

typedef struct nvtx_channel_config {
    const char *name;              /* e.g. System, Security, Application, Boot */
    NVTX_LOGGER *logger;           /* already opened authenticated logger */
    const char *archive_directory;
    uint32_t max_archives;
    uint32_t max_file_size;
    uint32_t max_records;
    uint32_t max_age_seconds;
    uint32_t severity_mask;        /* bit NVTX_SEVERITY_* */
    uint32_t flags;                /* NVTX_CHANNEL_ENABLED must be explicit */
} nvtx_channel_config;

typedef struct nvtx_channel_update {
    const char *archive_directory; /* NULL disables archive rotation */
    uint32_t max_archives;
    uint32_t max_file_size;
    uint32_t max_records;
    uint32_t max_age_seconds;
    uint32_t severity_mask;        /* nonzero bitmask of NVTX_SEVERITY_* */
    uint32_t flags;                /* NVTX_CHANNEL_* */
} nvtx_channel_update;

typedef struct nvtx_event_manifest {
    const char *provider_guid;
    const char *channel_name;
    const char *event_code;        /* stable 8-character NVTX code */
    const char *component;         /* four-character NVTX component */
    const char *source;            /* source subsystem, max 15 bytes */
    uint16_t event_id;             /* provider-local stable event ID */
    uint8_t level;                 /* Windows-compatible 0..5 mapping */
    uint16_t task;
    uint8_t opcode;
    uint8_t reserved;
    uint64_t keywords;
    uint32_t error_code;
    uint32_t flags;
    uint32_t rate_per_minute;      /* 0 uses service default; critical can opt out */
    const char *task_name;
    const char *message_template;
    uint8_t version;              /* provider event schema version */
} nvtx_event_manifest;

typedef struct nvtx_service_event {
    uint64_t principal;
    const char *event_code;
    const char *message;
    uint8_t failure;
    uint8_t reserved;
} nvtx_service_event;

typedef enum nvtx_event_value_type {
    NVTX_VALUE_STRING = 1,
    NVTX_VALUE_UNSIGNED,
    NVTX_VALUE_SIGNED,
    NVTX_VALUE_HEX,
    NVTX_VALUE_BOOLEAN
} nvtx_event_value_type;

typedef struct nvtx_event_value {
    nvtx_event_value_type type;
    union {
        const char *string_value;
        uint64_t unsigned_value;
        int64_t signed_value;
        int boolean_value;
    } value;
} nvtx_event_value;

/* Message templates use bounded %1..%16 insertion tokens and %% for a
 * literal percent. Values are typed; arbitrary printf format strings are
 * never interpreted. */
enum nvtx_service_status nvtx_service_emit_values(
    NVTX_SERVICE *service, uint64_t principal, const char *event_code,
    uint8_t failure, const nvtx_event_value *values, uint32_t value_count);

#define NVTX_SERVICE_BOOKMARK_VERSION 1u

/* A bookmark is a resumable cursor bound to one immutable log UUID and
 * channel. It is not an authorization token; every use is re-authorized. */
typedef struct nvtx_service_bookmark {
    uint32_t version;
    uint32_t sequence;
    uint8_t log_uuid[16];
    char channel_name[NVTX_SERVICE_NAME_MAX + 1u];
} nvtx_service_bookmark;

typedef struct nvtx_service_query_filter {
    nvtx_query_filter_t storage;
    const char *provider_guid;
    uint16_t event_id;             /* 0 = any */
    uint8_t minimum_level;         /* 0 = any; otherwise Windows level 1..5 */
    uint8_t maximum_level;         /* 0 = any */
    uint64_t required_keywords;    /* all requested bits must be present */
    uint64_t excluded_keywords;    /* any matching bit excludes the event */
    uint32_t process_id;
    uint32_t error_code;
    uint16_t cpu_id;
    uint8_t use_process_id;
    uint8_t use_error_code;
    uint8_t use_cpu_id;
} nvtx_service_query_filter;

typedef struct nvtx_provider_info {
    char guid[NVTX_SERVICE_GUID_LENGTH + 1u];
    char name[NVTX_SERVICE_NAME_MAX + 1u];
    uint32_t flags;
} nvtx_provider_info;

typedef struct nvtx_channel_info {
    char name[NVTX_SERVICE_NAME_MAX + 1u];
    uint32_t flags;
    uint32_t severity_mask;
    uint32_t max_archives;
    uint32_t max_file_size;
    uint32_t max_records;
    uint32_t max_age_seconds;
} nvtx_channel_info;

typedef struct nvtx_event_info {
    char provider_guid[NVTX_SERVICE_GUID_LENGTH + 1u];
    char channel_name[NVTX_SERVICE_NAME_MAX + 1u];
    char event_code[9];
    char component[8];
    char source[16];
    char task_name[16];
    char message_template[NVTX_SERVICE_TEMPLATE_MAX + 1u];
    uint16_t event_id;
    uint16_t task;
    uint8_t version;
    uint8_t level;
    uint8_t opcode;
    uint64_t keywords;
    uint32_t error_code;
    uint32_t flags;
    uint32_t rate_per_minute;
} nvtx_event_info;

typedef struct nvtx_service_stats {
    uint64_t accepted;
    uint64_t persisted;
    uint64_t denied;
    uint64_t rate_limited;
    uint64_t queue_dropped;
    uint64_t storage_failures;
    uint64_t forwarded;
    uint64_t forwarding_failures;
    uint64_t subscriber_dropped;
    uint64_t exported;
    uint64_t export_failures;
    uint32_t queued;
    uint32_t providers;
    uint32_t channels;
    uint32_t events;
} nvtx_service_stats;

enum nvtx_service_status nvtx_service_create(
    NVTX_SERVICE **out_service, const nvtx_service_config *config);
void nvtx_service_destroy(NVTX_SERVICE *service);
/* max_events=0 drains all; a bounded drain returns PENDING if items remain. */
enum nvtx_service_status nvtx_service_shutdown(
    NVTX_SERVICE *service, uint64_t principal,
    uint32_t max_events, uint32_t *out_persisted);

enum nvtx_service_status nvtx_service_register_provider(
    NVTX_SERVICE *service, uint64_t principal,
    const nvtx_provider_manifest *manifest);
enum nvtx_service_status nvtx_service_register_channel(
    NVTX_SERVICE *service, uint64_t principal,
    const nvtx_channel_config *config);
enum nvtx_service_status nvtx_service_register_event(
    NVTX_SERVICE *service, uint64_t principal,
    const nvtx_event_manifest *manifest);

enum nvtx_service_status nvtx_service_emit(
    NVTX_SERVICE *service, const nvtx_service_event *event);
/* Kernel worker entry point; user-mode callers must use authorized flush. */
enum nvtx_service_status nvtx_service_drain(
    NVTX_SERVICE *service, uint32_t max_events, uint32_t *out_persisted);

enum nvtx_service_status nvtx_service_bookmark_create(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    uint32_t sequence, nvtx_service_bookmark *out_bookmark);
enum nvtx_service_status nvtx_service_query_bookmark(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    const nvtx_service_bookmark *bookmark,
    const nvtx_service_query_filter *filter,
    struct nvtx_record_resolved *results, uint32_t capacity,
    uint32_t *out_count);

enum nvtx_service_status nvtx_service_query(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    const nvtx_query_filter_t *filter, struct nvtx_record_resolved *results,
    uint32_t capacity, uint32_t *out_count);
enum nvtx_service_status nvtx_service_query_ex(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    const nvtx_service_query_filter *filter,
    struct nvtx_record_resolved *results, uint32_t capacity,
    uint32_t *out_count);
enum nvtx_service_status nvtx_service_flush(
    NVTX_SERVICE *service, uint64_t principal,
    uint32_t max_events, uint32_t *out_persisted);
enum nvtx_service_status nvtx_service_get_channel_stats(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    uint32_t *total_events, uint32_t *valid_events,
    uint32_t *corrupted_events);
enum nvtx_service_status nvtx_service_clear(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name);
enum nvtx_service_status nvtx_service_update_channel(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    const nvtx_channel_update *update);
enum nvtx_service_status nvtx_service_set_channel_enabled(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    int enabled);

enum nvtx_service_status nvtx_service_subscribe(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    nvtx_service_subscriber_fn callback, void *context,
    uint32_t *out_subscription);
enum nvtx_service_status nvtx_service_unsubscribe(
    NVTX_SERVICE *service, uint64_t principal, uint32_t subscription);
/* Dedicated worker dispatches queued callbacks outside the persistence path.
 * max_deliveries=0 drains all currently queued notifications. */
enum nvtx_service_status nvtx_service_dispatch_subscribers(
    NVTX_SERVICE *service, uint32_t max_deliveries, uint32_t *out_dispatched);

enum nvtx_service_status nvtx_service_forward_pending(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    uint32_t after_sequence, uint32_t max_records,
    nvtx_service_forward_fn callback, void *context,
    uint32_t *out_last_sequence, uint32_t *out_forwarded);

enum nvtx_service_status nvtx_service_export_records(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    uint32_t after_sequence, uint32_t max_records,
    nvtx_service_forward_fn callback, void *context,
    uint32_t *out_last_sequence, uint32_t *out_exported);

enum nvtx_service_status nvtx_service_list_providers(
    NVTX_SERVICE *service, uint64_t principal,
    nvtx_provider_info *results, uint32_t capacity, uint32_t *out_count);
enum nvtx_service_status nvtx_service_list_channels(
    NVTX_SERVICE *service, uint64_t principal,
    nvtx_channel_info *results, uint32_t capacity, uint32_t *out_count);
enum nvtx_service_status nvtx_service_list_events(
    NVTX_SERVICE *service, uint64_t principal, const char *channel_name,
    nvtx_event_info *results, uint32_t capacity, uint32_t *out_count);

enum nvtx_service_status nvtx_service_get_stats(
    NVTX_SERVICE *service, uint64_t principal,
    nvtx_service_stats *out_stats);

#endif
