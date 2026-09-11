/**
 * nbdrv_common.h - Shared types between driver and kernel
 *
 * Defines request/status/structure types used by both the driver
 * and the kernel. Drivers never include NVTX or log headers directly.
 * All logging goes through kernel-provided function pointers.
 */

#ifndef NBDRV_COMMON_H
#define NBDRV_COMMON_H

#include <stdint.h>


/* ================================================================
 *  NBDrv ABI Version
 * ================================================================ */

#define NBDRV_ABI_VERSION_MAJOR  2
#define NBDRV_ABI_VERSION_MINOR  0


/* ================================================================
 *  Status Codes
 * ================================================================ */

typedef enum {
    NB_STATUS_SUCCESS              = 0,
    NB_STATUS_PENDING              = 1,
    NB_STATUS_ERROR                = 2,
    NB_STATUS_INVALID_PARAMETER    = 3,
    NB_STATUS_INSUFFICIENT_RESOURCES = 4,
    NB_STATUS_BUFFER_TOO_SMALL     = 5,
    NB_STATUS_NOT_SUPPORTED        = 6,
    NB_STATUS_CANCELLED            = 7,
    NB_STATUS_DEVICE_BUSY          = 8,
    NB_STATUS_IO_TIMEOUT           = 9,
    NB_STATUS_NOT_FOUND            = 10,
    NB_STATUS_ALREADY_EXISTS       = 11,
    NB_STATUS_ACCESS_DENIED        = 12,
    NB_STATUS_RESET_IN_PROGRESS    = 13,
    NB_STATUS_MORE_DATA            = 14,
    NB_STATUS_NO_SUCH_DEVICE       = 15,
    NB_STATUS_DEVICE_ERROR         = 16,
    NB_STATUS_NO_MEDIA             = 17,
    NB_STATUS_MEDIA_CHANGED        = 18,
    NB_STATUS_END_OF_FILE          = 19,
    NB_STATUS_VERIFY_FAILED        = 20,
    NB_STATUS_WRITE_PROTECTED      = 21,
    NB_STATUS_RETRY                = 22,
    NB_STATUS_NO_SUCH_DRIVER       = 23,
    NB_STATUS_DEPENDENCY_MISSING   = 24,
    NB_STATUS_CIRCULAR_DEPENDENCY  = 25
} NB_STATUS;


/* ================================================================
 *  IRP Major Functions
 * ================================================================ */

typedef enum {
    NB_IRP_MJ_CREATE            = 0x00,
    NB_IRP_MJ_CLOSE             = 0x01,
    NB_IRP_MJ_READ              = 0x02,
    NB_IRP_MJ_WRITE             = 0x03,
    NB_IRP_MJ_DEVICE_CONTROL    = 0x04,
    NB_IRP_MJ_INTERNAL_DEVICE_CONTROL = 0x05,
    NB_IRP_MJ_PNP               = 0x06,
    NB_IRP_MJ_POWER             = 0x07,
    NB_IRP_MJ_MAXIMUM_FUNCTION  = 0x08
} NB_IRP_MJ;


/* ================================================================
 *  PnP Minor Functions
 * ================================================================ */

typedef enum {
    NB_PNP_MN_START_DEVICE       = 0x00,
    NB_PNP_MN_STOP_DEVICE        = 0x01,
    NB_PNP_MN_REMOVE_DEVICE      = 0x02,
    NB_PNP_MN_QUERY_CAPABILITIES = 0x03,
    NB_PNP_MN_QUERY_ID           = 0x04,
    NB_PNP_MN_QUERY_RESOURCE_REQUIREMENTS = 0x05,
    NB_PNP_MN_FILTER_RESOURCE_REQUIREMENTS = 0x06,
    NB_PNP_MN_SURPRISE_REMOVAL   = 0x07,
    NB_PNP_MN_MAXIMUM            = 0x08
} NB_PNP_MINOR;


/* ================================================================
 *  Power States
 * ================================================================ */

typedef enum {
    NB_POWER_D0 = 0,
    NB_POWER_D1 = 1,
    NB_POWER_D2 = 2,
    NB_POWER_D3 = 3
} NB_POWER_STATE;


/* ================================================================
 *  Power Minor Functions
 * ================================================================ */

typedef enum {
    NB_POWER_MN_SET_POWER_STATE   = 0x00,
    NB_POWER_MN_QUERY_POWER_STATE = 0x01,
    NB_POWER_MN_MAXIMUM           = 0x02
} NB_POWER_MINOR;


/* ================================================================
 *  DMA Status
 * ================================================================ */

typedef enum {
    NB_DMA_STATUS_IDLE    = 0,
    NB_DMA_STATUS_ACTIVE  = 1,
    NB_DMA_STATUS_ERROR   = 2,
    NB_DMA_STATUS_DONE    = 3
} NB_DMA_STATUS;


/* ================================================================
 *  Device Node States (PnP)
 * ================================================================ */

typedef enum {
    NB_DEVNODE_STATE_UNKNOWN      = 0,
    NB_DEVNODE_STATE_CREATED      = 1,
    NB_DEVNODE_STATE_ENUMERATED   = 2,
    NB_DEVNODE_STATE_ASSIGNING    = 3,
    NB_DEVNODE_STATE_STARTING     = 4,
    NB_DEVNODE_STATE_STARTED      = 5,
    NB_DEVNODE_STATE_STOPPING     = 6,
    NB_DEVNODE_STATE_STOPPED      = 7,
    NB_DEVNODE_STATE_REMOVING     = 8,
    NB_DEVNODE_STATE_REMOVED      = 9,
    NB_DEVNODE_STATE_SURPRISE_REMOVED = 10
} NB_DEVNODE_STATE;


/* ================================================================
 *  Driver Roles
 * ================================================================ */

typedef enum {
    NB_DRIVER_ROLE_BUS       = 0,
    NB_DRIVER_ROLE_FUNCTION  = 1,
    NB_DRIVER_ROLE_FILTER    = 2
} NB_DRIVER_ROLE;


/* ================================================================
 *  Device Stack Position
 * ================================================================ */

typedef enum {
    NB_STACK_POSITION_PDO           = 0,
    NB_STACK_POSITION_FDO           = 1,
    NB_STACK_POSITION_LOWER_FILTER  = 2,
    NB_STACK_POSITION_UPPER_FILTER  = 3
} NB_STACK_POSITION;


/* ================================================================
 *  Resource Types
 * ================================================================ */

typedef enum {
    NB_RESOURCE_MEMORY  = 0,
    NB_RESOURCE_PORT    = 1,
    NB_RESOURCE_IRQ     = 2,
    NB_RESOURCE_DMA     = 3,
    NB_RESOURCE_MSI     = 4,
    NB_RESOURCE_MSIX    = 5
} NB_RESOURCE_TYPE;


/* ================================================================
 *  Lock (spinlock)
 * ================================================================ */

typedef struct _NB_LOCK {
    volatile int state;
    uint32_t     owner;
    uint32_t     recursion;
} NB_LOCK;


/* ================================================================
 *  Reference Count
 * ================================================================ */

typedef struct _NB_REF_COUNT {
    volatile int32_t count;
    NB_LOCK          lock;
} NB_REF_COUNT;


/* ================================================================
 *  Resource Descriptor
 * ================================================================ */

typedef struct _NB_RESOURCE {
    NB_RESOURCE_TYPE type;
    uint64_t         base;
    uint64_t         length;
    uint32_t         flags;
    uint32_t         vector;
} NB_RESOURCE;


/* ================================================================
 *  Device Capabilities
 * ================================================================ */

typedef struct _NB_DEVICE_CAPABILITIES {
    uint32_t address_bits;
    uint32_t vector_bits;
    uint32_t alignment;
    uint32_t bus_master      : 1;
    uint32_t io_port         : 1;
    uint32_t memory_mapped   : 1;
    uint32_t dma_32bit       : 1;
    uint32_t dma_64bit       : 1;
    uint32_t interrupt_capable : 1;
    uint32_t power_manageable : 1;
    uint32_t removable       : 1;
    uint32_t ejectable       : 1;
    uint32_t surprise_removable : 1;
} NB_DEVICE_CAPABILITIES;


/* ================================================================
 *  Hardware ID (for PnP matching)
 * ================================================================ */

#define NB_MAX_HARDWARE_ID_LEN   256
#define NB_MAX_COMPAT_ID_LEN     256
#define NB_MAX_INSTANCE_ID_LEN   64


/* ================================================================
 *  I/O Request (IRP)
 * ================================================================ */

typedef struct _NB_REQUEST {
    uint32_t               id;
    NB_IRP_MJ              major_function;
    uint32_t               minor_function;
    NB_STATUS              status;
    void                  *buffer;
    uint32_t               buffer_length;
    uint32_t               bytes_transferred;
    void                  *device_object;
    void                  *driver_object;
    void                  *user_context;
    uint32_t               io_control_code;
    int                    pending;
    int                    cancelled;
    int                    completed;
    uint64_t               offset;
    uint64_t               timestamp;
    NB_LOCK                lock;
    struct _NB_REQUEST    *stack_next;
    struct _NB_DEVICE_OBJECT *target_device;
    int                    stack_position;
    uint32_t               ref_count;
} NB_REQUEST;


/* ================================================================
 *  Dispatch Routine Signature
 * ================================================================ */

struct _NB_DEVICE_OBJECT;
struct _NB_DRIVER_OBJECT;

typedef NB_STATUS (*NB_DISPATCH_ROUTINE)(
    struct _NB_DEVICE_OBJECT *device,
    struct _NB_REQUEST       *request
);


/* ================================================================
 *  Dispatch Table
 * ================================================================ */

typedef struct _NB_DISPATCH_TABLE {
    NB_DISPATCH_ROUTINE create;
    NB_DISPATCH_ROUTINE close;
    NB_DISPATCH_ROUTINE read;
    NB_DISPATCH_ROUTINE write;
    NB_DISPATCH_ROUTINE device_control;
    NB_DISPATCH_ROUTINE internal_device_control;
    NB_DISPATCH_ROUTINE pnp;
    NB_DISPATCH_ROUTINE power;
} NB_DISPATCH_TABLE;


/* ================================================================
 *  DMA Descriptor (scatter-gather)
 * ================================================================ */

typedef struct _NB_DMA_DESCRIPTOR {
    void        *virtual_address;
    uint64_t     physical_address;
    uint32_t     length;
    NB_DMA_STATUS status;
} NB_DMA_DESCRIPTOR;


/* ================================================================
 *  Ring Buffer
 * ================================================================ */

typedef struct _NB_RING_BUFFER {
    uint8_t     *buffer;
    uint32_t     capacity;
    uint32_t     head;
    uint32_t     tail;
    uint32_t     count;
} NB_RING_BUFFER;


/* ================================================================
 *  Timer
 * ================================================================ */

typedef void (*NB_TIMER_CALLBACK)(void *context);

typedef struct _NB_TIMER {
    NB_TIMER_CALLBACK callback;
    void              *context;
    uint64_t           interval_us;
    uint64_t           last_fire;
    int                active;
    int                periodic;
} NB_TIMER;


/* ================================================================
 *  Work Item (deferred procedure)
 * ================================================================ */

typedef void (*NB_WORK_ITEM_ROUTINE)(void *context);

typedef struct _NB_WORK_ITEM {
    NB_WORK_ITEM_ROUTINE routine;
    void                *context;
    int                  queued;
} NB_WORK_ITEM;


#endif /* NBDRV_COMMON_H */
