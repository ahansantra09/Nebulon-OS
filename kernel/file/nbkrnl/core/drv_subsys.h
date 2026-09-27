#ifndef DRV_SUBSYS_H
#define DRV_SUBSYS_H

#include <stdint.h>

#define MAX_DRVREG_ENTRIES  64
#define MAX_PNP_NODES       64
#define MAX_DEVICE_OBJECTS  128
#define MAX_DISPATCH_FNS    8

typedef uint32_t NB_STATUS;
typedef uint32_t NB_IRP_MJ;

#define NB_STATUS_SUCCESS            0
#define NB_STATUS_ERROR              2
#define NB_STATUS_INVALID_PARAMETER  3
#define NB_STATUS_INSUFFICIENT_RESOURCES 4
#define NB_STATUS_NOT_FOUND          10

#define NB_IRP_MJ_CREATE             0
#define NB_IRP_MJ_CLOSE              1
#define NB_IRP_MJ_READ               2
#define NB_IRP_MJ_WRITE              3
#define NB_IRP_MJ_DEVICE_CONTROL     4
#define NB_IRP_MJ_MAXIMUM_FUNCTION   8

typedef NB_STATUS (*dispatch_fn)(void *device, void *request);

typedef struct _NB_DISPATCH_TABLE {
    dispatch_fn create;
    dispatch_fn close;
    dispatch_fn read;
    dispatch_fn write;
    dispatch_fn device_control;
    dispatch_fn reserved[3];
} NB_DISPATCH_TABLE;

typedef struct _drvreg_entry {
    char        name[64];
    uint32_t    version;
    int         loaded;
    int         initialized;
    void       *driver_obj;
} drvreg_entry_t;

typedef struct _drv_registry {
    drvreg_entry_t entries[MAX_DRVREG_ENTRIES];
    uint32_t       count;
} drv_registry_t;

typedef struct _pnp_node {
    char        hardware_id[128];
    char        instance_id[64];
    uint32_t    state;
    void       *device_obj;
    uint32_t    parent_idx;
    uint32_t    child_idx;
    uint32_t    sibling_idx;
    int         in_use;
} pnp_node_t;

typedef struct _pnp_tree {
    pnp_node_t nodes[MAX_PNP_NODES];
    uint32_t   count;
    uint32_t   root_idx;
} pnp_tree_t;

typedef struct _devobj {
    char              name[64];
    uint32_t          device_id;
    NB_DISPATCH_TABLE dispatch;
    void             *device_extension;
    uint32_t          extension_size;
    uint32_t          driver_idx;
    int               in_use;
} devobj_t;

typedef struct _io_manager {
    drv_registry_t registry;
    pnp_tree_t     pnp;
    devobj_t       devices[MAX_DEVICE_OBJECTS];
    uint32_t       device_count;
    uint32_t       next_device_id;
} io_manager_t;

void drvreg_init(drv_registry_t *reg);
NB_STATUS drvreg_add(drv_registry_t *reg, const char *name, void *driver_obj);
drvreg_entry_t *drvreg_find(drv_registry_t *reg, const char *name);

void pnp_init(pnp_tree_t *tree);
uint32_t pnp_add_node(pnp_tree_t *tree, const char *hw_id, const char *inst_id);
pnp_node_t *pnp_find_by_hw_id(pnp_tree_t *tree, const char *hw_id);

void iomgr_init(io_manager_t *mgr);
NB_STATUS iomgr_create_device(io_manager_t *mgr, const char *name, uint32_t driver_idx, uint32_t ext_size, devobj_t **out);
devobj_t *iomgr_find_device(io_manager_t *mgr, const char *name);
devobj_t *iomgr_find_device_by_id(io_manager_t *mgr, uint32_t id);
NB_STATUS iomgr_dispatch(io_manager_t *mgr, devobj_t *dev, NB_IRP_MJ major, void *buf, uint32_t len);

#endif
