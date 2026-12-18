#include "drv_subsys.h"
#include "kprint.h"
#include "kpool.h"
#include <stddef.h>
#include <stdint.h>

void *memset(void *s, int c, size_t n)
{
    uint8_t *p = (uint8_t *)s;
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)c;
    return s;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

static inline int dstrcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline void dstrncpy(char *dst, const char *src, uint32_t max)
{
    uint32_t i;
    for (i = 0; i < max - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

void drvreg_init(drv_registry_t *reg)
{
    reg->count = 0;
    kprint_str("[DRVREG] initialized\r\n");
}

NB_STATUS drvreg_add(drv_registry_t *reg, const char *name, void *driver_obj)
{
    if (reg->count >= MAX_DRVREG_ENTRIES)
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    for (uint32_t i = 0; i < reg->count; i++) {
        if (dstrcmp(reg->entries[i].name, name) == 0)
            return NB_STATUS_SUCCESS;
    }
    drvreg_entry_t *e = &reg->entries[reg->count];
    dstrncpy(e->name, name, 64);
    e->loaded = 1;
    e->initialized = 0;
    e->driver_obj = driver_obj;
    e->version = 0;
    reg->count++;
    kprint_str("[DRVREG] added: ");
    kprint_str(name);
    kprint_str("\r\n");
    return NB_STATUS_SUCCESS;
}

drvreg_entry_t *drvreg_find(drv_registry_t *reg, const char *name)
{
    for (uint32_t i = 0; i < reg->count; i++) {
        if (dstrcmp(reg->entries[i].name, name) == 0)
            return &reg->entries[i];
    }
    return NULL;
}

void pnp_init(pnp_tree_t *tree)
{
    tree->count = 0;
    tree->root_idx = 0xFFFFFFFF;
    kprint_str("[PNP] initialized\r\n");
}

uint32_t pnp_add_node(pnp_tree_t *tree, const char *hw_id, const char *inst_id)
{
    if (tree->count >= MAX_PNP_NODES) return 0xFFFFFFFF;
    uint32_t idx = tree->count;
    pnp_node_t *n = &tree->nodes[idx];
    dstrncpy(n->hardware_id, hw_id, 128);
    dstrncpy(n->instance_id, inst_id, 64);
    n->state = 1;
    n->device_obj = NULL;
    n->parent_idx = 0xFFFFFFFF;
    n->child_idx = 0xFFFFFFFF;
    n->sibling_idx = 0xFFFFFFFF;
    n->in_use = 1;
    tree->count++;
    kprint_str("[PNP] node: ");
    kprint_str(hw_id);
    kprint_str("\r\n");
    return idx;
}

pnp_node_t *pnp_find_by_hw_id(pnp_tree_t *tree, const char *hw_id)
{
    for (uint32_t i = 0; i < tree->count; i++) {
        if (tree->nodes[i].in_use && dstrcmp(tree->nodes[i].hardware_id, hw_id) == 0)
            return &tree->nodes[i];
    }
    return NULL;
}

void iomgr_init(io_manager_t *mgr)
{
    drvreg_init(&mgr->registry);
    pnp_init(&mgr->pnp);
    mgr->device_count = 0;
    mgr->next_device_id = 1;
    kprint_str("[IOMGR] initialized\r\n");
}

NB_STATUS iomgr_create_device(io_manager_t *mgr, const char *name, uint32_t driver_idx, uint32_t ext_size, devobj_t **out)
{
    if (mgr->device_count >= MAX_DEVICE_OBJECTS)
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    devobj_t *dev = &mgr->devices[mgr->device_count];
    dstrncpy(dev->name, name, 64);
    dev->device_id = mgr->next_device_id++;
    dev->driver_idx = driver_idx;
    dev->extension_size = ext_size;
    dev->device_extension = NULL;
    if (ext_size > 0) {
        dev->device_extension = kpool_zalloc(ext_size);
        if (!dev->device_extension) return NB_STATUS_INSUFFICIENT_RESOURCES;
    }
    memset(&dev->dispatch, 0, sizeof(NB_DISPATCH_TABLE));
    dev->in_use = 1;
    mgr->device_count++;
    if (out) *out = dev;
    kprint_str("[IOMGR] device: ");
    kprint_str(name);
    kprint_str(" id=");
    kprint_uint64(dev->device_id);
    kprint_str("\r\n");
    return NB_STATUS_SUCCESS;
}

devobj_t *iomgr_find_device(io_manager_t *mgr, const char *name)
{
    for (uint32_t i = 0; i < mgr->device_count; i++) {
        if (mgr->devices[i].in_use && dstrcmp(mgr->devices[i].name, name) == 0)
            return &mgr->devices[i];
    }
    return NULL;
}

devobj_t *iomgr_find_device_by_id(io_manager_t *mgr, uint32_t id)
{
    for (uint32_t i = 0; i < mgr->device_count; i++) {
        if (mgr->devices[i].in_use && mgr->devices[i].device_id == id)
            return &mgr->devices[i];
    }
    return NULL;
}

NB_STATUS iomgr_dispatch(io_manager_t *mgr, devobj_t *dev, NB_IRP_MJ major, void *buf, uint32_t len)
{
    (void)mgr; (void)buf; (void)len;
    if (!dev || major >= NB_IRP_MJ_MAXIMUM_FUNCTION)
        return NB_STATUS_INVALID_PARAMETER;
    dispatch_fn fn = NULL;
    switch (major) {
        case NB_IRP_MJ_CREATE:         fn = dev->dispatch.create; break;
        case NB_IRP_MJ_CLOSE:          fn = dev->dispatch.close; break;
        case NB_IRP_MJ_READ:           fn = dev->dispatch.read; break;
        case NB_IRP_MJ_WRITE:          fn = dev->dispatch.write; break;
        case NB_IRP_MJ_DEVICE_CONTROL: fn = dev->dispatch.device_control; break;
        default: break;
    }
    if (fn)
        return fn(dev, NULL);
    return NB_STATUS_SUCCESS;
}
