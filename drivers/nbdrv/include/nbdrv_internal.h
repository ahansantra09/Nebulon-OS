#ifndef NBDRV_INTERNAL_H
#define NBDRV_INTERNAL_H

#include "nbdrv.h"

#define NBDRV_VERSION_MAJOR 2
#define NBDRV_VERSION_MINOR 0

#define NB_ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~((a) - 1))

static inline uint32_t nbdrv_next_device_id(void) {
    static volatile uint32_t g_next_id = 1;
    return __sync_fetch_and_add(&g_next_id, 1);
}

static inline uint32_t nbdrv_next_request_id(void) {
    static volatile uint32_t g_next_id = 1;
    return __sync_fetch_and_add(&g_next_id, 1);
}

void nb_ref_init(NB_REF_COUNT *ref);
void nb_ref_inc(NB_REF_COUNT *ref);
int  nb_ref_dec(NB_REF_COUNT *ref);
int  nb_ref_count(NB_REF_COUNT *ref);

NB_STATUS nb_driver_registry_create(NB_DRIVER_REGISTRY **out, uint32_t max_entries);
NB_STATUS nb_driver_registry_destroy(NB_DRIVER_REGISTRY *registry);
NB_STATUS nb_driver_registry_add(NB_DRIVER_REGISTRY *registry, NB_DRIVER_OBJECT *driver);
NB_STATUS nb_driver_registry_remove(NB_DRIVER_REGISTRY *registry, const char *name);
NB_DRIVER_REGISTRY_ENTRY *nb_driver_registry_find(NB_DRIVER_REGISTRY *registry, const char *name);
int nb_driver_registry_validate_dependencies(NB_DRIVER_REGISTRY *registry, NB_DRIVER_OBJECT *driver);

NB_STATUS nb_stack_create(NB_DEVICE_STACK **out_stack);
NB_STATUS nb_stack_destroy(NB_DEVICE_STACK *stack);
NB_STATUS nb_stack_attach(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT *device, NB_STACK_POSITION position);
NB_STATUS nb_stack_detach(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT *device);
NB_STATUS nb_stack_get_bottom(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT **out_device);
NB_STATUS nb_stack_get_top(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT **out_device);
NB_STATUS nb_stack_dispatch_down(NB_DEVICE_STACK *stack, NB_REQUEST *request, NB_STACK_POSITION start);
NB_STATUS nb_stack_dispatch_up(NB_DEVICE_STACK *stack, NB_REQUEST *request, NB_STACK_POSITION start);

NB_STATUS nb_devnode_create(NB_DEVICE_NODE **out_node, const char *hardware_id, const char *instance_id);
NB_STATUS nb_devnode_destroy(NB_DEVICE_NODE *node);
NB_STATUS nb_devnode_set_state(NB_DEVICE_NODE *node, NB_DEVNODE_STATE state);
NB_STATUS nb_devnode_add_child(NB_DEVICE_NODE *parent, NB_DEVICE_NODE *child);
NB_DEVICE_NODE *nb_devnode_find_by_hardware_id(NB_DEVICE_NODE *root, const char *hardware_id);
NB_STATUS nb_devnode_add_resource(NB_DEVICE_NODE *node, const NB_RESOURCE *resource);

NB_STATUS nb_pnp_create(NB_PNP_MANAGER **out_pnp, NB_DRIVER_REGISTRY *registry, NB_KERNEL_IFACE *kernel);
NB_STATUS nb_pnp_destroy(NB_PNP_MANAGER *pnp);
NB_STATUS nb_pnp_enumerate(NB_PNP_MANAGER *pnp);
NB_STATUS nb_pnp_add_device(NB_PNP_MANAGER *pnp, const char *hardware_id, const char *instance_id, NB_DRIVER_OBJECT *driver);
NB_STATUS nb_pnp_remove_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node);
NB_STATUS nb_pnp_start_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node);
NB_STATUS nb_pnp_stop_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node);
NB_STATUS nb_pnp_match_driver(NB_PNP_MANAGER *pnp, const char *hardware_id, NB_DRIVER_OBJECT **out_driver);
NB_STATUS nb_pnp_construct_stack(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node);

NB_STATUS nb_io_manager_create(NB_IO_MANAGER **out_manager, NB_PNP_MANAGER *pnp, NB_DRIVER_REGISTRY *registry, NB_KERNEL_IFACE *kernel);
NB_STATUS nb_io_manager_destroy(NB_IO_MANAGER *manager);
NB_STATUS nb_io_manager_dispatch(NB_IO_MANAGER *manager, NB_DEVICE_OBJECT *device, NB_REQUEST *request);
NB_STATUS nb_io_manager_create_request(NB_IO_MANAGER *manager, NB_REQUEST **out_request, NB_IRP_MJ major, void *buffer, uint32_t length);

#endif /* NBDRV_INTERNAL_H */
