#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_io_manager_create(NB_IO_MANAGER **out, NB_PNP_MANAGER *pnp,
                                NB_DRIVER_REGISTRY *registry,
                                NB_KERNEL_IFACE *kernel) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    NB_IO_MANAGER *mgr = calloc(1, sizeof(NB_IO_MANAGER));
    if (!mgr) return NB_STATUS_INSUFFICIENT_RESOURCES;
    mgr->pnp = pnp;
    mgr->registry = registry;
    mgr->kernel = kernel;
    nb_lock_init(&mgr->lock);
    mgr->initialized = 1;
    *out = mgr;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_io_manager_destroy(NB_IO_MANAGER *manager) {
    if (!manager) return NB_STATUS_INVALID_PARAMETER;
    free(manager);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_io_manager_create_request(NB_IO_MANAGER *manager,
                                        NB_REQUEST **out_request,
                                        NB_IRP_MJ major,
                                        void *buffer, uint32_t length) {
    if (!manager || !out_request) return NB_STATUS_INVALID_PARAMETER;
    return nb_request_create(out_request, major, buffer, length);
}

NB_STATUS nb_io_manager_dispatch(NB_IO_MANAGER *manager,
                                  NB_DEVICE_OBJECT *device,
                                  NB_REQUEST *request) {
    if (!manager || !device || !request) return NB_STATUS_INVALID_PARAMETER;

    if (device->stack) {
        return nb_stack_dispatch_down(device->stack, request,
                                       NB_STACK_POSITION_UPPER_FILTER);
    }

    NB_DISPATCH_ROUTINE handler = NULL;
    switch (request->major_function) {
    case NB_IRP_MJ_CREATE:          handler = device->dispatch.create; break;
    case NB_IRP_MJ_CLOSE:           handler = device->dispatch.close; break;
    case NB_IRP_MJ_READ:            handler = device->dispatch.read; break;
    case NB_IRP_MJ_WRITE:           handler = device->dispatch.write; break;
    case NB_IRP_MJ_DEVICE_CONTROL:  handler = device->dispatch.device_control; break;
    case NB_IRP_MJ_INTERNAL_DEVICE_CONTROL:
        handler = device->dispatch.internal_device_control; break;
    case NB_IRP_MJ_PNP:             handler = device->dispatch.pnp; break;
    case NB_IRP_MJ_POWER:           handler = device->dispatch.power; break;
    default: break;
    }

    if (!handler) return NB_STATUS_NOT_SUPPORTED;
    request->device_object = device;
    request->driver_object = device->driver;
    return handler(device, request);
}
