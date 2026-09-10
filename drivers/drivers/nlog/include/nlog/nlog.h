/**
 * nlog.h - NLOG Logging Driver
 *
 * Provides structured logging services for all nbdrv drivers.
 * Captures, filters, and routes log messages from kernel and
 * driver subsystems to various output targets.
 */

#ifndef NBDRV_NLOG_H
#define NBDRV_NLOG_H

#include "nbdrv.h"

#define NLOG_DRIVER_NAME    "nlog"
#define NLOG_VERSION_MAJOR  1
#define NLOG_VERSION_MINOR  0

#define NLOG_MAX_ENTRIES    8192
#define NLOG_MAX_COMPONENTS 32
#define NLOG_MAX_MESSAGE    512
#define NLOG_BUFFER_SIZE    (NLOG_MAX_ENTRIES * 64)

/* Log levels (matches NB_LOG_INFO/WARN/ERROR) */
#define NLOG_LEVEL_DEBUG    0
#define NLOG_LEVEL_INFO     1
#define NLOG_LEVEL_WARN     2
#define NLOG_LEVEL_ERROR    3
#define NLOG_LEVEL_CRITICAL 4
#define NLOG_LEVEL_DISABLED 5

/* Log entry flags */
#define NLOG_FLAG_KERNEL    0x0001
#define NLOG_FLAG_DRIVER    0x0002
#define NLOG_FLAG_SYSTEM    0x0004
#define NLOG_FLAG_USER      0x0008
#define NLOG_FLAG_TIMESTAMP 0x0010
#define NLOG_FLAG_SEQUENCE  0x0020

/* Output target types */
#define NLOG_TARGET_CONSOLE     0x0001
#define NLOG_TARGET_FILE        0x0002
#define NLOG_TARGET_MEMORY      0x0004
#define NLOG_TARGET_SERIAL      0x0008
#define NLOG_TARGET_CALLBACK    0x0010
#define NLOG_TARGET_RING_BUFFER 0x0020

/* IOCTL codes */
#define NLOG_IOCTL_SET_LEVEL        0x80020000
#define NLOG_IOCTL_GET_LEVEL        0x80020004
#define NLOG_IOCTL_SET_MASK         0x80020008
#define NLOG_IOCTL_GET_MASK         0x8002000C
#define NLOG_IOCTL_FLUSH            0x80020010
#define NLOG_IOCTL_GET_BUFFER       0x80020014
#define NLOG_IOCTL_CLEAR_BUFFER     0x80020018
#define NLOG_IOCTL_ADD_FILTER       0x8002001C
#define NLOG_IOCTL_REMOVE_FILTER    0x80020020
#define NLOG_IOCTL_SET_OUTPUT       0x80020024
#define NLOG_IOCTL_GET_STATISTICS   0x80020028
#define NLOG_IOCTL_REGISTER_CALLBACK 0x8002002C

#pragma pack(push, 1)

/* Log entry header (64 bytes) */
typedef struct _NLOG_ENTRY {
    uint64_t timestamp;         /* Microseconds since epoch */
    uint64_t sequence;          /* Monotonic sequence number */
    uint32_t level;             /* Log level */
    uint32_t flags;             /* Entry flags */
    uint32_t component_id;      /* Source component index */
    uint32_t source_line;       /* Source line number */
    uint32_t message_length;    /* Message length in bytes */
    uint32_t padding;           /* Alignment padding */
    char     component[16];     /* Component name (null-terminated) */
    char     source[32];        /* Source file/function (null-terminated) */
} NLOG_ENTRY;

/* Log statistics */
typedef struct _NLOG_STATISTICS {
    uint64_t total_entries;
    uint64_t dropped_entries;
    uint32_t current_entries;
    uint32_t buffer_usage;      /* Percentage * 100 */
    uint32_t level_counts[5];   /* Per-level counters */
    uint32_t component_count;
} NLOG_STATISTICS;

/* Component filter */
typedef struct _NLOG_FILTER {
    uint32_t component_id;
    char     component_name[16];
    uint32_t min_level;
    uint32_t max_level;
    uint32_t flags;
    int      enabled;
} NLOG_FILTER;

/* Output configuration */
typedef struct _NLOG_OUTPUT_CONFIG {
    uint32_t target_type;
    uint32_t flags;
    uint32_t buffer_size;
    void    *callback;
    char     file_path[260];
} NLOG_OUTPUT_CONFIG;

/* IOCTL input/output structures */
typedef struct _NLOG_LEVEL_INPUT {
    uint32_t level;
} NLOG_LEVEL_INPUT;

typedef struct _NLOG_MASK_INPUT {
    uint32_t component_id;
    uint32_t mask;
} NLOG_MASK_INPUT;

typedef struct _NLOG_FILTER_INPUT {
    char     component_name[16];
    uint32_t min_level;
    uint32_t max_level;
    uint32_t flags;
} NLOG_FILTER_INPUT;

typedef struct _NLOG_BUFFER_OUTPUT {
    uint32_t entry_count;
    uint32_t buffer_size;
    uint8_t  data[NLOG_BUFFER_SIZE];
} NLOG_BUFFER_OUTPUT;

#pragma pack(pop)

/* In-memory ring buffer for log entries */
typedef struct _NLOG_RING {
    NLOG_ENTRY             *entries;
    uint32_t                capacity;
    uint32_t                head;
    uint32_t                tail;
    uint32_t                count;
    uint64_t                next_sequence;
    NB_LOCK                 lock;
} NLOG_RING;

/* Component registry */
typedef struct _NLOG_COMPONENT {
    char     name[16];
    uint32_t id;
    uint32_t level;
    uint32_t flags;
    int      active;
} NLOG_COMPONENT;

/* Driver extension */
typedef struct _NLOG_DRIVER_EXT {
    NLOG_RING               ring;
    NLOG_COMPONENT          components[NLOG_MAX_COMPONENTS];
    uint32_t                component_count;
    NLOG_FILTER             filters[NLOG_MAX_COMPONENTS];
    uint32_t                filter_count;
    NLOG_OUTPUT_CONFIG      output;
    NLOG_STATISTICS         stats;
    uint32_t                global_level;
    uint32_t                global_flags;
    NB_KERNEL_IFACE        *kernel;
    NB_DEVICE_OBJECT       *device;
} NLOG_DRIVER_EXT;

/* Device extension */
typedef struct _NLOG_DEVICE_EXT {
    NLOG_DRIVER_EXT        *driver_ext;
    NLOG_RING              *ring;
} NLOG_DEVICE_EXT;

#endif /* NBDRV_NLOG_H */
