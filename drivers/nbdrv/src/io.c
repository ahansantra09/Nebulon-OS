#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_request_create(NB_REQUEST **out, NB_IRP_MJ major,
                            void *buffer, uint32_t buf_len) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    if (major >= NB_IRP_MJ_MAXIMUM_FUNCTION) return NB_STATUS_INVALID_PARAMETER;
    NB_REQUEST *req = calloc(1, sizeof(NB_REQUEST));
    if (!req) return NB_STATUS_INSUFFICIENT_RESOURCES;
    req->id = nbdrv_next_request_id();
    req->major_function = major;
    req->status = NB_STATUS_PENDING;
    req->buffer = buffer;
    req->buffer_length = buf_len;
    req->ref_count = 1;
    nb_lock_init(&req->lock);
    *out = req;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_request_complete(NB_REQUEST *request, NB_STATUS status,
                              uint32_t bytes) {
    if (!request) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&request->lock);
    request->status = status;
    request->bytes_transferred = bytes;
    request->completed = 1;
    nb_lock_release(&request->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_request_cancel(NB_REQUEST *request) {
    if (!request) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&request->lock);
    request->status = NB_STATUS_CANCELLED;
    request->completed = 1;
    request->cancelled = 1;
    nb_lock_release(&request->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_request_free(NB_REQUEST *request) {
    if (!request) return NB_STATUS_INVALID_PARAMETER;
    if (request->ref_count > 1) {
        request->ref_count--;
        return NB_STATUS_SUCCESS;
    }
    free(request);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_request_forward(NB_REQUEST *request, NB_DEVICE_OBJECT *target) {
    if (!request || !target) return NB_STATUS_INVALID_PARAMETER;
    request->target_device = target;
    request->stack_position++;
    NB_DISPATCH_ROUTINE handler = NULL;
    switch (request->major_function) {
    case NB_IRP_MJ_CREATE:          handler = target->dispatch.create; break;
    case NB_IRP_MJ_CLOSE:           handler = target->dispatch.close; break;
    case NB_IRP_MJ_READ:            handler = target->dispatch.read; break;
    case NB_IRP_MJ_WRITE:           handler = target->dispatch.write; break;
    case NB_IRP_MJ_DEVICE_CONTROL:  handler = target->dispatch.device_control; break;
    case NB_IRP_MJ_INTERNAL_DEVICE_CONTROL:
        handler = target->dispatch.internal_device_control; break;
    case NB_IRP_MJ_PNP:             handler = target->dispatch.pnp; break;
    case NB_IRP_MJ_POWER:           handler = target->dispatch.power; break;
    default: break;
    }
    if (!handler) return NB_STATUS_NOT_SUPPORTED;
    return handler(target, request);
}

NB_STATUS nb_send_sync(NB_DEVICE_OBJECT *device, NB_IRP_MJ major,
                        void *buffer, uint32_t buf_len,
                        uint32_t *bytes_transferred) {
    if (!device || !device->driver) return NB_STATUS_INVALID_PARAMETER;

    NB_REQUEST *req = NULL;
    NB_STATUS st = nb_request_create(&req, major, buffer, buf_len);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DISPATCH_TABLE *dt = &device->driver->dispatch;
    NB_DISPATCH_ROUTINE handler = NULL;
    switch (major) {
    case NB_IRP_MJ_CREATE:          handler = dt->create; break;
    case NB_IRP_MJ_CLOSE:           handler = dt->close; break;
    case NB_IRP_MJ_READ:            handler = dt->read; break;
    case NB_IRP_MJ_WRITE:           handler = dt->write; break;
    case NB_IRP_MJ_DEVICE_CONTROL:  handler = dt->device_control; break;
    default:
        nb_request_free(req);
        return NB_STATUS_NOT_SUPPORTED;
    }

    if (!handler) { nb_request_free(req); return NB_STATUS_NOT_SUPPORTED; }

    req->device_object = device;
    req->driver_object = device->driver;

    st = handler(device, req);

    if (bytes_transferred) *bytes_transferred = req->bytes_transferred;
    NB_STATUS result = req->status;
    nb_request_free(req);
    return result;
}

NB_STATUS nb_send_sync_ioctl(NB_DEVICE_OBJECT *device, uint64_t io_control_code,
                              void *in_buffer, uint32_t in_length,
                              void *out_buffer, uint32_t out_length,
                              uint32_t *bytes_transferred) {
    (void)out_buffer; (void)out_length;
    if (!device || !device->driver) return NB_STATUS_INVALID_PARAMETER;

    NB_REQUEST *req = NULL;
    NB_STATUS st = nb_request_create(&req, NB_IRP_MJ_DEVICE_CONTROL,
                                     in_buffer, in_length);
    if (st != NB_STATUS_SUCCESS) return st;

    req->io_control_code = io_control_code;
    req->device_object = device;
    req->driver_object = device->driver;

    NB_DISPATCH_TABLE *dt = &device->driver->dispatch;
    if (!dt->device_control) { nb_request_free(req); return NB_STATUS_NOT_SUPPORTED; }

    st = dt->device_control(device, req);

    if (bytes_transferred) *bytes_transferred = req->bytes_transferred;
    NB_STATUS result = req->status;
    nb_request_free(req);
    return result;
}

NB_STATUS nb_send_sync_ioctl_to(NB_DEVICE_OBJECT *device,
                                 NB_DEVICE_OBJECT *target,
                                 uint64_t io_control_code,
                                 void *buffer, uint32_t buffer_length,
                                 uint32_t *bytes_transferred) {
    if (!target || !target->driver) return NB_STATUS_INVALID_PARAMETER;
    (void)device;

    NB_REQUEST *req = NULL;
    NB_STATUS st = nb_request_create(&req, NB_IRP_MJ_DEVICE_CONTROL,
                                     buffer, buffer_length);
    if (st != NB_STATUS_SUCCESS) return st;

    req->io_control_code = io_control_code;
    req->device_object = target;
    req->driver_object = target->driver;

    NB_DISPATCH_TABLE *dt = &target->driver->dispatch;
    if (!dt->device_control) { nb_request_free(req); return NB_STATUS_NOT_SUPPORTED; }

    st = dt->device_control(target, req);

    if (bytes_transferred) *bytes_transferred = req->bytes_transferred;
    NB_STATUS result = req->status;
    nb_request_free(req);
    return result;
}
