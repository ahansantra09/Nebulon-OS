#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_devnode_create(NB_DEVICE_NODE **out, const char *hw_id,
                            const char *inst_id) {
    if (!out || !hw_id) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_NODE *node = calloc(1, sizeof(NB_DEVICE_NODE));
    if (!node) return NB_STATUS_INSUFFICIENT_RESOURCES;
    nb_strncpy(node->hardware_id, hw_id, NB_MAX_HARDWARE_ID_LEN - 1);
    if (inst_id) nb_strncpy(node->instance_id, inst_id, NB_MAX_INSTANCE_ID_LEN - 1);
    node->state = NB_DEVNODE_STATE_CREATED;
    nb_ref_init(&node->ref_count);
    nb_lock_init(&node->lock);
    *out = node;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_devnode_destroy(NB_DEVICE_NODE *node) {
    if (!node) return NB_STATUS_INVALID_PARAMETER;
    if (node->child) nb_devnode_destroy(node->child);
    if (node->sibling) nb_devnode_destroy(node->sibling);
    free(node);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_devnode_set_state(NB_DEVICE_NODE *node, NB_DEVNODE_STATE state) {
    if (!node) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&node->lock);
    node->state = state;
    nb_lock_release(&node->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_devnode_add_child(NB_DEVICE_NODE *parent, NB_DEVICE_NODE *child) {
    if (!parent || !child) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&parent->lock);
    child->parent = parent;
    child->sibling = parent->child;
    parent->child = child;
    nb_lock_release(&parent->lock);
    return NB_STATUS_SUCCESS;
}

NB_DEVICE_NODE *nb_devnode_find_by_hardware_id(NB_DEVICE_NODE *root,
                                                 const char *hw_id) {
    if (!root || !hw_id) return NULL;
    if (nb_strncmp(root->hardware_id, hw_id, NB_MAX_HARDWARE_ID_LEN) == 0)
        return root;
    NB_DEVICE_NODE *found = nb_devnode_find_by_hardware_id(root->child, hw_id);
    if (found) return found;
    return nb_devnode_find_by_hardware_id(root->sibling, hw_id);
}

NB_STATUS nb_devnode_add_resource(NB_DEVICE_NODE *node, const NB_RESOURCE *res) {
    if (!node || !res) return NB_STATUS_INVALID_PARAMETER;
    if (node->resource_count >= 16) return NB_STATUS_INSUFFICIENT_RESOURCES;
    nb_lock_acquire(&node->lock);
    node->resources[node->resource_count] = *res;
    node->resource_count++;
    nb_lock_release(&node->lock);
    return NB_STATUS_SUCCESS;
}

/* PnP Manager */

NB_STATUS nb_pnp_create(NB_PNP_MANAGER **out, NB_DRIVER_REGISTRY *registry,
                        NB_KERNEL_IFACE *kernel) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    NB_PNP_MANAGER *pnp = calloc(1, sizeof(NB_PNP_MANAGER));
    if (!pnp) return NB_STATUS_INSUFFICIENT_RESOURCES;
    pnp->registry = registry;
    pnp->kernel = kernel;
    nb_lock_init(&pnp->lock);
    nb_devnode_create(&pnp->root_node, "root", "0");
    pnp->root_node->state = NB_DEVNODE_STATE_STARTED;
    pnp->initialized = 1;
    *out = pnp;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_destroy(NB_PNP_MANAGER *pnp) {
    if (!pnp) return NB_STATUS_INVALID_PARAMETER;
    if (pnp->root_node) nb_devnode_destroy(pnp->root_node);
    free(pnp);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_enumerate(NB_PNP_MANAGER *pnp) {
    if (!pnp) return NB_STATUS_INVALID_PARAMETER;
    NB_LOG_INFO(pnp->kernel, "pnp", "enumerate", "Device enumeration started");
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_add_device(NB_PNP_MANAGER *pnp, const char *hw_id,
                            const char *inst_id, NB_DRIVER_OBJECT *driver) {
    if (!pnp || !hw_id) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_NODE *node = NULL;
    NB_STATUS st = nb_devnode_create(&node, hw_id, inst_id);
    if (st != NB_STATUS_SUCCESS) return st;
    node->driver = driver;
    node->state = NB_DEVNODE_STATE_ENUMERATED;
    nb_lock_acquire(&pnp->lock);
    nb_devnode_add_child(pnp->root_node, node);
    pnp->device_count++;
    nb_lock_release(&pnp->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_remove_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node) {
    if (!pnp || !node) return NB_STATUS_INVALID_PARAMETER;
    nb_pnp_stop_device(pnp, node);
    nb_devnode_set_state(node, NB_DEVNODE_STATE_REMOVED);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_start_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node) {
    if (!pnp || !node) return NB_STATUS_INVALID_PARAMETER;
    nb_devnode_set_state(node, NB_DEVNODE_STATE_STARTING);
    if (node->driver) {
        if (node->driver->dispatch.pnp) {
            NB_REQUEST *req = NULL;
            nb_request_create(&req, NB_IRP_MJ_PNP, NULL, 0);
            if (req) {
                req->minor_function = NB_PNP_MN_START_DEVICE;
                req->device_object = node->device;
                node->driver->dispatch.pnp(node->device, req);
                nb_request_free(req);
            }
        }
    }
    nb_devnode_set_state(node, NB_DEVNODE_STATE_STARTED);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_stop_device(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node) {
    if (!pnp || !node) return NB_STATUS_INVALID_PARAMETER;
    nb_devnode_set_state(node, NB_DEVNODE_STATE_STOPPING);
    if (node->driver && node->driver->dispatch.pnp) {
        NB_REQUEST *req = NULL;
        nb_request_create(&req, NB_IRP_MJ_PNP, NULL, 0);
        if (req) {
            req->minor_function = NB_PNP_MN_STOP_DEVICE;
            req->device_object = node->device;
            node->driver->dispatch.pnp(node->device, req);
            nb_request_free(req);
        }
    }
    nb_devnode_set_state(node, NB_DEVNODE_STATE_STOPPED);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_pnp_match_driver(NB_PNP_MANAGER *pnp, const char *hw_id,
                               NB_DRIVER_OBJECT **out_driver) {
    if (!pnp || !hw_id || !out_driver) return NB_STATUS_INVALID_PARAMETER;
    NB_DRIVER_REGISTRY_ENTRY *entry = pnp->registry->entries;
    while (entry) {
        if (entry->loaded && entry->driver) {
            *out_driver = entry->driver;
            return NB_STATUS_SUCCESS;
        }
        entry = entry->next;
    }
    return NB_STATUS_NOT_FOUND;
}

NB_STATUS nb_pnp_construct_stack(NB_PNP_MANAGER *pnp, NB_DEVICE_NODE *node) {
    if (!pnp || !node) return NB_STATUS_INVALID_PARAMETER;
    if (!node->device) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_STACK *stack = NULL;
    NB_STATUS st = nb_stack_create(&stack);
    if (st != NB_STATUS_SUCCESS) return st;
    nb_stack_attach(stack, node->device, NB_STACK_POSITION_FDO);
    node->device->device_node = node;
    return NB_STATUS_SUCCESS;
}
