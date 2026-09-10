/**
 * nlog_ring.c - NLOG Ring Buffer Operations
 *
 * Lock-free ring buffer operations for log entry storage.
 */

#include "nlog/nlog.h"
#include <string.h>


void nlog_entry_init(NLOG_ENTRY *entry, uint32_t level, uint32_t flags,
                     const char *component, const char *source,
                     const char *message) {
    if (!entry) return;

    memset(entry, 0, sizeof(NLOG_ENTRY));
    entry->level = level;
    entry->flags = flags;

    if (component) {
        strncpy(entry->component, component, sizeof(entry->component) - 1);
        entry->component[sizeof(entry->component) - 1] = '\0';
    }

    if (source) {
        strncpy(entry->source, source, sizeof(entry->source) - 1);
        entry->source[sizeof(entry->source) - 1] = '\0';
    }

    if (message) {
        entry->message_length = strlen(message);
        if (entry->message_length > NLOG_MAX_MESSAGE)
            entry->message_length = NLOG_MAX_MESSAGE;
    }
}

uint32_t nlog_entry_size(const NLOG_ENTRY *entry) {
    if (!entry) return 0;
    return sizeof(NLOG_ENTRY) + entry->message_length;
}

int nlog_entry_matches_filter(const NLOG_ENTRY *entry,
                               const NLOG_FILTER *filter) {
    if (!entry || !filter || !filter->enabled) return 0;
    if (strcmp(entry->component, filter->component_name) != 0) return 0;
    if (entry->level < filter->min_level) return 0;
    if (filter->max_level > 0 && entry->level > filter->max_level) return 0;
    return 1;
}
