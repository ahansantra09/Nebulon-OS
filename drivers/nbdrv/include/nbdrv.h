/**
 * nbdrv.h - Nebulon Driver Framework Public API
 *
 * Provides WDF-style driver/device/request lifecycle.
 * Drivers talk to kernel via NB_KERNEL_IFACE function pointers.
 * No direct NVTX — logging goes through nlog driver.
 *
 * Architecture v2 adds:
 * - Device Stack (PDO/FDO/Filter layers)
 * - I/O Manager (request routing through device stacks)
 * - PnP Manager (device enumeration, matching, binding)
 * - Driver Registry (loaded driver tracking, dependency management)
 * - Reference counting for driver/device objects
 */

#ifndef NBDRV_H
#define NBDRV_H

#include "nbdrv_common.h"


/* ================================================================
 *  Forward declarations
 * ================================================================ */

typedef struct _NB_DRIVER_OBJECT    NB_DRIVER_OBJECT;
typedef struct _NB_DEVICE_OBJECT    NB_DEVICE_OBJECT;
typedef struct _NB_DEVICE_NODE      NB_DEVICE_NODE;
typedef struct _NB_DEVICE_STACK     NB_DEVICE_STACK;
typedef struct _NB_REQUEST_QUEUE    NB_REQUEST_QUEUE;
typedef struct _NB_INTERRUPT        NB_INTERRUPT;
typedef struct _NB_DMA_ENGINE       NB_DMA_ENGINE;
typedef struct _NB_DRIVER_REGISTRY  NB_DRIVER_REGISTRY;
typedef struct _NB_PNP_MANAGER      NB_PNP_MANAGER;
typedef struct _NB_IO_MANAGER       NB_IO_MANAGER;


/* ================================================================
 *  Kernel Interface (provided by kernel at load time)
 *
 *  NULL pointer = service not available.
 *  Drivers MUST check the size field before accessing
 *  fields beyond what their ABI version knows about.
 * ================================================================ */

typedef struct _NB_KERNEL_IFACE {

    uint32_t iface_size;

    /* Logging */
    void (*log)(uint32_t level, const char *component,
                const char *source, const char *message);

    /* Memory */
    void *(*alloc_pool)(uint32_t size);
    void *(*alloc_zero_pool)(uint32_t size);
    void  (*free_pool)(void *ptr);

    /* Lock */
    void (*acquire_lock)(NB_LOCK *lock);
    void (*release_lock)(NB_LOCK *lock);

    /* Timer */
    void *(*create_timer)(void (*cb)(void*), void *ctx,
                          uint64_t interval_us, int periodic);
    void  (*start_timer)(void *timer);
    void  (*stop_timer)(void *timer);
    void  (*destroy_timer)(void *timer);

    /* Work items */
    void *(*queue_work_item)(void (*routine)(void*), void *ctx);
    void  (*cancel_work_item)(void *item);

    /* DMA */
    void *(*map_dma)(uint64_t physical, uint32_t length);
    void  (*unmap_dma)(void *virtual_addr, uint32_t length);

    /* Interrupt (software) */
    void *(*connect_interrupt)(uint32_t vector, void *isr, void *dpc, void *ctx);
    void  (*disconnect_interrupt)(void *handle);

    /* Time */
    uint64_t (*get_time_us)(void);

    /* Block I/O — sector-level disk access */
    NB_STATUS (*read_sectors)(uint64_t lba, uint32_t count, void *buf);
    NB_STATUS (*write_sectors)(uint64_t lba, uint32_t count, const void *buf);
    uint32_t  sector_size;
    uint64_t  partition_lba;

    /* MMIO access */
    void  (*mmio_write32)(void *virt, uint32_t value);
    uint32_t (*mmio_read32)(void *virt);
    void  (*mmio_write64)(void *virt, uint64_t value);
    uint64_t (*mmio_read64)(void *virt);
    void  (*mmio_write8)(void *virt, uint8_t value);
    uint8_t (*mmio_read8)(void *virt);

    /* I/O port access */
    void  (*io_write8)(uint16_t port, uint8_t value);
    uint8_t (*io_read8)(uint16_t port);
    void  (*io_write32)(uint16_t port, uint32_t value);
    uint32_t (*io_read32)(uint16_t port);

    /* Physical memory mapping */
    void *(*map_physical)(uint64_t physical, uint32_t size);
    void  (*unmap_physical)(void *virtual_addr, uint32_t size);

} NB_KERNEL_IFACE;


/* ================================================================
 *  Request Queue
 * ================================================================ */

struct _NB_REQUEST_QUEUE {
    NB_REQUEST          **requests;
    uint32_t              capacity;
    uint32_t              head;
    uint32_t              tail;
    uint32_t              count;
    int                   serializable;
    NB_LOCK               lock;
    NB_DEVICE_OBJECT     *device;
    NB_DISPATCH_ROUTINE   callback;
};


/* ================================================================
 *  Interrupt
 * ================================================================ */

typedef NB_STATUS (*NB_ISR_ROUTINE)(void *context);
typedef void      (*NB_DPC_ROUTINE)(void *context);

struct _NB_INTERRUPT {
    NB_ISR_ROUTINE      isr;
    NB_DPC_ROUTINE      dpc;
    void               *context;
    void               *kernel_handle;
    int                 connected;
    uint32_t            vector;
    NB_LOCK             spin_lock;
};


/* ================================================================
 *  DMA Engine
 * ================================================================ */

struct _NB_DMA_ENGINE {
    NB_DMA_DESCRIPTOR  *descriptors;
    uint32_t            descriptor_count;
    uint32_t            max_transfer_size;
    uint32_t            current_transfer;
    int                 active;
    NB_LOCK             lock;
};


/* ================================================================
 *  Device Stack Entry (one layer in the stack)
 * ================================================================ */

typedef struct _NB_DEVICE_STACK_ENTRY {
    NB_DEVICE_OBJECT               *device;
    NB_STACK_POSITION               position;
    struct _NB_DEVICE_STACK_ENTRY  *next;
    struct _NB_DEVICE_STACK_ENTRY  *prev;
    NB_DISPATCH_TABLE              *dispatch;
} NB_DEVICE_STACK_ENTRY;


/* ================================================================
 *  Device Stack
 * ================================================================ */

struct _NB_DEVICE_STACK {
    NB_DEVICE_STACK_ENTRY  *top;
    NB_DEVICE_STACK_ENTRY  *bottom;
    uint32_t                depth;
    NB_LOCK                 lock;
};


/* ================================================================
 *  Device Node (PnP device tree node)
 * ================================================================ */

struct _NB_DEVICE_NODE {
    char                     hardware_id[NB_MAX_HARDWARE_ID_LEN];
    char                     compatible_id[NB_MAX_COMPAT_ID_LEN];
    char                     instance_id[NB_MAX_INSTANCE_ID_LEN];
    NB_DEVNODE_STATE         state;
    NB_DEVICE_OBJECT        *device;
    NB_DRIVER_OBJECT        *driver;
    NB_DEVICE_NODE          *parent;
    NB_DEVICE_NODE          *child;
    NB_DEVICE_NODE          *sibling;
    NB_RESOURCE              resources[16];
    uint32_t                 resource_count;
    NB_DEVICE_CAPABILITIES   capabilities;
    NB_REF_COUNT             ref_count;
    NB_LOCK                  lock;
};


/* ================================================================
 *  Device Object
 * ================================================================ */

struct _NB_DEVICE_OBJECT {
    char                     name[64];
    uint32_t                 device_id;
    NB_DISPATCH_TABLE        dispatch;
    NB_REQUEST_QUEUE        *queues[NB_IRP_MJ_MAXIMUM_FUNCTION];
    NB_INTERRUPT            *interrupt;
    NB_DMA_ENGINE           *dma;
    NB_POWER_STATE           power_state;
    void                    *device_extension;
    uint32_t                 extension_size;
    struct _NB_DEVICE_OBJECT *next;
    struct _NB_DEVICE_OBJECT *parent;
    NB_DRIVER_OBJECT        *driver;
    NB_DEVICE_STACK         *stack;
    NB_DEVICE_NODE          *device_node;
    NB_REF_COUNT             ref_count;
    NB_DRIVER_ROLE           role;
    uint32_t                 flags;
};


/* ================================================================
 *  Driver Object
 * ================================================================ */

struct _NB_DRIVER_OBJECT {
    char                     name[64];
    NB_DISPATCH_TABLE        dispatch;
    NB_KERNEL_IFACE         *kernel;
    NB_DEVICE_OBJECT        *device_list;
    uint32_t                 device_count;
    void                    *driver_extension;
    uint32_t                 extension_size;
    struct _NB_DRIVER_OBJECT *stack_next;
    int                      started;
    uint32_t                 version_major;
    uint32_t                 version_minor;
    NB_DRIVER_ROLE           role;
    NB_REF_COUNT             ref_count;
    char                     dependencies[8][64];
    uint32_t                 dependency_count;
    struct _NB_DRIVER_OBJECT *dependency_drivers[8];
};


/* ================================================================
 *  Driver Registry Entry
 * ================================================================ */

typedef struct _NB_DRIVER_REGISTRY_ENTRY {
    NB_DRIVER_OBJECT            *driver;
    char                         name[64];
    uint32_t                     version_major;
    uint32_t                     version_minor;
    NB_DRIVER_ROLE               role;
    int                          loaded;
    int                          initialized;
    uint32_t                     use_count;
    struct _NB_DRIVER_REGISTRY_ENTRY *next;
} NB_DRIVER_REGISTRY_ENTRY;


/* ================================================================
 *  Driver Registry
 * ================================================================ */

struct _NB_DRIVER_REGISTRY {
    NB_DRIVER_REGISTRY_ENTRY    *entries;
    uint32_t                     count;
    uint32_t                     max_entries;
    NB_LOCK                      lock;
};


/* ================================================================
 *  PnP Manager
 * ================================================================ */

struct _NB_PNP_MANAGER {
    NB_DEVICE_NODE              *root_node;
    NB_DEVICE_NODE              *device_tree;
    uint32_t                     device_count;
    NB_DRIVER_REGISTRY         *registry;
    NB_KERNEL_IFACE             *kernel;
    NB_LOCK                      lock;
    int                          initialized;
};


/* ================================================================
 *  I/O Manager
 * ================================================================ */

struct _NB_IO_MANAGER {
    NB_PNP_MANAGER              *pnp;
    NB_DRIVER_REGISTRY          *registry;
    NB_KERNEL_IFACE             *kernel;
    NB_LOCK                      lock;
    int                          initialized;
};


/* ================================================================
 *  Driver Entry Point Signature
 * ================================================================ */

typedef NB_STATUS (*NB_DRIVER_ENTRY)(
    NB_DRIVER_OBJECT  *driver,
    NB_KERNEL_IFACE   *kernel
);


/* ================================================================
 *  Device Add Callback
 * ================================================================ */

typedef NB_STATUS (*NB_DRIVER_DEVICE_ADD)(
    NB_DRIVER_OBJECT  *driver,
    NB_DEVICE_OBJECT  *device
);


/* ================================================================
 *  API: Driver Lifecycle
 * ================================================================ */

NB_STATUS nb_driver_create(
    NB_DRIVER_OBJECT  **out_driver,
    const char         *name,
    NB_KERNEL_IFACE    *kernel,
    uint32_t            ext_size
);

NB_STATUS nb_driver_register(
    NB_DRIVER_OBJECT       *driver,
    const NB_DISPATCH_TABLE *dispatch
);

NB_STATUS nb_driver_destroy(
    NB_DRIVER_OBJECT       *driver
);

NB_STATUS nb_driver_add_dependency(
    NB_DRIVER_OBJECT       *driver,
    const char             *dep_name
);

void nb_driver_ref_init(NB_REF_COUNT *ref);
void nb_driver_ref_inc(NB_REF_COUNT *ref);
int  nb_driver_ref_dec(NB_REF_COUNT *ref);
int  nb_driver_ref_count(NB_REF_COUNT *ref);


/* ================================================================
 *  API: Device Lifecycle
 * ================================================================ */

NB_STATUS nb_device_create(
    NB_DRIVER_OBJECT   *driver,
    NB_DEVICE_OBJECT  **out_device,
    const char         *name,
    uint32_t            ext_size
);

NB_STATUS nb_device_destroy(
    NB_DEVICE_OBJECT   *device
);

NB_DEVICE_OBJECT *nb_device_find_by_id(
    NB_DRIVER_OBJECT   *driver,
    uint32_t            device_id
);

NB_DEVICE_OBJECT *nb_device_find_by_name(
    NB_DRIVER_OBJECT   *driver,
    const char         *name
);

NB_STATUS nb_device_set_parent(
    NB_DEVICE_OBJECT   *device,
    NB_DEVICE_OBJECT   *parent
);

void nb_device_ref_inc(NB_DEVICE_OBJECT *device);
int  nb_device_ref_dec(NB_DEVICE_OBJECT *device);
int  nb_device_ref_count(NB_DEVICE_OBJECT *device);


/* ================================================================
 *  API: Device Stack
 * ================================================================ */

NB_STATUS nb_stack_create(
    NB_DEVICE_STACK  **out_stack
);

NB_STATUS nb_stack_destroy(
    NB_DEVICE_STACK   *stack
);

NB_STATUS nb_stack_attach(
    NB_DEVICE_STACK   *stack,
    NB_DEVICE_OBJECT  *device,
    NB_STACK_POSITION  position
);

NB_STATUS nb_stack_detach(
    NB_DEVICE_STACK   *stack,
    NB_DEVICE_OBJECT  *device
);

NB_STATUS nb_stack_get_bottom(
    NB_DEVICE_STACK   *stack,
    NB_DEVICE_OBJECT **out_device
);

NB_STATUS nb_stack_get_top(
    NB_DEVICE_STACK   *stack,
    NB_DEVICE_OBJECT **out_device
);

NB_STATUS nb_stack_dispatch_down(
    NB_DEVICE_STACK   *stack,
    NB_REQUEST        *request,
    NB_STACK_POSITION  start
);

NB_STATUS nb_stack_dispatch_up(
    NB_DEVICE_STACK   *stack,
    NB_REQUEST        *request,
    NB_STACK_POSITION  start
);


/* ================================================================
 *  API: Device Node (PnP)
 * ================================================================ */

NB_STATUS nb_devnode_create(
    NB_DEVICE_NODE   **out_node,
    const char        *hardware_id,
    const char        *instance_id
);

NB_STATUS nb_devnode_destroy(
    NB_DEVICE_NODE    *node
);

NB_STATUS nb_devnode_set_state(
    NB_DEVICE_NODE    *node,
    NB_DEVNODE_STATE   state
);

NB_STATUS nb_devnode_add_child(
    NB_DEVICE_NODE    *parent,
    NB_DEVICE_NODE    *child
);

NB_DEVICE_NODE *nb_devnode_find_by_hardware_id(
    NB_DEVICE_NODE    *root,
    const char        *hardware_id
);

NB_STATUS nb_devnode_add_resource(
    NB_DEVICE_NODE    *node,
    const NB_RESOURCE *resource
);


/* ================================================================
 *  API: Request Queue
 * ================================================================ */

NB_STATUS nb_queue_create(
    NB_REQUEST_QUEUE  **out_queue,
    uint32_t            capacity,
    int                 serializable,
    NB_DISPATCH_ROUTINE callback,
    NB_DEVICE_OBJECT   *device
);

NB_STATUS nb_queue_destroy(
    NB_REQUEST_QUEUE   *queue
);

NB_STATUS nb_queue_insert(
    NB_REQUEST_QUEUE   *queue,
    NB_REQUEST         *request
);

NB_STATUS nb_queue_remove(
    NB_REQUEST_QUEUE   *queue,
    NB_REQUEST        **out_request
);

NB_STATUS nb_queue_cancel_all(
    NB_REQUEST_QUEUE   *queue
);

uint32_t nb_queue_count(
    NB_REQUEST_QUEUE   *queue
);


/* ================================================================
 *  API: Request
 * ================================================================ */

NB_STATUS nb_request_create(
    NB_REQUEST        **out_request,
    NB_IRP_MJ          major_function,
    void              *buffer,
    uint32_t            buffer_length
);

NB_STATUS nb_request_complete(
    NB_REQUEST         *request,
    NB_STATUS           status,
    uint32_t            bytes_transferred
);

NB_STATUS nb_request_cancel(
    NB_REQUEST         *request
);

NB_STATUS nb_request_free(
    NB_REQUEST         *request
);

NB_STATUS nb_request_forward(
    NB_REQUEST         *request,
    NB_DEVICE_OBJECT   *target
);


/* ================================================================
 *  API: Synchronous I/O
 * ================================================================ */

NB_STATUS nb_send_sync(
    NB_DEVICE_OBJECT   *device,
    NB_IRP_MJ          major_function,
    void              *buffer,
    uint32_t            buffer_length,
    uint32_t           *bytes_transferred
);

NB_STATUS nb_send_sync_ioctl(
    NB_DEVICE_OBJECT   *device,
    uint64_t            io_control_code,
    void              *in_buffer,
    uint32_t            in_length,
    void              *out_buffer,
    uint32_t            out_length,
    uint32_t           *bytes_transferred
);

NB_STATUS nb_send_sync_ioctl_to(
    NB_DEVICE_OBJECT   *device,
    NB_DEVICE_OBJECT   *target,
    uint64_t            io_control_code,
    void              *buffer,
    uint32_t            buffer_length,
    uint32_t           *bytes_transferred
);


/* ================================================================
 *  API: I/O Manager
 * ================================================================ */

NB_STATUS nb_io_manager_create(
    NB_IO_MANAGER     **out_manager,
    NB_PNP_MANAGER     *pnp,
    NB_DRIVER_REGISTRY *registry,
    NB_KERNEL_IFACE    *kernel
);

NB_STATUS nb_io_manager_destroy(
    NB_IO_MANAGER      *manager
);

NB_STATUS nb_io_manager_dispatch(
    NB_IO_MANAGER      *manager,
    NB_DEVICE_OBJECT   *device,
    NB_REQUEST         *request
);

NB_STATUS nb_io_manager_create_request(
    NB_IO_MANAGER      *manager,
    NB_REQUEST        **out_request,
    NB_IRP_MJ          major,
    void              *buffer,
    uint32_t            length
);


/* ================================================================
 *  API: Driver Registry
 * ================================================================ */

NB_STATUS nb_registry_create(
    NB_DRIVER_REGISTRY **out_registry,
    uint32_t            max_entries
);

NB_STATUS nb_registry_destroy(
    NB_DRIVER_REGISTRY *registry
);

NB_STATUS nb_registry_add(
    NB_DRIVER_REGISTRY *registry,
    NB_DRIVER_OBJECT   *driver
);

NB_STATUS nb_registry_remove(
    NB_DRIVER_REGISTRY *registry,
    const char         *name
);

NB_DRIVER_REGISTRY_ENTRY *nb_registry_find(
    NB_DRIVER_REGISTRY *registry,
    const char         *name
);

int nb_registry_validate_dependencies(
    NB_DRIVER_REGISTRY *registry,
    NB_DRIVER_OBJECT   *driver
);


/* ================================================================
 *  API: PnP Manager
 * ================================================================ */

NB_STATUS nb_pnp_create(
    NB_PNP_MANAGER    **out_pnp,
    NB_DRIVER_REGISTRY *registry,
    NB_KERNEL_IFACE    *kernel
);

NB_STATUS nb_pnp_destroy(
    NB_PNP_MANAGER     *pnp
);

NB_STATUS nb_pnp_enumerate(
    NB_PNP_MANAGER     *pnp
);

NB_STATUS nb_pnp_add_device(
    NB_PNP_MANAGER     *pnp,
    const char         *hardware_id,
    const char         *instance_id,
    NB_DRIVER_OBJECT   *driver
);

NB_STATUS nb_pnp_remove_device(
    NB_PNP_MANAGER     *pnp,
    NB_DEVICE_NODE     *node
);

NB_STATUS nb_pnp_start_device(
    NB_PNP_MANAGER     *pnp,
    NB_DEVICE_NODE     *node
);

NB_STATUS nb_pnp_stop_device(
    NB_PNP_MANAGER     *pnp,
    NB_DEVICE_NODE     *node
);

NB_STATUS nb_pnp_match_driver(
    NB_PNP_MANAGER     *pnp,
    const char         *hardware_id,
    NB_DRIVER_OBJECT  **out_driver
);

NB_STATUS nb_pnp_construct_stack(
    NB_PNP_MANAGER     *pnp,
    NB_DEVICE_NODE     *node
);


/* ================================================================
 *  API: Interrupt
 * ================================================================ */

NB_STATUS nb_interrupt_create(
    NB_INTERRUPT      **out_interrupt,
    uint32_t            vector,
    NB_ISR_ROUTINE      isr,
    NB_DPC_ROUTINE      dpc,
    void               *context
);

NB_STATUS nb_interrupt_connect(
    NB_INTERRUPT       *interrupt,
    NB_KERNEL_IFACE    *kernel
);

NB_STATUS nb_interrupt_disconnect(
    NB_INTERRUPT       *interrupt,
    NB_KERNEL_IFACE    *kernel
);

NB_STATUS nb_interrupt_destroy(
    NB_INTERRUPT       *interrupt
);


/* ================================================================
 *  API: DMA
 * ================================================================ */

NB_STATUS nb_dma_create(
    NB_DMA_ENGINE     **out_engine,
    uint32_t            max_descriptors,
    uint32_t            max_transfer_size
);

NB_STATUS nb_dma_setup_transfer(
    NB_DMA_ENGINE      *engine,
    void               *virt_addr,
    uint64_t            phys_addr,
    uint32_t            length
);

NB_STATUS nb_dma_start_transfer(
    NB_DMA_ENGINE      *engine
);

NB_STATUS nb_dma_abort_transfer(
    NB_DMA_ENGINE      *engine
);

NB_STATUS nb_dma_destroy(
    NB_DMA_ENGINE      *engine
);


/* ================================================================
 *  API: Power
 * ================================================================ */

NB_STATUS nb_power_set_state(
    NB_DEVICE_OBJECT   *device,
    NB_POWER_STATE      state
);

NB_STATUS nb_power_get_state(
    NB_DEVICE_OBJECT   *device,
    NB_POWER_STATE     *state
);


/* ================================================================
 *  API: Utilities
 * ================================================================ */

void     nb_lock_init(NB_LOCK *lock);
void     nb_lock_acquire(NB_LOCK *lock);
void     nb_lock_release(NB_LOCK *lock);
int      nb_lock_try_acquire(NB_LOCK *lock);

void     nb_ring_buffer_init(NB_RING_BUFFER *rb, uint8_t *data, uint32_t capacity);
int      nb_ring_buffer_write(NB_RING_BUFFER *rb, const uint8_t *data, uint32_t len);
int      nb_ring_buffer_read(NB_RING_BUFFER *rb, uint8_t *data, uint32_t len);
uint32_t nb_ring_buffer_count(NB_RING_BUFFER *rb);
int      nb_ring_buffer_is_full(NB_RING_BUFFER *rb);
int      nb_ring_buffer_is_empty(NB_RING_BUFFER *rb);

uint32_t nb_crc32(const void *data, uint32_t size);
int      nb_strncmp(const char *a, const char *b, uint32_t max);
uint32_t nb_strlen(const char *s);
void     nb_strncpy(char *dst, const char *src, uint32_t max);


/* ================================================================
 *  Kernel Log Helper
 * ================================================================ */

#define NB_LOG(kernel, level, comp, src, msg) \
    do { \
        if((kernel) && (kernel)->log) \
            (kernel)->log((level), (comp), (src), (msg)); \
    } while(0)

#define NB_LOG_INFO(kernel, comp, src, msg)   NB_LOG(kernel, 0, comp, src, msg)
#define NB_LOG_WARN(kernel, comp, src, msg)   NB_LOG(kernel, 1, comp, src, msg)
#define NB_LOG_ERROR(kernel, comp, src, msg)  NB_LOG(kernel, 2, comp, src, msg)


#endif /* NBDRV_H */
