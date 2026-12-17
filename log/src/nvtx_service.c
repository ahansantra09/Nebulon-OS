/*
 * nvtx_service.c - provider/channel policy, bounded ingestion and delivery.
 *
 * This layer deliberately does not alter the NVTX on-disk format. It adds
 * the OS event-service semantics around the native NVTX writer.
 */
#include "nvtx_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SERVICE_NAME_BYTES 64u
#define SERVICE_PATH_BYTES 256u
#define SERVICE_TASK_BYTES 16u
#define SERVICE_SOURCE_BYTES 16u
#define SERVICE_MESSAGE_BYTES (NVTX_MAX_MESSAGE_LENGTH + 1u)
#define SERVICE_RATE_WINDOW_SECONDS 60u

#define SERVICE_QUEUE_IMAGE_MAGIC UINT32_C(0x4E565157)
#define SERVICE_QUEUE_IMAGE_VERSION 1u

static int copy_string(char *dst, size_t capacity, const char *src);
static int copy_guid(char *dst, const char *src);
static int valid_event_code(const char *code);
static int valid_guid(const char *guid);
static int valid_component(const char *component);
static int guid_equal(const char *a, const char *b);
static struct service_provider *find_provider(NVTX_SERVICE *s, const char *guid);


struct service_provider {
    char guid[37];
    char name[SERVICE_NAME_BYTES];
    uint32_t flags;
    uint8_t used;
};

struct service_channel {
    char name[SERVICE_NAME_BYTES];
    char archive_directory[SERVICE_PATH_BYTES];
    NVTX_LOGGER *logger;
    nvtx_rotation_policy rotation;
    uint32_t max_archives;
    uint32_t severity_mask;
    uint32_t flags;
    uint8_t clearing;
    uint8_t used;
};

struct service_event_definition {
    char provider_guid[37];
    char channel_name[SERVICE_NAME_BYTES];
    char event_code[9];
    char component[8];
    char source[SERVICE_SOURCE_BYTES];
    char task_name[SERVICE_TASK_BYTES];
    char message_template[NVTX_SERVICE_TEMPLATE_MAX + 1u];
    uint16_t event_id;
    uint8_t level;
    uint16_t task;
    uint8_t opcode;
    uint8_t version;
    uint64_t keywords;
    uint32_t error_code;
    uint32_t flags;
    uint32_t rate_per_minute;
    uint64_t rate_window;
    uint32_t rate_count;
    uint8_t used;
};

struct service_queue_item {
    uint64_t ticket;
    uint64_t principal;
    char provider_guid[37];
    char channel_name[SERVICE_NAME_BYTES];
    char event_code[9];
    char component[8];
    char source[SERVICE_SOURCE_BYTES];
    char task[SERVICE_TASK_BYTES];
    char message[SERVICE_MESSAGE_BYTES];
    uint32_t pid;
    uint16_t cpu_id;
    uint8_t failure;
    uint8_t level;
    uint8_t priority;
};

struct service_queue_image {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint64_t next_ticket;
    struct service_queue_item items[NVTX_SERVICE_MAX_QUEUE];
};

struct service_channel_policy {
    char name[SERVICE_NAME_BYTES];
    char archive_directory[SERVICE_PATH_BYTES];
    uint32_t max_archives;
    uint32_t max_file_size;
    uint32_t max_records;
    uint32_t max_age_seconds;
    uint32_t severity_mask;
    uint32_t flags;
    uint8_t used;
};

struct service_catalog_image {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    struct service_provider providers[NVTX_SERVICE_MAX_PROVIDERS];
    struct service_event_definition events[NVTX_SERVICE_MAX_EVENTS];
    struct service_channel_policy channels[NVTX_SERVICE_MAX_CHANNELS];
};

struct service_delivery {
    nvtx_service_subscriber_fn callback;
    void *context;
    char channel_name[SERVICE_NAME_BYTES];
    char provider_guid[37];
    uint16_t event_id;
    uint8_t version;
    uint8_t level;
    uint16_t task;
    uint8_t opcode;
    uint64_t keywords;
    struct nvtx_record_resolved record;
    uint8_t used;
};

struct service_sink {
    uint32_t id;
    uint64_t principal;
    char channel_name[SERVICE_NAME_BYTES];
    nvtx_service_subscriber_fn callback;
    void *context;
    uint8_t used;
};

struct nvtx_service {
    nvtx_service_config config;
    struct service_provider providers[NVTX_SERVICE_MAX_PROVIDERS];
    struct service_channel channels[NVTX_SERVICE_MAX_CHANNELS];
    struct service_event_definition events[NVTX_SERVICE_MAX_EVENTS];
    struct service_channel_policy pending_channels[NVTX_SERVICE_MAX_CHANNELS];
    struct service_queue_item queue[NVTX_SERVICE_MAX_QUEUE];
    struct service_sink sinks[NVTX_SERVICE_MAX_SINKS];
    struct service_delivery deliveries[NVTX_SERVICE_MAX_DELIVERIES];
    uint32_t delivery_count;
    uint32_t queue_capacity;
    uint32_t queue_count;
    uint32_t next_sink_id;
    uint64_t next_ticket;
    uint8_t draining;
    uint8_t dispatching;
    uint8_t stopping;
    nvtx_service_stats stats;
};

#define SERVICE_CATALOG_IMAGE_MAGIC UINT32_C(0x4E564341)
#define SERVICE_CATALOG_IMAGE_VERSION 2u

static int service_catalog_save_locked(NVTX_SERVICE *s)
{
    if (!s->config.catalog_save)
        return s->config.require_durable_catalog ? -1 : 0;
    struct service_catalog_image *image =
        (struct service_catalog_image *)calloc(1, sizeof(*image));
    if (!image)
        return -1;
    image->magic = SERVICE_CATALOG_IMAGE_MAGIC;
    image->version = SERVICE_CATALOG_IMAGE_VERSION;
    image->size = (uint32_t)sizeof(*image);
    memcpy(image->providers, s->providers, sizeof(image->providers));
    memcpy(image->events, s->events, sizeof(image->events));
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i) {
        const struct service_channel *ch = &s->channels[i];
        struct service_channel_policy *policy = &image->channels[i];
        if (ch->used) {
            (void)copy_string(policy->name, sizeof(policy->name), ch->name);
            (void)copy_string(policy->archive_directory,
                              sizeof(policy->archive_directory),
                              ch->archive_directory);
            policy->max_archives = ch->max_archives;
            policy->max_file_size = ch->rotation.max_file_size;
            policy->max_records = ch->rotation.max_records;
            policy->max_age_seconds = ch->rotation.max_age_seconds;
            policy->severity_mask = ch->severity_mask;
            policy->flags = ch->flags;
            policy->used = 1;
        } else if (s->pending_channels[i].used) {
            *policy = s->pending_channels[i];
        }
    }
    int result = s->config.catalog_save(s->config.context, image, sizeof(*image));
    memset(image, 0, sizeof(*image));
    free(image);
    return result == 1 ? 0 : -1;
}

static int service_catalog_load(NVTX_SERVICE *s)
{
    if (!s->config.catalog_load)
        return s->config.require_durable_catalog ? -1 : 0;
    struct service_catalog_image *image =
        (struct service_catalog_image *)calloc(1, sizeof(*image));
    size_t size = 0;
    if (!image)
        return -1;
    int result = s->config.catalog_load(s->config.context, image,
                                        sizeof(*image), &size);
    if (result == 0) {
        free(image);
        return 0;
    }
    if (result != 1 || size != sizeof(*image) ||
        image->magic != SERVICE_CATALOG_IMAGE_MAGIC ||
        image->version != SERVICE_CATALOG_IMAGE_VERSION ||
        image->size != sizeof(*image)) {
        memset(image, 0, sizeof(*image));
        free(image);
        return -1;
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_PROVIDERS; ++i) {
        struct service_provider *p = &image->providers[i];
        if (!p->used)
            continue;
        if (p->used != 1 || !memchr(p->guid, '\0', sizeof(p->guid)) ||
            !valid_guid(p->guid) || !memchr(p->name, '\0', sizeof(p->name)) ||
            p->name[0] == '\0' || strlen(p->name) > NVTX_SERVICE_NAME_MAX ||
            p->flags != 0) {
            memset(image, 0, sizeof(*image));
            free(image);
            return -1;
        }
        for (uint32_t j = i + 1u; j < NVTX_SERVICE_MAX_PROVIDERS; ++j)
            if (image->providers[j].used &&
                guid_equal(p->guid, image->providers[j].guid)) {
                memset(image, 0, sizeof(*image));
                free(image);
                return -1;
            }
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i) {
        struct service_event_definition *e = &image->events[i];
        if (!e->used)
            continue;
        if (e->used != 1 || !memchr(e->provider_guid, '\0', sizeof(e->provider_guid)) ||
            !valid_guid(e->provider_guid) ||
            !memchr(e->channel_name, '\0', sizeof(e->channel_name)) ||
            e->channel_name[0] == '\0' ||
            !memchr(e->event_code, '\0', sizeof(e->event_code)) ||
            !valid_event_code(e->event_code) ||
            !memchr(e->component, '\0', sizeof(e->component)) ||
            !valid_component(e->component) ||
            !memchr(e->source, '\0', sizeof(e->source)) ||
            !memchr(e->task_name, '\0', sizeof(e->task_name)) ||
            !memchr(e->message_template, '\0', sizeof(e->message_template)) ||
            e->level > 5 ||
            (e->flags & ~(NVTX_EVENT_AUDIT | NVTX_EVENT_SENSITIVE |
              NVTX_EVENT_NO_FORWARD | NVTX_EVENT_CRITICAL |
              NVTX_EVENT_NO_RATE_LIMIT)) != 0) {
            memset(image, 0, sizeof(*image));
            free(image);
            return -1;
        }
        e->rate_window = 0;
        e->rate_count = 0;
        for (uint32_t j = i + 1u; j < NVTX_SERVICE_MAX_EVENTS; ++j)
            if (image->events[j].used &&
                (strcmp(e->event_code, image->events[j].event_code) == 0 ||
                 (e->event_id == image->events[j].event_id &&
                  guid_equal(e->provider_guid,
                             image->events[j].provider_guid)))) {
                memset(image, 0, sizeof(*image));
                free(image);
                return -1;
            }
        if (!find_provider(s, e->provider_guid)) {
            int found = 0;
            for (uint32_t j = 0; j < NVTX_SERVICE_MAX_PROVIDERS; ++j)
                if (image->providers[j].used &&
                    guid_equal(image->providers[j].guid, e->provider_guid))
                    found = 1;
            if (!found) {
                memset(image, 0, sizeof(*image));
                free(image);
                return -1;
            }
        }
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i) {
        struct service_channel_policy *policy = &image->channels[i];
        if (!policy->used)
            continue;
        if (policy->used != 1 ||
            !memchr(policy->name, '\0', sizeof(policy->name)) ||
            policy->name[0] == '\0' ||
            strlen(policy->name) > NVTX_SERVICE_NAME_MAX ||
            !memchr(policy->archive_directory, '\0',
                    sizeof(policy->archive_directory)) ||
            (policy->max_archives >= 256u && policy->max_archives != 0) ||
            policy->max_file_size > NVTX_MAX_FILE_SIZE ||
            policy->severity_mask == 0 ||
            (policy->severity_mask & ~0x7u) != 0 ||
            (policy->flags & ~(NVTX_CHANNEL_ENABLED | NVTX_CHANNEL_AUDIT |
              NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_NO_REMOTE |
              NVTX_CHANNEL_SYNC_ALL)) != 0 ||
            ((policy->max_file_size || policy->max_records ||
              policy->max_age_seconds) && policy->archive_directory[0] == '\0')) {
            memset(image, 0, sizeof(*image));
            free(image);
            return -1;
        }
        for (uint32_t j = i + 1u; j < NVTX_SERVICE_MAX_CHANNELS; ++j)
            if (image->channels[j].used &&
                strcmp(policy->name, image->channels[j].name) == 0) {
                memset(image, 0, sizeof(*image));
                free(image);
                return -1;
            }
        if (strcmp(policy->name, "Security") == 0 &&
            ((policy->flags & (NVTX_CHANNEL_ENABLED | NVTX_CHANNEL_AUDIT |
              NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_SYNC_ALL)) !=
             (NVTX_CHANNEL_ENABLED | NVTX_CHANNEL_AUDIT |
              NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_SYNC_ALL))) {
            memset(image, 0, sizeof(*image));
            free(image);
            return -1;
        }
    }
    memcpy(s->providers, image->providers, sizeof(s->providers));
    memcpy(s->events, image->events, sizeof(s->events));
    memcpy(s->pending_channels, image->channels, sizeof(s->pending_channels));
    memset(image, 0, sizeof(*image));
    free(image);
    return 0;
}

static int service_queue_save_locked(NVTX_SERVICE *s)
{
    if (!s->config.queue_save)
        return s->config.require_durable_queue ? -1 : 0;
    struct service_queue_image *image =
        (struct service_queue_image *)calloc(1, sizeof(*image));
    if (!image)
        return -1;
    image->magic = SERVICE_QUEUE_IMAGE_MAGIC;
    image->version = SERVICE_QUEUE_IMAGE_VERSION;
    image->size = (uint32_t)sizeof(*image);
    image->count = s->queue_count;
    image->next_ticket = s->next_ticket;
    if (image->count > NVTX_SERVICE_MAX_QUEUE) {
        free(image);
        return -1;
    }
    memcpy(image->items, s->queue,
           (size_t)image->count * sizeof(image->items[0]));
    int result = s->config.queue_save(s->config.context, image, sizeof(*image));
    memset(image, 0, sizeof(*image));
    free(image);
    return result == 1 ? 0 : -1;
}

static int service_queue_load(NVTX_SERVICE *s)
{
    if (!s->config.queue_load)
        return s->config.require_durable_queue ? -1 : 0;
    struct service_queue_image *image =
        (struct service_queue_image *)calloc(1, sizeof(*image));
    size_t size = 0;
    if (!image)
        return -1;
    int result = s->config.queue_load(s->config.context, image,
                                      sizeof(*image), &size);
    if (result == 0) {
        free(image);
        return 0; /* first boot: no queue snapshot */
    }
    if (result != 1 || size != sizeof(*image) ||
        image->magic != SERVICE_QUEUE_IMAGE_MAGIC ||
        image->version != SERVICE_QUEUE_IMAGE_VERSION ||
        image->size != sizeof(*image) ||
        image->count > s->queue_capacity || image->count > NVTX_SERVICE_MAX_QUEUE ||
        image->next_ticket == 0) {
        memset(image, 0, sizeof(*image));
        free(image);
        return -1;
    }
    for (uint32_t i = 0; i < image->count; ++i) {
        const struct service_queue_item *item = &image->items[i];
        if (item->ticket == 0 ||
            !memchr(item->provider_guid, '\0', sizeof(item->provider_guid)) ||
            !valid_guid(item->provider_guid) ||
            !memchr(item->channel_name, '\0', sizeof(item->channel_name)) ||
            !memchr(item->event_code, '\0', sizeof(item->event_code)) ||
            !valid_event_code(item->event_code) ||
            !memchr(item->component, '\0', sizeof(item->component)) ||
            !memchr(item->source, '\0', sizeof(item->source)) ||
            !memchr(item->task, '\0', sizeof(item->task)) ||
            !memchr(item->message, '\0', sizeof(item->message)) ||
            item->failure > 1 || item->priority > 1) {
            memset(image, 0, sizeof(*image));
            free(image);
            return -1;
        }
    }
    memcpy(s->queue, image->items,
           (size_t)image->count * sizeof(s->queue[0]));
    s->queue_count = image->count;
    s->next_ticket = image->next_ticket;
    memset(image, 0, sizeof(*image));
    free(image);
    return 0;
}

static void service_lock(NVTX_SERVICE *s)
{
    if (s->config.lock)
        s->config.lock(s->config.context);
}

static void service_unlock(NVTX_SERVICE *s)
{
    if (s->config.unlock)
        s->config.unlock(s->config.context);
}

static int copy_string(char *dst, size_t capacity, const char *src)
{
    size_t n;
    if (!dst || capacity == 0 || !src)
        return -1;
    n = strlen(src);
    if (n >= capacity)
        return -1;
    memcpy(dst, src, n + 1u);
    return 0;
}

static int copy_guid(char *dst, const char *src)
{
    if (!valid_guid(src))
        return -1;
    return copy_string(dst, 37u, src);
}

static int valid_guid(const char *guid)
{
    static const unsigned dash_positions[] = {8, 13, 18, 23};
    if (!guid || strlen(guid) != 36)
        return 0;
    for (unsigned i = 0; i < 36; ++i) {
        int dash = 0;
        for (unsigned j = 0; j < 4; ++j)
            if (i == dash_positions[j])
                dash = 1;
        if (dash) {
            if (guid[i] != '-')
                return 0;
        } else if (!((guid[i] >= '0' && guid[i] <= '9') ||
                     (guid[i] >= 'a' && guid[i] <= 'f') ||
                     (guid[i] >= 'A' && guid[i] <= 'F'))) {
            return 0;
        }
    }
    return 1;
}

static int valid_component(const char *component)
{
    if (!component || strlen(component) != 4)
        return 0;
    for (unsigned i = 0; i < 3; ++i)
        if (component[i] < 'A' || component[i] > 'Z')
            return 0;
    return (component[3] >= 'A' && component[3] <= 'Z') ||
           component[3] == '_';
}

static int valid_event_code(const char *code)
{
    if (!code || strlen(code) != 8)
        return 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned char c = (unsigned char)code[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_'))
            return 0;
    }
    for (unsigned i = 4; i < 8; ++i)
        if (!((code[i] >= '0' && code[i] <= '9') ||
              (code[i] >= 'A' && code[i] <= 'F')))
            return 0;
    return 1;
}

static int guid_equal(const char *a, const char *b)
{
    if (!a || !b || strlen(a) != 36 || strlen(b) != 36)
        return 0;
    for (size_t i = 0; i < 36; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'F')
            ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'F')
            cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
    }
    return 1;
}

static struct service_provider *find_provider(NVTX_SERVICE *s, const char *guid)
{
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_PROVIDERS; ++i)
        if (s->providers[i].used && guid_equal(s->providers[i].guid, guid))
            return &s->providers[i];
    return NULL;
}

static struct service_channel *find_channel(NVTX_SERVICE *s, const char *name)
{
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i)
        if (s->channels[i].used && strcmp(s->channels[i].name, name) == 0)
            return &s->channels[i];
    return NULL;
}

static struct service_event_definition *find_provider_event_id(
    NVTX_SERVICE *s, const char *guid, uint16_t event_id)
{
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i)
        if (s->events[i].used && s->events[i].event_id == event_id &&
            guid_equal(s->events[i].provider_guid, guid))
            return &s->events[i];
    return NULL;
}

static struct service_event_definition *find_event(NVTX_SERVICE *s,
                                                    const char *code)
{
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i)
        if (s->events[i].used && strcmp(s->events[i].event_code, code) == 0)
            return &s->events[i];
    return NULL;
}

static struct service_event_definition *find_event_record_code(
    NVTX_SERVICE *s, const char code[8])
{
    char terminated[9];
    memcpy(terminated, code, 8);
    terminated[8] = '\0';
    return find_event(s, terminated);
}

static int authorized(NVTX_SERVICE *s, uint64_t principal,
                      enum nvtx_service_action action, const char *channel)
{
    if (!s->config.authorize)
        return 0; /* deny by default: no implicit root/trust bypass */
    return s->config.authorize(s->config.context, principal, action, channel) == 1;
}

static int service_is_integrity_error(enum nvtx_status status)
{
    return status == NVTX_STATUS_AUTH_REQUIRED ||
           status == NVTX_STATUS_AUTH_FAILED ||
           status == NVTX_STATUS_AUTH_CHAIN_FAILED ||
           status == NVTX_STATUS_AUTH_MAC_FAILED ||
           status == NVTX_STATUS_AUTH_INTEGRITY_FAILED;
}

static void service_count_denied(NVTX_SERVICE *s)
{
    service_lock(s);
    ++s->stats.denied;
    service_unlock(s);
}

static void refresh_stats_locked(NVTX_SERVICE *s)
{
    s->stats.queued = s->queue_count;
    s->stats.providers = 0;
    s->stats.channels = 0;
    s->stats.events = 0;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_PROVIDERS; ++i)
        s->stats.providers += s->providers[i].used ? 1u : 0u;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i)
        s->stats.channels += s->channels[i].used ? 1u : 0u;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i)
        s->stats.events += s->events[i].used ? 1u : 0u;
}

static void service_audit(NVTX_SERVICE *s, const char *event_code,
                         const char *message, uint32_t pid)
{
    struct service_event_definition definition;
    struct service_channel channel;
    int found = 0;
    if (!s || !event_code || !message)
        return;
    service_lock(s);
    struct service_event_definition *e = find_event(s, event_code);
    if (e) {
        struct service_channel *ch = find_channel(s, e->channel_name);
        if (ch) {
            definition = *e;
            channel = *ch;
            found = 1;
        }
    }
    service_unlock(s);
    if (!found || !(channel.flags & NVTX_CHANNEL_ENABLED))
        return;
    service_lock(s);
    (void)nvtx_write_event(channel.logger, definition.event_code,
        definition.level == 1 || definition.level == 2 ?
            NVTX_SEVERITY_CRITICAL :
            definition.level == 3 ? NVTX_SEVERITY_WARN : NVTX_SEVERITY_INFO,
        0, definition.error_code, definition.component, definition.source,
        definition.task_name, pid, 0, NULL, message);
    service_unlock(s);
}

static int service_record_needs_redaction(
    NVTX_SERVICE *s, uint64_t principal,
    const struct service_event_definition *definition,
    const struct nvtx_record_resolved *record)
{
    char message[NVTX_MAX_MESSAGE_LENGTH + 1u];
    if (definition->flags & NVTX_EVENT_SENSITIVE)
        return 1;
    if (!s->config.redact)
        return 0;
    size_t length = record->base.message_length;
    if (length > NVTX_MAX_MESSAGE_LENGTH)
        return -1;
    memcpy(message, record->base.message, length);
    message[length] = '\0';
    int policy = s->config.redact(s->config.context, principal,
        definition->provider_guid, definition->event_code, message);
    volatile char *wipe = message;
    for (size_t i = 0; i < sizeof(message); ++i)
        wipe[i] = 0;
    if (policy < 0)
        return -1;
    return policy > 0 ? 1 : 0;
}

static void service_redact_record(struct nvtx_record_resolved *record)
{
    static const char redacted[] = "[REDACTED]";
    memset(record->base.message, 0, sizeof(record->base.message));
    memcpy(record->base.message, redacted, sizeof(redacted) - 1u);
    record->base.message_length = (uint16_t)(sizeof(redacted) - 1u);
}

static void queue_remove_front(NVTX_SERVICE *s)
{
    if (s->queue_count > 1)
        memmove(&s->queue[0], &s->queue[1],
                (size_t)(s->queue_count - 1u) * sizeof(s->queue[0]));
    if (s->queue_count > 0) {
        --s->queue_count;
        memset(&s->queue[s->queue_count], 0, sizeof(s->queue[0]));
    }
}


enum nvtx_service_status nvtx_service_create(
    NVTX_SERVICE **out_service, const nvtx_service_config *config)
{
    NVTX_SERVICE *s;
    if (!out_service || !config || !config->authorize ||
        !config->resolve_identity || !config->lock || !config->unlock ||
        (config->default_rate_per_minute && !config->now_seconds) ||
        ((config->queue_load == NULL) != (config->queue_save == NULL)) ||
        config->require_durable_queue > 1 ||
        (config->require_durable_queue &&
         (!config->queue_load || !config->queue_save)) ||
        ((config->catalog_load == NULL) != (config->catalog_save == NULL)) ||
        config->require_durable_catalog > 1 ||
        (config->require_durable_catalog &&
         (!config->catalog_load || !config->catalog_save)))
        return NVTX_SERVICE_INVALID;
    *out_service = NULL;
    s = (NVTX_SERVICE *)calloc(1, sizeof(*s));
    if (!s)
        return NVTX_SERVICE_FULL;
    s->config = *config;
    s->queue_capacity = config->queue_capacity ?
        config->queue_capacity : NVTX_SERVICE_MAX_QUEUE;
    if (s->queue_capacity > NVTX_SERVICE_MAX_QUEUE) {
        free(s);
        return NVTX_SERVICE_INVALID;
    }
    s->next_sink_id = 1;
    s->next_ticket = 1;
    if (service_catalog_load(s) != 0 || service_queue_load(s) != 0) {
        memset(s, 0, sizeof(*s));
        free(s);
        return NVTX_SERVICE_INTEGRITY_ERROR;
    }
    refresh_stats_locked(s);
    *out_service = s;
    return NVTX_SERVICE_SUCCESS;
}

void nvtx_service_destroy(NVTX_SERVICE *service)
{
    if (!service)
        return;
    /* The caller must quiesce producers, drain workers and detach sinks first. */
    volatile unsigned char *p = (volatile unsigned char *)service;
    size_t n = sizeof(*service);
    while (n--)
        *p++ = 0;
    free(service);
}

enum nvtx_service_status nvtx_service_shutdown(
    NVTX_SERVICE *s, uint64_t principal,
    uint32_t max_events, uint32_t *out_persisted)
{
    if (!s)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_SHUTDOWN, NULL)) {
        service_count_denied(s);
        service_audit(s, "EVLG0001", "Event service shutdown denied by access policy", 0);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    s->stopping = 1;
    service_unlock(s);
    enum nvtx_service_status status =
        nvtx_service_drain(s, max_events, out_persisted);
    if (status != NVTX_SERVICE_SUCCESS)
        return status;
    service_lock(s);
    int pending = s->queue_count != 0;
    service_unlock(s);
    return pending ? NVTX_SERVICE_PENDING : NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_register_provider(
    NVTX_SERVICE *s, uint64_t principal, const nvtx_provider_manifest *m)
{
    if (!s || !m || !valid_guid(m->guid) || !m->name || m->flags != 0 ||
        strlen(m->name) == 0 || strlen(m->name) > NVTX_SERVICE_NAME_MAX)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CONFIGURE, NULL)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    if (find_provider(s, m->guid)) {
        service_unlock(s);
        return NVTX_SERVICE_INVALID;
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_PROVIDERS; ++i) {
        if (!s->providers[i].used) {
            struct service_provider *p = &s->providers[i];
            if (copy_guid(p->guid, m->guid) != 0 ||
                copy_string(p->name, sizeof(p->name), m->name) != 0) {
                service_unlock(s);
                return NVTX_SERVICE_INVALID;
            }
            p->flags = m->flags;
            p->used = 1;
            if (service_catalog_save_locked(s) != 0) {
                memset(p, 0, sizeof(*p));
                service_unlock(s);
                return NVTX_SERVICE_STORAGE_ERROR;
            }
            refresh_stats_locked(s);
            service_unlock(s);
            service_audit(s, "EVLG0009", "Event provider registered", 0);
            return NVTX_SERVICE_SUCCESS;
        }
    }
    service_unlock(s);
    return NVTX_SERVICE_FULL;
}

enum nvtx_service_status nvtx_service_register_channel(
    NVTX_SERVICE *s, uint64_t principal, const nvtx_channel_config *c)
{
    if (!s || !c || !c->name || !c->logger || !nvtx_is_authenticated(c->logger) ||
        strlen(c->name) == 0 || strlen(c->name) > NVTX_SERVICE_NAME_MAX ||
        (c->archive_directory &&
         strlen(c->archive_directory) >= SERVICE_PATH_BYTES) ||
        (c->max_file_size > NVTX_MAX_FILE_SIZE) ||
        (c->max_archives >= 256u && c->max_archives != 0) ||
        ((c->max_file_size || c->max_records || c->max_age_seconds) &&
         (!c->archive_directory || !c->archive_directory[0])) ||
        (c->severity_mask & ~0x7u) != 0 ||
        (c->flags & ~(NVTX_CHANNEL_ENABLED | NVTX_CHANNEL_AUDIT |
          NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_NO_REMOTE |
          NVTX_CHANNEL_SYNC_ALL)) != 0)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CONFIGURE, c->name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    if (find_channel(s, c->name)) {
        service_unlock(s);
        return NVTX_SERVICE_INVALID;
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i) {
        if (!s->channels[i].used) {
            struct service_channel *ch = &s->channels[i];
            if (copy_string(ch->name, sizeof(ch->name), c->name) != 0 ||
                (c->archive_directory &&
                 copy_string(ch->archive_directory,
                             sizeof(ch->archive_directory),
                             c->archive_directory) != 0)) {
                service_unlock(s);
                return NVTX_SERVICE_INVALID;
            }
            ch->logger = c->logger;
            int restored_policy = 0;
            int restored_policy_index = -1;
            struct service_channel_policy restored_policy_copy;
            memset(&restored_policy_copy, 0, sizeof(restored_policy_copy));
            for (uint32_t p = 0; p < NVTX_SERVICE_MAX_CHANNELS; ++p) {
                if (s->pending_channels[p].used &&
                    strcmp(s->pending_channels[p].name, c->name) == 0) {
                    const struct service_channel_policy *policy =
                        &s->pending_channels[p];
                    restored_policy_copy = *policy;
                    restored_policy_index = (int)p;
                    (void)copy_string(ch->archive_directory,
                                      sizeof(ch->archive_directory),
                                      policy->archive_directory);
                    ch->max_archives = policy->max_archives;
                    ch->rotation.max_file_size = policy->max_file_size;
                    ch->rotation.max_records = policy->max_records;
                    ch->rotation.max_age_seconds = policy->max_age_seconds;
                    ch->severity_mask = policy->severity_mask;
                    ch->flags = policy->flags;
                    memset(&s->pending_channels[p], 0,
                           sizeof(s->pending_channels[p]));
                    restored_policy = 1;
                    break;
                }
            }
            if (!restored_policy) {
                ch->max_archives = c->max_archives;
                ch->rotation.max_file_size = c->max_file_size;
                ch->rotation.max_records = c->max_records;
                ch->rotation.max_age_seconds = c->max_age_seconds;
                ch->severity_mask = c->severity_mask ? c->severity_mask : 0x7u;
                ch->flags = c->flags;
            }
            if (!restored_policy && strcmp(ch->name, "Boot") == 0)
                ch->flags |= NVTX_CHANNEL_SYNC_ALL;
            if (strcmp(ch->name, "Security") == 0) {
                ch->severity_mask = 0x7u;
                ch->flags |= NVTX_CHANNEL_AUDIT | NVTX_CHANNEL_PROTECTED |
                            NVTX_CHANNEL_SYNC_ALL | NVTX_CHANNEL_ENABLED;
            }
            ch->used = 1;
            if (service_catalog_save_locked(s) != 0) {
                memset(ch, 0, sizeof(*ch));
                if (restored_policy_index >= 0)
                    s->pending_channels[restored_policy_index] = restored_policy_copy;
                service_unlock(s);
                return NVTX_SERVICE_STORAGE_ERROR;
            }
            refresh_stats_locked(s);
            service_unlock(s);
            return NVTX_SERVICE_SUCCESS;
        }
    }
    service_unlock(s);
    return NVTX_SERVICE_FULL;
}

enum nvtx_service_status nvtx_service_register_event(
    NVTX_SERVICE *s, uint64_t principal, const nvtx_event_manifest *m)
{
    if (!s || !m || !valid_guid(m->provider_guid) ||
        !m->channel_name || !valid_event_code(m->event_code) ||
        !valid_component(m->component) || !m->source ||
        strlen(m->source) > 15 || (m->task_name &&
        strlen(m->task_name) >= SERVICE_TASK_BYTES) ||
        (m->message_template &&
        strlen(m->message_template) > NVTX_SERVICE_TEMPLATE_MAX) ||
        m->level > 5 || m->reserved != 0 ||
        ((m->flags & NVTX_EVENT_CRITICAL) && m->level > 2) ||
        (m->flags & ~(NVTX_EVENT_AUDIT | NVTX_EVENT_SENSITIVE |
          NVTX_EVENT_NO_FORWARD | NVTX_EVENT_CRITICAL |
          NVTX_EVENT_NO_RATE_LIMIT)) != 0 ||
        (m->rate_per_minute != 0 && !s->config.now_seconds))
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CONFIGURE, m->channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    if (!find_provider(s, m->provider_guid) ||
        !find_channel(s, m->channel_name)) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (find_event(s, m->event_code) ||
        find_provider_event_id(s, m->provider_guid, m->event_id)) {
        service_unlock(s);
        return NVTX_SERVICE_INVALID;
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i) {
        if (!s->events[i].used) {
            struct service_event_definition *e = &s->events[i];
            if (copy_guid(e->provider_guid, m->provider_guid) != 0 ||
                copy_string(e->channel_name, sizeof(e->channel_name),
                            m->channel_name) != 0 ||
                copy_string(e->event_code, sizeof(e->event_code),
                            m->event_code) != 0 ||
                copy_string(e->component, sizeof(e->component),
                            m->component) != 0 ||
                copy_string(e->source, sizeof(e->source), m->source) != 0 ||
                (m->task_name && copy_string(e->task_name,
                    sizeof(e->task_name), m->task_name) != 0) ||
                (m->message_template && copy_string(e->message_template,
                    sizeof(e->message_template), m->message_template) != 0)) {
                service_unlock(s);
                return NVTX_SERVICE_INVALID;
            }
            e->event_id = m->event_id;
            e->level = (m->flags & NVTX_EVENT_CRITICAL) ? 1u : m->level;
            e->task = m->task;
            e->opcode = m->opcode;
            e->version = m->version;
            e->keywords = m->keywords;
            e->error_code = m->error_code;
            e->flags = m->flags;
            if (e->flags & (NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL))
                e->flags |= NVTX_EVENT_NO_RATE_LIMIT;
            e->rate_per_minute = m->rate_per_minute;
            e->used = 1;
            if (service_catalog_save_locked(s) != 0) {
                memset(e, 0, sizeof(*e));
                service_unlock(s);
                return NVTX_SERVICE_STORAGE_ERROR;
            }
            refresh_stats_locked(s);
            service_unlock(s);
            return NVTX_SERVICE_SUCCESS;
        }
    }
    service_unlock(s);
    return NVTX_SERVICE_FULL;
}

enum nvtx_service_status nvtx_service_emit(
    NVTX_SERVICE *s, const nvtx_service_event *event)
{
    struct service_event_definition definition;
    struct service_queue_item item;
    uint64_t now = 0;
    uint32_t trusted_pid = 0;
    uint16_t trusted_cpu = 0;
    int redact = 0;
    int queue_evicted = 0;
    struct service_queue_item *queue_backup = NULL;
    uint32_t queue_backup_count = 0;
    uint64_t ticket = 0;

    if (!s || !event || !valid_event_code(event->event_code) ||
        event->failure > 1 || event->reserved != 0 || !event->message ||
        strlen(event->message) > NVTX_MAX_MESSAGE_LENGTH)
        return NVTX_SERVICE_INVALID;

    if (!s->config.resolve_identity ||
        s->config.resolve_identity(s->config.context, event->principal,
                                   &trusted_pid, &trusted_cpu) != 1) {
        service_count_denied(s);
        service_audit(s, "EVLG0001", "Event producer identity could not be resolved", 0);
        return NVTX_SERVICE_DENIED;
    }

    service_lock(s);
    if (s->stopping) {
        service_unlock(s);
        return NVTX_SERVICE_SHUTTING_DOWN;
    }
    struct service_event_definition *e = find_event(s, event->event_code);
    if (!e) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    struct service_channel *ch = find_channel(s, e->channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (ch->clearing) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    definition = *e;
    service_unlock(s);

    if (!authorized(s, event->principal, NVTX_ACTION_WRITE,
                    definition.channel_name)) {
        service_lock(s);
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001", "Event write denied by channel access policy", trusted_pid);
        return NVTX_SERVICE_DENIED;
    }

    service_lock(s);
    e = find_event(s, event->event_code);
    ch = find_channel(s, definition.channel_name);
    if (!e || !ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (!(ch->flags & NVTX_CHANNEL_ENABLED)) {
        service_unlock(s);
        return NVTX_SERVICE_DISABLED;
    }
    if (!(ch->severity_mask & (1u << (definition.level == 1 || definition.level == 2 ?
                                      NVTX_SEVERITY_CRITICAL :
                                      definition.level == 3 ? NVTX_SEVERITY_WARN :
                                      NVTX_SEVERITY_INFO)))) {
        service_unlock(s);
        return NVTX_SERVICE_DISABLED;
    }
    if (!(definition.flags & NVTX_EVENT_NO_RATE_LIMIT) &&
        s->config.now_seconds) {
        now = s->config.now_seconds(s->config.context);
        uint32_t limit = e->rate_per_minute ?
            e->rate_per_minute : s->config.default_rate_per_minute;
        if (limit) {
            if (now < e->rate_window ||
                now - e->rate_window >= SERVICE_RATE_WINDOW_SECONDS) {
                e->rate_window = now;
                e->rate_count = 0;
            }
            if (e->rate_count >= limit) {
                ++s->stats.rate_limited;
                service_unlock(s);
                service_audit(s, "EVLG0006", "Event producer exceeded its rate limit", trusted_pid);
                return NVTX_SERVICE_RATE_LIMITED;
            }
            ++e->rate_count;
        }
    }
    service_unlock(s);

    if (definition.flags & NVTX_EVENT_SENSITIVE)
        redact = 1;
    if (s->config.redact) {
        int policy = s->config.redact(s->config.context, event->principal,
                                      definition.provider_guid,
                                      definition.event_code, event->message);
        if (policy < 0) {
            service_count_denied(s);
            service_audit(s, "EVLG0008",
                "Event redaction policy failed closed; event rejected", trusted_pid);
            return NVTX_SERVICE_POLICY_ERROR;
        }
        if (policy > 0)
            redact = 1;
    }

    memset(&item, 0, sizeof(item));
    item.principal = event->principal;
    (void)copy_string(item.provider_guid, sizeof(item.provider_guid),
                      definition.provider_guid);
    (void)copy_string(item.channel_name, sizeof(item.channel_name),
                      definition.channel_name);
    (void)copy_string(item.event_code, sizeof(item.event_code),
                      definition.event_code);
    (void)copy_string(item.component, sizeof(item.component), definition.component);
    (void)copy_string(item.source, sizeof(item.source), definition.source);
    (void)copy_string(item.task, sizeof(item.task), definition.task_name);
    item.pid = trusted_pid;
    item.cpu_id = trusted_cpu;
    item.failure = event->failure;
    item.level = definition.level;
    if (redact) {
        (void)copy_string(item.message, sizeof(item.message), "[REDACTED]");
        service_audit(s, "EVLG0008", "Sensitive event message redacted by privacy policy", trusted_pid);
    } else {
        (void)copy_string(item.message, sizeof(item.message), event->message);
    }

    service_lock(s);
    if (s->stopping) {
        service_unlock(s);
        return NVTX_SERVICE_SHUTTING_DOWN;
    }
    ch = find_channel(s, definition.channel_name);
    if (ch && ch->clearing) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    if (!ch || !(ch->flags & NVTX_CHANNEL_ENABLED)) {
        service_unlock(s);
        return NVTX_SERVICE_DISABLED;
    }
    uint32_t severity_bit = 1u << (definition.level == 1 ||
        definition.level == 2 ? NVTX_SEVERITY_CRITICAL :
        definition.level == 3 ? NVTX_SEVERITY_WARN : NVTX_SEVERITY_INFO);
    if (!(ch->severity_mask & severity_bit)) {
        service_unlock(s);
        return NVTX_SERVICE_DISABLED;
    }
    item.priority = (uint8_t)((definition.level == 1 || definition.level == 2 ||
        (definition.flags & (NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL)) ||
        (ch->flags & NVTX_CHANNEL_SYNC_ALL)) ? 1u : 0u);
    uint32_t reserve = s->queue_capacity > 3u ? s->queue_capacity / 4u :
        (s->queue_capacity > 1u ? 1u : 0u);
    uint32_t ordinary_limit = s->queue_capacity - reserve;
    if (!item.priority && s->queue_count >= ordinary_limit) {
        ++s->stats.queue_dropped;
        service_unlock(s);
        service_audit(s, "EVLG0002", "Ordinary event rejected to preserve reserved critical queue capacity", trusted_pid);
        return NVTX_SERVICE_FULL;
    }
    queue_backup_count = s->queue_count;
    queue_backup = (struct service_queue_item *)malloc(
        (size_t)queue_backup_count * sizeof(queue_backup[0]));
    if (queue_backup_count && !queue_backup) {
        service_unlock(s);
        return NVTX_SERVICE_FULL;
    }
    if (queue_backup_count)
        memcpy(queue_backup, s->queue,
               (size_t)queue_backup_count * sizeof(queue_backup[0]));
    if (s->queue_count >= s->queue_capacity) {
        uint32_t victim = s->queue_count;
        if (item.priority) {
            for (uint32_t i = 0; i < s->queue_count; ++i) {
                if (!s->queue[i].priority) {
                    victim = i;
                    break;
                }
            }
        }
        if (victim == s->queue_count) {
            ++s->stats.queue_dropped;
            free(queue_backup);
            service_unlock(s);
            service_audit(s, "EVLG0002", "Bounded event queue is full; event rejected", trusted_pid);
            return NVTX_SERVICE_FULL;
        }
        if (victim + 1u < s->queue_count)
            memmove(&s->queue[victim], &s->queue[victim + 1u],
                    (size_t)(s->queue_count - victim - 1u) * sizeof(s->queue[0]));
        --s->queue_count;
        ++s->stats.queue_dropped;
        queue_evicted = 1;
    }
    item.ticket = s->next_ticket++;
    if (item.ticket == 0) {
        item.ticket = s->next_ticket++;
        if (item.ticket == 0)
            item.ticket = 1;
    }
    ticket = item.ticket;
    uint32_t insert_at = s->queue_count;
    if (item.priority) {
        insert_at = 0;
        while (insert_at < s->queue_count && s->queue[insert_at].priority)
            ++insert_at;
    }
    if (insert_at < s->queue_count)
        memmove(&s->queue[insert_at + 1u], &s->queue[insert_at],
                (size_t)(s->queue_count - insert_at) * sizeof(s->queue[0]));
    s->queue[insert_at] = item;
    ++s->queue_count;
    ++s->stats.accepted;
    if (service_queue_save_locked(s) != 0) {
        if (queue_backup_count)
            memcpy(s->queue, queue_backup,
                   (size_t)queue_backup_count * sizeof(queue_backup[0]));
        s->queue_count = queue_backup_count;
        --s->stats.accepted;
        if (queue_evicted && s->stats.queue_dropped)
            --s->stats.queue_dropped;
        refresh_stats_locked(s);
        service_unlock(s);
        if (queue_backup) {
            memset(queue_backup, 0,
                   (size_t)queue_backup_count * sizeof(queue_backup[0]));
            free(queue_backup);
        }
        return NVTX_SERVICE_STORAGE_ERROR;
    }
    refresh_stats_locked(s);
    service_unlock(s);
    if (queue_backup) {
        memset(queue_backup, 0,
               (size_t)queue_backup_count * sizeof(queue_backup[0]));
        free(queue_backup);
    }
    if (queue_evicted)
        service_audit(s, "EVLG0002", "Low-priority event evicted to preserve a critical event", trusted_pid);
    if (item.priority) {
        for (;;) {
            int pending = 0;
            service_lock(s);
            for (uint32_t i = 0; i < s->queue_count; ++i)
                if (s->queue[i].ticket == ticket) {
                    pending = 1;
                    break;
                }
            service_unlock(s);
            if (!pending)
                break;
            uint32_t persisted = 0;
            enum nvtx_service_status durable =
                nvtx_service_drain(s, 1, &persisted);
            if (durable == NVTX_SERVICE_BUSY)
                return NVTX_SERVICE_PENDING;
            if (durable != NVTX_SERVICE_SUCCESS) {
                int ticket_pending = 0;
                service_lock(s);
                for (uint32_t i = 0; i < s->queue_count; ++i)
                    if (s->queue[i].ticket == ticket) {
                        ticket_pending = 1;
                        break;
                    }
                service_unlock(s);
                /* Only report persisted-with-warning when this producer's
                 * own ticket was committed, not merely an older queue item. */
                if (!ticket_pending && persisted)
                    return NVTX_SERVICE_PERSISTED_WARNING;
                return durable;
            }
        }
    }
    return NVTX_SERVICE_SUCCESS;
}

static int append_text(char *out, size_t capacity, size_t *used,
                       const char *text, size_t length)
{
    if (!out || !used || !text || *used >= capacity ||
        length > capacity - *used - 1u)
        return -1;
    memcpy(out + *used, text, length);
    *used += length;
    out[*used] = '\0';
    return 0;
}

enum nvtx_service_status nvtx_service_emit_values(
    NVTX_SERVICE *s, uint64_t principal, const char *event_code,
    uint8_t failure, const nvtx_event_value *values, uint32_t value_count)
{
    char template_text[NVTX_SERVICE_TEMPLATE_MAX + 1u];
    char message[NVTX_MAX_MESSAGE_LENGTH + 1u];
    size_t used = 0;
    if (!s || !valid_event_code(event_code) || failure > 1 ||
        value_count > 16u || (value_count && !values))
        return NVTX_SERVICE_INVALID;

    service_lock(s);
    struct service_event_definition *registered = find_event(s, event_code);
    if (!registered || !registered->message_template[0]) {
        service_unlock(s);
        return registered ? NVTX_SERVICE_INVALID : NVTX_SERVICE_NOT_FOUND;
    }
    if (copy_string(template_text, sizeof(template_text),
                    registered->message_template) != 0) {
        service_unlock(s);
        return NVTX_SERVICE_INVALID;
    }
    service_unlock(s);

    const char *p = template_text;
    size_t template_length = strlen(p);
    for (size_t i = 0; i < template_length;) {
        if (p[i] != '%') {
            if (append_text(message, sizeof(message), &used, p + i, 1u) != 0)
                return NVTX_SERVICE_INVALID;
            ++i;
            continue;
        }
        if (i + 1u < template_length && p[i + 1u] == '%') {
            if (append_text(message, sizeof(message), &used, "%", 1u) != 0)
                return NVTX_SERVICE_INVALID;
            i += 2u;
            continue;
        }
        size_t token = i + 1u;
        if (token >= template_length || p[token] < '1' || p[token] > '9')
            return NVTX_SERVICE_INVALID;
        uint32_t index = (uint32_t)(p[token] - '0');
        ++token;
        if (token < template_length && p[token] >= '0' && p[token] <= '9') {
            index = index * 10u + (uint32_t)(p[token] - '0');
            ++token;
        }
        if (index == 0 || index > value_count)
            return NVTX_SERVICE_INVALID;

        char rendered[64];
        const char *value_text = rendered;
        size_t value_length = 0;
        int n = -1;
        const nvtx_event_value *value = &values[index - 1u];
        switch (value->type) {
        case NVTX_VALUE_STRING:
            if (!value->value.string_value)
                return NVTX_SERVICE_INVALID;
            value_text = value->value.string_value;
            value_length = strlen(value_text);
            if (value_length > NVTX_MAX_MESSAGE_LENGTH)
                return NVTX_SERVICE_INVALID;
            break;
        case NVTX_VALUE_UNSIGNED:
            n = snprintf(rendered, sizeof(rendered), "%llu",
                         (unsigned long long)value->value.unsigned_value);
            break;
        case NVTX_VALUE_SIGNED:
            n = snprintf(rendered, sizeof(rendered), "%lld",
                         (long long)value->value.signed_value);
            break;
        case NVTX_VALUE_HEX:
            n = snprintf(rendered, sizeof(rendered), "0x%llX",
                         (unsigned long long)value->value.unsigned_value);
            break;
        case NVTX_VALUE_BOOLEAN:
            if (value->value.boolean_value != 0 &&
                value->value.boolean_value != 1)
                return NVTX_SERVICE_INVALID;
            value_text = value->value.boolean_value ? "true" : "false";
            value_length = value->value.boolean_value ? 4u : 5u;
            break;
        default:
            return NVTX_SERVICE_INVALID;
        }
        if (value->type == NVTX_VALUE_UNSIGNED ||
            value->type == NVTX_VALUE_SIGNED ||
            value->type == NVTX_VALUE_HEX) {
            if (n < 0 || (size_t)n >= sizeof(rendered))
                return NVTX_SERVICE_INVALID;
            value_length = (size_t)n;
        }
        if (append_text(message, sizeof(message), &used,
                        value_text, value_length) != 0)
            return NVTX_SERVICE_INVALID;
        i = token;
    }
    nvtx_service_event event;
    memset(&event, 0, sizeof(event));
    event.principal = principal;
    event.event_code = event_code;
    event.message = message;
    event.failure = failure;
    enum nvtx_service_status status = nvtx_service_emit(s, &event);
    memset(message, 0, sizeof(message));
    return status;
}

static uint8_t service_to_nvtx_severity(uint8_t level)
{
    if (level == 1 || level == 2)
        return NVTX_SEVERITY_CRITICAL;
    if (level == 3)
        return NVTX_SEVERITY_WARN;
    return NVTX_SEVERITY_INFO;
}

enum nvtx_service_status nvtx_service_drain(
    NVTX_SERVICE *s, uint32_t max_events, uint32_t *out_persisted)
{
    uint32_t persisted = 0;
    if (!s)
        return NVTX_SERVICE_INVALID;
    if (out_persisted)
        *out_persisted = 0;
    if (max_events == 0)
        max_events = UINT32_MAX;

    service_lock(s);
    if (s->draining) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    s->draining = 1;
    service_unlock(s);

    while (persisted < max_events) {
        struct service_queue_item item;
        struct service_event_definition definition;
        struct service_channel channel;
        struct service_sink sinks[NVTX_SERVICE_MAX_SINKS];
        uint32_t sink_count = 0;

        service_lock(s);
        if (s->queue_count == 0) {
            s->draining = 0;
            refresh_stats_locked(s);
            service_unlock(s);
            break;
        }
        item = s->queue[0];
        struct service_event_definition *e = find_event(s, item.event_code);
        struct service_channel *ch = find_channel(s, item.channel_name);
        if (!e || !ch) {
            /* Never discard an accepted queue item because its catalog or
             * channel binding disappeared. Keep the head for explicit repair. */
            ++s->stats.storage_failures;
            s->draining = 0;
            refresh_stats_locked(s);
            service_unlock(s);
            service_audit(s, "EVLG0007",
                "Queued event lost its provider or channel binding; retained for recovery",
                item.pid);
            if (out_persisted)
                *out_persisted = persisted;
            return NVTX_SERVICE_POLICY_ERROR;
        }
        definition = *e;
        channel = *ch;
        for (uint32_t i = 0; i < NVTX_SERVICE_MAX_SINKS; ++i)
            if (s->sinks[i].used &&
                strcmp(s->sinks[i].channel_name, item.channel_name) == 0 &&
                sink_count < NVTX_SERVICE_MAX_SINKS)
                sinks[sink_count++] = s->sinks[i];
        service_unlock(s);

        /* Serialize all operations against the same logger. The head remains
         * in the queue until its record has been committed and synced. */
        service_lock(s);
        if (s->queue_count == 0 ||
            s->queue[0].ticket != item.ticket) {
            ++s->stats.storage_failures;
            s->draining = 0;
            service_unlock(s);
            if (out_persisted)
                *out_persisted = persisted;
            return NVTX_SERVICE_STORAGE_ERROR;
        }
        enum nvtx_status write_status = nvtx_write_event(
            channel.logger, item.event_code, service_to_nvtx_severity(definition.level),
            item.failure, definition.error_code, item.component,
            item.source, item.task, item.pid, item.cpu_id, NULL, item.message);
        if (write_status != NVTX_STATUS_SUCCESS) {
            ++s->stats.storage_failures;
            s->draining = 0;
            refresh_stats_locked(s);
            service_unlock(s);
            if (out_persisted)
                *out_persisted = persisted;
            return NVTX_SERVICE_STORAGE_ERROR;
        }

        queue_remove_front(s);
        if (service_queue_save_locked(s) != 0) {
            /* The NVTX record is already committed. Keep the in-memory queue
             * progressing, but report the snapshot failure. On reboot the
             * previous snapshot may replay this event (at-least-once). */
            ++s->stats.storage_failures;
            ++s->stats.persisted;
            refresh_stats_locked(s);
            s->draining = 0;
            service_unlock(s);
            if (out_persisted)
                *out_persisted = persisted + 1u;
            return NVTX_SERVICE_STORAGE_ERROR;
        }
        ++s->stats.persisted;
        refresh_stats_locked(s);

        if (channel.archive_directory[0] &&
            (channel.rotation.max_file_size || channel.rotation.max_records ||
             channel.rotation.max_age_seconds)) {
            enum nvtx_status rotate_status = nvtx_rotate_backup(
                channel.logger, channel.archive_directory,
                channel.max_archives, &channel.rotation);
            if (rotate_status != NVTX_STATUS_SUCCESS) {
                ++s->stats.storage_failures;
                s->draining = 0;
                refresh_stats_locked(s);
                service_unlock(s);
                service_audit(s, "EVLG0007", "Event log archive rotation failed", item.pid);
                if (out_persisted)
                    *out_persisted = persisted + 1u;
                return NVTX_SERVICE_STORAGE_ERROR;
            }
        }
        uint32_t sequence = nvtx_get_sequence(channel.logger);
        service_unlock(s);

        struct nvtx_record_resolved resolved;
        memset(&resolved, 0, sizeof(resolved));
        memcpy(resolved.base.event_code, item.event_code, 8);
        resolved.base.severity = service_to_nvtx_severity(definition.level);
        resolved.base.failure = item.failure;
        resolved.base.error_code = definition.error_code;
        resolved.base.pid = item.pid;
        resolved.base.cpu_id = item.cpu_id;
        resolved.base.sequence = sequence;
        resolved.base.message_length = (uint16_t)strlen(item.message);
        memcpy(resolved.base.message, item.message, resolved.base.message_length);
        (void)copy_string(resolved.component, sizeof(resolved.component), item.component);
        (void)copy_string(resolved.source, sizeof(resolved.source), item.source);
        (void)copy_string(resolved.task, sizeof(resolved.task), item.task);

        service_lock(s);
        for (uint32_t i = 0; i < sink_count; ++i) {
            if (s->delivery_count >= NVTX_SERVICE_MAX_DELIVERIES) {
                ++s->stats.subscriber_dropped;
                continue;
            }
            struct service_delivery *delivery = NULL;
            for (uint32_t d = 0; d < NVTX_SERVICE_MAX_DELIVERIES; ++d) {
                if (!s->deliveries[d].used) {
                    delivery = &s->deliveries[d];
                    break;
                }
            }
            if (!delivery) {
                ++s->stats.subscriber_dropped;
                continue;
            }
            memset(delivery, 0, sizeof(*delivery));
            delivery->callback = sinks[i].callback;
            delivery->context = sinks[i].context;
            (void)copy_string(delivery->channel_name,
                              sizeof(delivery->channel_name), item.channel_name);
            (void)copy_string(delivery->provider_guid,
                              sizeof(delivery->provider_guid), item.provider_guid);
            delivery->event_id = definition.event_id;
            delivery->version = definition.version;
            delivery->level = definition.level;
            delivery->task = definition.task;
            delivery->opcode = definition.opcode;
            delivery->keywords = definition.keywords;
            delivery->record = resolved;
            delivery->used = 1;
            ++s->delivery_count;
        }
        service_unlock(s);
        ++persisted;
    }

    service_lock(s);
    s->draining = 0;
    refresh_stats_locked(s);
    service_unlock(s);
    if (out_persisted)
        *out_persisted = persisted;
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_bookmark_create(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    uint32_t sequence, nvtx_service_bookmark *out_bookmark)
{
    if (!s || !channel_name || !out_bookmark ||
        strlen(channel_name) == 0 ||
        strlen(channel_name) > NVTX_SERVICE_NAME_MAX)
        return NVTX_SERVICE_INVALID;
    memset(out_bookmark, 0, sizeof(*out_bookmark));
    if (!authorized(s, principal, NVTX_ACTION_READ, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    struct service_channel *channel = find_channel(s, channel_name);
    if (!channel) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (sequence > nvtx_get_sequence(channel->logger)) {
        service_unlock(s);
        return NVTX_SERVICE_INVALID;
    }
    const uint8_t *uuid = nvtx_get_log_uuid(channel->logger);
    if (!uuid) {
        service_unlock(s);
        return NVTX_SERVICE_STORAGE_ERROR;
    }
    out_bookmark->version = NVTX_SERVICE_BOOKMARK_VERSION;
    out_bookmark->sequence = sequence;
    memcpy(out_bookmark->log_uuid, uuid, sizeof(out_bookmark->log_uuid));
    (void)copy_string(out_bookmark->channel_name,
                      sizeof(out_bookmark->channel_name), channel_name);
    service_unlock(s);
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_query_bookmark(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    const nvtx_service_bookmark *bookmark,
    const nvtx_service_query_filter *filter,
    struct nvtx_record_resolved *results, uint32_t capacity,
    uint32_t *out_count)
{
    if (out_count)
        *out_count = 0;
    if (!s || !channel_name || strlen(channel_name) == 0 ||
        strlen(channel_name) > NVTX_SERVICE_NAME_MAX || !bookmark ||
        !results || !out_count ||
        bookmark->version != NVTX_SERVICE_BOOKMARK_VERSION ||
        !memchr(bookmark->channel_name, '\0',
                sizeof(bookmark->channel_name)) ||
        strcmp(bookmark->channel_name, channel_name) != 0 ||
        (filter && filter->storage.after_sequence != 0))
        return NVTX_SERVICE_INVALID;

    service_lock(s);
    struct service_channel *channel = find_channel(s, channel_name);
    if (!channel) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    const uint8_t *uuid = nvtx_get_log_uuid(channel->logger);
    int matches = uuid &&
        memcmp(uuid, bookmark->log_uuid, sizeof(bookmark->log_uuid)) == 0 &&
        bookmark->sequence <= nvtx_get_sequence(channel->logger);
    service_unlock(s);
    if (!matches)
        return NVTX_SERVICE_INVALID;

    nvtx_service_query_filter resumed;
    memset(&resumed, 0, sizeof(resumed));
    if (filter)
        resumed = *filter;
    resumed.storage.after_sequence = bookmark->sequence;
    return nvtx_service_query_ex(s, principal, channel_name, &resumed,
                                 results, capacity, out_count);
}

enum nvtx_service_status nvtx_service_query_ex(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    const nvtx_service_query_filter *filter,
    struct nvtx_record_resolved *results, uint32_t capacity,
    uint32_t *out_count)
{
    struct service_channel channel;
    uint32_t raw_count = 0;
    if (!s || !channel_name || !results || capacity == 0 ||
        capacity > 4096u || !out_count ||
        (filter && ((filter->provider_guid && !valid_guid(filter->provider_guid)) ||
         filter->minimum_level > 5 || filter->maximum_level > 5 ||
         (filter->minimum_level && filter->maximum_level &&
          filter->minimum_level > filter->maximum_level) ||
         (filter->required_keywords & filter->excluded_keywords) != 0 ||
         filter->use_process_id > 1 || filter->use_error_code > 1 ||
         filter->use_cpu_id > 1)))
        return NVTX_SERVICE_INVALID;
    *out_count = 0;
    memset(results, 0, (size_t)capacity * sizeof(results[0]));
    if (!authorized(s, principal, NVTX_ACTION_READ, channel_name)) {
        service_lock(s);
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001", "Event channel read denied by access policy", 0);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    channel = *ch;
    service_unlock(s);

    nvtx_query_filter_t storage_filter;
    memset(&storage_filter, 0, sizeof(storage_filter));
    if (filter)
        storage_filter = filter->storage;
    struct nvtx_record_resolved *raw = results;
    service_lock(s);
    enum nvtx_status st = nvtx_query_events(channel.logger,
        filter ? &storage_filter : NULL, raw, capacity, &raw_count);
    service_unlock(s);
    if (service_is_integrity_error(st)) {
        service_lock(s);
        ++s->stats.storage_failures;
        service_unlock(s);
        service_audit(s, "EVLG0007",
            "Authenticated log integrity failure blocked event query", 0);
        return NVTX_SERVICE_INTEGRITY_ERROR;
    }
    if (st != NVTX_STATUS_SUCCESS && st != NVTX_STATUS_NOT_FOUND) {
        service_lock(s);
        ++s->stats.storage_failures;
        service_unlock(s);
        service_audit(s, "EVLG0007",
            "Storage read failure blocked event query", 0);
        return NVTX_SERVICE_STORAGE_ERROR;
    }

    uint32_t kept = 0;
    for (uint32_t i = 0; i < raw_count; ++i) {
        struct service_event_definition definition;
        int have_definition = 0;
        service_lock(s);
        struct service_event_definition *e =
            find_event_record_code(s, raw[i].base.event_code);
        if (e) {
            definition = *e;
            have_definition = 1;
        }
        service_unlock(s);
        if (!have_definition) {
            if (filter && (filter->provider_guid || filter->event_id ||
                filter->minimum_level || filter->maximum_level ||
                filter->required_keywords || filter->excluded_keywords))
                continue;
            if (filter && filter->use_process_id &&
                raw[i].base.pid != filter->process_id)
                continue;
            if (filter && filter->use_error_code &&
                raw[i].base.error_code != filter->error_code)
                continue;
            if (filter && filter->use_cpu_id &&
                raw[i].base.cpu_id != filter->cpu_id)
                continue;
            if (kept != i)
                results[kept] = results[i];
            static const char unclassified[] = "[UNCLASSIFIED/REDACTED]";
            memset(results[kept].base.message, 0,
                   sizeof(results[kept].base.message));
            memcpy(results[kept].base.message, unclassified,
                   sizeof(unclassified) - 1u);
            results[kept].base.message_length =
                (uint16_t)(sizeof(unclassified) - 1u);
            ++kept;
            continue;
        }
        int redact_message = (definition.flags & NVTX_EVENT_SENSITIVE) != 0;
        if (s->config.redact) {
            char message[NVTX_MAX_MESSAGE_LENGTH + 1u];
            size_t message_length = results[i].base.message_length;
            if (message_length > NVTX_MAX_MESSAGE_LENGTH)
                message_length = NVTX_MAX_MESSAGE_LENGTH;
            memcpy(message, results[i].base.message, message_length);
            message[message_length] = '\0';
            int policy = s->config.redact(s->config.context, principal,
                definition.provider_guid, definition.event_code, message);
            memset(message, 0, sizeof(message));
            if (policy < 0) {
                memset(results, 0, (size_t)raw_count * sizeof(results[0]));
                *out_count = 0;
                service_count_denied(s);
                service_audit(s, "EVLG0008",
                    "Query redaction policy failed closed", 0);
                return NVTX_SERVICE_POLICY_ERROR;
            }
            if (policy > 0)
                redact_message = 1;
        }
        if (redact_message) {
            static const char redacted[] = "[REDACTED]";
            memset(results[i].base.message, 0,
                   sizeof(results[i].base.message));
            memcpy(results[i].base.message, redacted, sizeof(redacted) - 1u);
            results[i].base.message_length = (uint16_t)(sizeof(redacted) - 1u);
        }
        if (filter) {
            if (filter->provider_guid &&
                !guid_equal(filter->provider_guid, definition.provider_guid))
                continue;
            if (filter->event_id && filter->event_id != definition.event_id)
                continue;
            if (filter->minimum_level &&
                definition.level < filter->minimum_level)
                continue;
            if (filter->maximum_level &&
                definition.level > filter->maximum_level)
                continue;
            if ((definition.keywords & filter->required_keywords) !=
                filter->required_keywords)
                continue;
            if (definition.keywords & filter->excluded_keywords)
                continue;
            if (filter->use_process_id &&
                raw[i].base.pid != filter->process_id)
                continue;
            if (filter->use_error_code &&
                raw[i].base.error_code != filter->error_code)
                continue;
            if (filter->use_cpu_id &&
                raw[i].base.cpu_id != filter->cpu_id)
                continue;
        }
        if (kept != i)
            results[kept] = results[i];
        ++kept;
    }
    if (kept < raw_count)
        memset(&results[kept], 0,
               (size_t)(raw_count - kept) * sizeof(results[0]));
    *out_count = kept;
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_query(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    const nvtx_query_filter_t *filter, struct nvtx_record_resolved *results,
    uint32_t capacity, uint32_t *out_count)
{
    nvtx_service_query_filter extended;
    memset(&extended, 0, sizeof(extended));
    if (filter)
        extended.storage = *filter;
    return nvtx_service_query_ex(s, principal, channel_name,
        filter ? &extended : NULL, results, capacity, out_count);
}

enum nvtx_service_status nvtx_service_flush(
    NVTX_SERVICE *s, uint64_t principal,
    uint32_t max_events, uint32_t *out_persisted)
{
    if (!s)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_FLUSH, NULL)) {
        service_count_denied(s);
        service_audit(s, "EVLG0001", "Event service flush denied by access policy", 0);
        return NVTX_SERVICE_DENIED;
    }
    return nvtx_service_drain(s, max_events, out_persisted);
}

enum nvtx_service_status nvtx_service_get_channel_stats(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    uint32_t *total_events, uint32_t *valid_events,
    uint32_t *corrupted_events)
{
    NVTX_LOGGER *logger;
    if (!s || !channel_name || !total_events || !valid_events ||
        !corrupted_events)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_READ, channel_name)) {
        service_count_denied(s);
        service_audit(s, "EVLG0001", "Event channel statistics read denied", 0);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    logger = ch->logger;
    service_unlock(s);
    service_lock(s);
    enum nvtx_status st = nvtx_get_stats(logger, total_events,
        valid_events, corrupted_events);
    service_unlock(s);
    if (st == NVTX_STATUS_SUCCESS)
        return NVTX_SERVICE_SUCCESS;
    service_lock(s);
    ++s->stats.storage_failures;
    service_unlock(s);
    if (service_is_integrity_error(st)) {
        service_audit(s, "EVLG0007",
            "Authenticated log integrity failure blocked channel statistics", 0);
        return NVTX_SERVICE_INTEGRITY_ERROR;
    }
    service_audit(s, "EVLG0007",
        "Storage read failure blocked channel statistics", 0);
    return NVTX_SERVICE_STORAGE_ERROR;
}

enum nvtx_service_status nvtx_service_clear(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name)
{
    struct service_channel channel;
    if (!s || !channel_name)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CLEAR, channel_name)) {
        service_count_denied(s);
        service_audit(s, "EVLG0001", "Channel clear denied by access policy", 0);
        return NVTX_SERVICE_DENIED;
    }

    service_lock(s);
    if (s->stopping) {
        service_unlock(s);
        return NVTX_SERVICE_SHUTTING_DOWN;
    }
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (ch->clearing) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    if (ch->flags & NVTX_CHANNEL_PROTECTED) {
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001", "Protected event channel clear denied", 0);
        return NVTX_SERVICE_DENIED;
    }
    if (!ch->archive_directory[0]) {
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001",
            "Channel clear refused because no archive destination is configured", 0);
        return NVTX_SERVICE_POLICY_ERROR;
    }
    ch->clearing = 1;
    channel = *ch;
    service_unlock(s);

    /* Freeze new submissions to this channel and persist all previously
     * accepted queue items before archiving its active file. */
    enum nvtx_service_status drain_status = nvtx_service_drain(s, 0, NULL);
    if (drain_status != NVTX_SERVICE_SUCCESS) {
        service_lock(s);
        ch = find_channel(s, channel_name);
        if (ch && ch->logger == channel.logger)
            ch->clearing = 0;
        service_unlock(s);
        return drain_status;
    }

    service_lock(s);
    ch = find_channel(s, channel_name);
    if (s->stopping) {
        if (ch && ch->logger == channel.logger)
            ch->clearing = 0;
        service_unlock(s);
        return NVTX_SERVICE_SHUTTING_DOWN;
    }
    if (!ch || ch->logger != channel.logger || !ch->clearing) {
        if (ch && ch->logger == channel.logger)
            ch->clearing = 0;
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }

    /* Clearing is an archive boundary, never a truncate. The channel stays
     * frozen until the previous authenticated log is safely archived. */
    nvtx_rotation_policy force_rotation;
    memset(&force_rotation, 0, sizeof(force_rotation));
    force_rotation.max_file_size = 1u;
    enum nvtx_status rotate_status = nvtx_rotate_backup(
        channel.logger, channel.archive_directory,
        channel.max_archives, &force_rotation);
    ch->clearing = 0;
    service_unlock(s);
    if (rotate_status != NVTX_STATUS_SUCCESS) {
        service_audit(s, "EVLG0007",
            "Channel clear failed while archiving the previous log", 0);
        return NVTX_SERVICE_STORAGE_ERROR;
    }
    service_audit(s, "EVLG0003",
        "Operator cleared channel after flushing pending events; previous log archived",
        0);
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_update_channel(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    const nvtx_channel_update *update)
{
    char archive_directory[SERVICE_PATH_BYTES];
    if (!s || !channel_name || !update ||
        !update->severity_mask || (update->severity_mask & ~0x7u) != 0 ||
        (update->flags & ~(NVTX_CHANNEL_ENABLED | NVTX_CHANNEL_AUDIT |
          NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_NO_REMOTE |
          NVTX_CHANNEL_SYNC_ALL)) != 0 ||
        (update->archive_directory &&
         strlen(update->archive_directory) >= sizeof(archive_directory)) ||
        update->max_file_size > NVTX_MAX_FILE_SIZE ||
        (update->max_archives >= 256u && update->max_archives != 0) ||
        ((update->max_file_size || update->max_records ||
          update->max_age_seconds) &&
         (!update->archive_directory || !update->archive_directory[0])))
        return NVTX_SERVICE_INVALID;
    archive_directory[0] = '\0';
    if (update->archive_directory &&
        copy_string(archive_directory, sizeof(archive_directory),
                    update->archive_directory) != 0)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CONFIGURE, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (ch->clearing) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    struct service_channel old_channel = *ch;
    if (((ch->flags & NVTX_CHANNEL_PROTECTED) &&
         !(update->flags & NVTX_CHANNEL_PROTECTED)) ||
        ((ch->flags & NVTX_CHANNEL_AUDIT) &&
         (!(update->flags & NVTX_CHANNEL_AUDIT) ||
          !(update->flags & NVTX_CHANNEL_ENABLED)))) {
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001",
            "Attempt to weaken protected or audit channel policy denied", 0);
        return NVTX_SERVICE_DENIED;
    }
    if (strcmp(ch->name, "Security") == 0) {
        ch->flags = update->flags | NVTX_CHANNEL_AUDIT |
                    NVTX_CHANNEL_PROTECTED | NVTX_CHANNEL_SYNC_ALL |
                    NVTX_CHANNEL_ENABLED;
        ch->severity_mask = 0x7u;
    } else {
        ch->flags = update->flags;
        ch->severity_mask = update->severity_mask;
    }
    (void)copy_string(ch->archive_directory, sizeof(ch->archive_directory),
                      archive_directory);
    ch->max_archives = update->max_archives;
    ch->rotation.max_file_size = update->max_file_size;
    ch->rotation.max_records = update->max_records;
    ch->rotation.max_age_seconds = update->max_age_seconds;
    if (service_catalog_save_locked(s) != 0) {
        *ch = old_channel;
        service_unlock(s);
        return NVTX_SERVICE_STORAGE_ERROR;
    }
    service_unlock(s);
    service_audit(s, "EVLG0005", "Event channel policy and retention updated", 0);
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_set_channel_enabled(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name, int enabled)
{
    if (!s || !channel_name || (enabled != 0 && enabled != 1))
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_CONFIGURE, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    struct service_channel old_channel = *ch;
    if (!enabled && (ch->flags & NVTX_CHANNEL_AUDIT)) {
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001",
            "Attempt to disable an audit channel denied", 0);
        return NVTX_SERVICE_DENIED;
    }
    if (enabled)
        ch->flags |= NVTX_CHANNEL_ENABLED;
    else
        ch->flags &= ~NVTX_CHANNEL_ENABLED;
    if (service_catalog_save_locked(s) != 0) {
        *ch = old_channel;
        service_unlock(s);
        return NVTX_SERVICE_STORAGE_ERROR;
    }
    service_unlock(s);
    service_audit(s, "EVLG0005", enabled ?
        "Event channel enabled by administrator" :
        "Event channel disabled by administrator", 0);
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_subscribe(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    nvtx_service_subscriber_fn callback, void *context,
    uint32_t *out_subscription)
{
    if (!s || !channel_name || !callback || !out_subscription)
        return NVTX_SERVICE_INVALID;
    *out_subscription = 0;
    if (!authorized(s, principal, NVTX_ACTION_SUBSCRIBE, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (s->stopping) { service_unlock(s); return NVTX_SERVICE_SHUTTING_DOWN; }
    if (!find_channel(s, channel_name)) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_SINKS; ++i) {
        if (!s->sinks[i].used) {
            struct service_sink *sink = &s->sinks[i];
            sink->id = s->next_sink_id++;
            if (sink->id == 0)
                sink->id = s->next_sink_id++;
            sink->principal = principal;
            (void)copy_string(sink->channel_name,
                              sizeof(sink->channel_name), channel_name);
            sink->callback = callback;
            sink->context = context;
            sink->used = 1;
            *out_subscription = sink->id;
            service_unlock(s);
            return NVTX_SERVICE_SUCCESS;
        }
    }
    service_unlock(s);
    return NVTX_SERVICE_FULL;
}

enum nvtx_service_status nvtx_service_dispatch_subscribers(
    NVTX_SERVICE *s, uint32_t max_deliveries, uint32_t *out_dispatched)
{
    uint32_t dispatched = 0;
    if (!s)
        return NVTX_SERVICE_INVALID;
    if (out_dispatched)
        *out_dispatched = 0;
    if (max_deliveries == 0)
        max_deliveries = UINT32_MAX;

    service_lock(s);
    if (s->dispatching) {
        service_unlock(s);
        return NVTX_SERVICE_BUSY;
    }
    s->dispatching = 1;
    service_unlock(s);

    while (dispatched < max_deliveries) {
        struct service_delivery item;
        uint32_t slot = NVTX_SERVICE_MAX_DELIVERIES;
        service_lock(s);
        for (uint32_t i = 0; i < NVTX_SERVICE_MAX_DELIVERIES; ++i) {
            if (s->deliveries[i].used) {
                slot = i;
                break;
            }
        }
        if (slot == NVTX_SERVICE_MAX_DELIVERIES) {
            s->dispatching = 0;
            service_unlock(s);
            break;
        }
        item = s->deliveries[slot];
        memset(&s->deliveries[slot], 0, sizeof(s->deliveries[slot]));
        if (s->delivery_count)
            --s->delivery_count;
        service_unlock(s);

        item.callback(item.context, item.channel_name, item.provider_guid,
                      item.event_id, item.version, item.level, item.task,
                      item.opcode, item.keywords, &item.record);
        memset(&item, 0, sizeof(item));
        ++dispatched;
    }

    service_lock(s);
    s->dispatching = 0;
    uint32_t remaining = s->delivery_count;
    service_unlock(s);
    if (out_dispatched)
        *out_dispatched = dispatched;
    return remaining ? NVTX_SERVICE_PENDING : NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_unsubscribe(
    NVTX_SERVICE *s, uint64_t principal, uint32_t subscription)
{
    char channel_name[SERVICE_NAME_BYTES];
    uint64_t owner = 0;
    uint32_t index = NVTX_SERVICE_MAX_SINKS;
    if (!s || subscription == 0)
        return NVTX_SERVICE_INVALID;
    service_lock(s);
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_SINKS; ++i) {
        if (s->sinks[i].used && s->sinks[i].id == subscription) {
            index = i;
            owner = s->sinks[i].principal;
            (void)copy_string(channel_name, sizeof(channel_name),
                              s->sinks[i].channel_name);
            break;
        }
    }
    service_unlock(s);
    if (index == NVTX_SERVICE_MAX_SINKS)
        return NVTX_SERVICE_NOT_FOUND;
    if (owner != principal &&
        !authorized(s, principal, NVTX_ACTION_CONFIGURE, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (!s->sinks[index].used || s->sinks[index].id != subscription) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    memset(&s->sinks[index], 0, sizeof(s->sinks[index]));
    service_unlock(s);
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_forward_pending(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    uint32_t after_sequence, uint32_t max_records,
    nvtx_service_forward_fn callback, void *context,
    uint32_t *out_last_sequence, uint32_t *out_forwarded)
{
    struct service_channel channel;
    struct nvtx_record_resolved *records;
    uint32_t count = 0, forwarded = 0, last = after_sequence;
    int callback_failed = 0;
    if (!s || !channel_name || !callback || !out_last_sequence ||
        !out_forwarded || max_records == 0 || max_records > 4096)
        return NVTX_SERVICE_INVALID;
    *out_last_sequence = after_sequence;
    *out_forwarded = 0;
    if (!authorized(s, principal, NVTX_ACTION_FORWARD, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    if (ch->flags & NVTX_CHANNEL_NO_REMOTE) {
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001", "Remote forwarding denied by channel policy", 0);
        return NVTX_SERVICE_DENIED;
    }
    channel = *ch;
    service_unlock(s);

    records = (struct nvtx_record_resolved *)calloc(
        max_records, sizeof(*records));
    if (!records)
        return NVTX_SERVICE_FULL;
    nvtx_query_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    filter.after_sequence = after_sequence;
    filter.max_results = max_records;
    service_lock(s);
    enum nvtx_status st = nvtx_query_events(channel.logger, &filter, records,
                                             max_records, &count);
    service_unlock(s);
    if (st != NVTX_STATUS_SUCCESS && st != NVTX_STATUS_NOT_FOUND) {
        service_lock(s);
        ++s->stats.forwarding_failures;
        if (service_is_integrity_error(st))
            ++s->stats.storage_failures;
        service_unlock(s);
        service_audit(s, "EVLG0007",
            service_is_integrity_error(st) ?
            "Authenticated log integrity failure blocked remote forwarding" :
            "Storage read failure blocked remote forwarding", 0);
        free(records);
        return service_is_integrity_error(st) ?
            NVTX_SERVICE_INTEGRITY_ERROR : NVTX_SERVICE_STORAGE_ERROR;
    }
    for (uint32_t i = 0; i < count; ++i) {
        struct nvtx_record_resolved *r = &records[i];
        struct service_event_definition definition;
        int have_definition = 0;
        service_lock(s);
        struct service_event_definition *e = find_event_record_code(s, r->base.event_code);
        if (e) {
            definition = *e;
            have_definition = 1;
        }
        service_unlock(s);
        if (!have_definition ||
            (definition.flags & (NVTX_EVENT_NO_FORWARD | NVTX_EVENT_SENSITIVE))) {
            last = r->base.sequence;
            continue;
        }
        int redact_record = service_record_needs_redaction(s, principal,
                                                            &definition, r);
        if (redact_record < 0) {
            service_lock(s);
            ++s->stats.forwarding_failures;
            service_unlock(s);
            service_audit(s, "EVLG0008",
                "Forwarding redaction policy failed closed", 0);
            free(records);
            return NVTX_SERVICE_POLICY_ERROR;
        }
        struct nvtx_record_resolved safe_record;
        const struct nvtx_record_resolved *send_record = r;
        if (redact_record > 0) {
            safe_record = *r;
            service_redact_record(&safe_record);
            send_record = &safe_record;
        }
        if (callback(context, channel_name, definition.provider_guid,
                     definition.event_id, definition.version, definition.level,
                     definition.task, definition.opcode,
                     definition.keywords, send_record) != 0) {
            callback_failed = 1;
            break;
        }
        last = r->base.sequence;
        ++forwarded;
    }
    free(records);
    *out_last_sequence = last;
    *out_forwarded = forwarded;
    service_lock(s);
    s->stats.forwarded += forwarded;
    if (callback_failed)
        ++s->stats.forwarding_failures;
    service_unlock(s);
    if (callback_failed)
        service_audit(s, "EVLG0004", "Remote event sink failed; resume from last acknowledged sequence", 0);
    return callback_failed ? NVTX_SERVICE_FORWARD_ERROR : NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_export_records(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    uint32_t after_sequence, uint32_t max_records,
    nvtx_service_forward_fn callback, void *context,
    uint32_t *out_last_sequence, uint32_t *out_exported)
{
    struct service_channel channel;
    struct nvtx_record_resolved *records;
    uint32_t count = 0, exported = 0, last = after_sequence;
    int callback_failed = 0;
    if (!s || !channel_name || !callback || !out_last_sequence ||
        !out_exported || max_records == 0 || max_records > 4096)
        return NVTX_SERVICE_INVALID;
    *out_last_sequence = after_sequence;
    *out_exported = 0;
    if (!authorized(s, principal, NVTX_ACTION_EXPORT, channel_name)) {
        service_lock(s);
        ++s->stats.denied;
        service_unlock(s);
        service_audit(s, "EVLG0001", "Event channel export denied by access policy", 0);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    struct service_channel *ch = find_channel(s, channel_name);
    if (!ch) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    channel = *ch;
    service_unlock(s);

    records = (struct nvtx_record_resolved *)calloc(
        max_records, sizeof(*records));
    if (!records)
        return NVTX_SERVICE_FULL;
    nvtx_query_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    filter.after_sequence = after_sequence;
    filter.max_results = max_records;
    service_lock(s);
    enum nvtx_status st = nvtx_query_events(channel.logger, &filter,
        records, max_records, &count);
    service_unlock(s);
    if (st != NVTX_STATUS_SUCCESS && st != NVTX_STATUS_NOT_FOUND) {
        service_lock(s);
        ++s->stats.export_failures;
        if (service_is_integrity_error(st))
            ++s->stats.storage_failures;
        service_unlock(s);
        service_audit(s, "EVLG0007",
            service_is_integrity_error(st) ?
            "Authenticated log integrity failure blocked event export" :
            "Storage read failure blocked event export", 0);
        free(records);
        return service_is_integrity_error(st) ?
            NVTX_SERVICE_INTEGRITY_ERROR : NVTX_SERVICE_STORAGE_ERROR;
    }

    for (uint32_t i = 0; i < count; ++i) {
        struct service_event_definition definition;
        int have_definition = 0;
        service_lock(s);
        struct service_event_definition *e =
            find_event_record_code(s, records[i].base.event_code);
        if (e) {
            definition = *e;
            have_definition = 1;
        }
        service_unlock(s);
        if (!have_definition ||
            (definition.flags & NVTX_EVENT_SENSITIVE)) {
            last = records[i].base.sequence;
            continue;
        }
        int redact_record = service_record_needs_redaction(s, principal,
            &definition, &records[i]);
        if (redact_record < 0) {
            service_lock(s);
            ++s->stats.export_failures;
            service_unlock(s);
            service_audit(s, "EVLG0008",
                "Export redaction policy failed closed", 0);
            free(records);
            return NVTX_SERVICE_POLICY_ERROR;
        }
        struct nvtx_record_resolved safe_record;
        const struct nvtx_record_resolved *export_record = &records[i];
        if (redact_record > 0) {
            safe_record = records[i];
            service_redact_record(&safe_record);
            export_record = &safe_record;
        }
        if (callback(context, channel_name, definition.provider_guid,
                     definition.event_id, definition.version, definition.level,
                     definition.task, definition.opcode,
                     definition.keywords, export_record) != 0) {
            callback_failed = 1;
            break;
        }
        last = records[i].base.sequence;
        ++exported;
    }
    free(records);
    *out_last_sequence = last;
    *out_exported = exported;
    service_lock(s);
    s->stats.exported += exported;
    if (callback_failed)
        ++s->stats.export_failures;
    service_unlock(s);
    if (callback_failed) {
        service_audit(s, "EVLG0010",
            "Event export sink failed; resume from last acknowledged sequence", 0);
        return NVTX_SERVICE_EXPORT_ERROR;
    }
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_list_providers(
    NVTX_SERVICE *s, uint64_t principal,
    nvtx_provider_info *results, uint32_t capacity, uint32_t *out_count)
{
    if (!s || !results || capacity == 0 || !out_count)
        return NVTX_SERVICE_INVALID;
    *out_count = 0;
    if (!authorized(s, principal, NVTX_ACTION_READ, NULL)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    uint32_t count = 0;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_PROVIDERS; ++i) {
        if (!s->providers[i].used)
            continue;
        if (count == capacity) {
            service_unlock(s);
            *out_count = count;
            return NVTX_SERVICE_FULL;
        }
        (void)copy_string(results[count].guid, sizeof(results[count].guid),
                          s->providers[i].guid);
        (void)copy_string(results[count].name, sizeof(results[count].name),
                          s->providers[i].name);
        results[count].flags = s->providers[i].flags;
        ++count;
    }
    service_unlock(s);
    *out_count = count;
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_list_channels(
    NVTX_SERVICE *s, uint64_t principal,
    nvtx_channel_info *results, uint32_t capacity, uint32_t *out_count)
{
    if (!s || !results || capacity == 0 || !out_count)
        return NVTX_SERVICE_INVALID;
    *out_count = 0;
    if (!authorized(s, principal, NVTX_ACTION_READ, NULL)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    uint32_t count = 0;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_CHANNELS; ++i) {
        const struct service_channel *ch = &s->channels[i];
        if (!ch->used)
            continue;
        if (count == capacity) {
            service_unlock(s);
            *out_count = count;
            return NVTX_SERVICE_FULL;
        }
        nvtx_channel_info *out = &results[count++];
        memset(out, 0, sizeof(*out));
        (void)copy_string(out->name, sizeof(out->name), ch->name);
        out->flags = ch->flags;
        out->severity_mask = ch->severity_mask;
        out->max_archives = ch->max_archives;
        out->max_file_size = ch->rotation.max_file_size;
        out->max_records = ch->rotation.max_records;
        out->max_age_seconds = ch->rotation.max_age_seconds;
    }
    service_unlock(s);
    *out_count = count;
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_list_events(
    NVTX_SERVICE *s, uint64_t principal, const char *channel_name,
    nvtx_event_info *results, uint32_t capacity, uint32_t *out_count)
{
    if (!s || !results || capacity == 0 || !out_count)
        return NVTX_SERVICE_INVALID;
    *out_count = 0;
    if (!authorized(s, principal, NVTX_ACTION_READ, channel_name)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    if (channel_name && !find_channel(s, channel_name)) {
        service_unlock(s);
        return NVTX_SERVICE_NOT_FOUND;
    }
    uint32_t count = 0;
    for (uint32_t i = 0; i < NVTX_SERVICE_MAX_EVENTS; ++i) {
        const struct service_event_definition *e = &s->events[i];
        if (!e->used || (channel_name &&
            strcmp(e->channel_name, channel_name) != 0))
            continue;
        if (count == capacity) {
            service_unlock(s);
            *out_count = count;
            return NVTX_SERVICE_FULL;
        }
        nvtx_event_info *out = &results[count++];
        memset(out, 0, sizeof(*out));
        (void)copy_string(out->provider_guid, sizeof(out->provider_guid),
                          e->provider_guid);
        (void)copy_string(out->channel_name, sizeof(out->channel_name),
                          e->channel_name);
        (void)copy_string(out->event_code, sizeof(out->event_code),
                          e->event_code);
        (void)copy_string(out->component, sizeof(out->component), e->component);
        (void)copy_string(out->source, sizeof(out->source), e->source);
        (void)copy_string(out->task_name, sizeof(out->task_name), e->task_name);
        (void)copy_string(out->message_template,
                          sizeof(out->message_template), e->message_template);
        out->event_id = e->event_id;
        out->task = e->task;
        out->version = e->version;
        out->level = e->level;
        out->opcode = e->opcode;
        out->keywords = e->keywords;
        out->error_code = e->error_code;
        out->flags = e->flags;
        out->rate_per_minute = e->rate_per_minute;
    }
    service_unlock(s);
    *out_count = count;
    return NVTX_SERVICE_SUCCESS;
}

enum nvtx_service_status nvtx_service_get_stats(
    NVTX_SERVICE *s, uint64_t principal, nvtx_service_stats *out_stats)
{
    if (!s || !out_stats)
        return NVTX_SERVICE_INVALID;
    if (!authorized(s, principal, NVTX_ACTION_READ, NULL)) {
        service_count_denied(s);
        return NVTX_SERVICE_DENIED;
    }
    service_lock(s);
    refresh_stats_locked(s);
    *out_stats = s->stats;
    service_unlock(s);
    return NVTX_SERVICE_SUCCESS;
}
