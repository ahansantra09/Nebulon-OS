#include <nvolsnap/nvolsnap.h>
#include <stdint.h>
#include <string.h>

static NVOLSNAP_SNAPSHOT *nvolsnap_find_snapshot(NVOLSNAP_DEVICE *dev, uint32_t id);

static NB_STATUS nvolsnap_create_snapshot(NVOLSNAP_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                           NB_DEVICE_OBJECT *source, void *buffer,
                                           uint32_t buffer_length);

static NB_STATUS nvolsnap_delete_snapshot(NVOLSNAP_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                           uint32_t snapshot_id);

static NVOLSNAP_SNAPSHOT *nvolsnap_find_snapshot(NVOLSNAP_DEVICE *dev, uint32_t id)
{
    for (uint32_t i = 0; i < NVOLSNAP_MAX_SNAPSHOTS; i++) {
        if (dev->snapshots[i].active && dev->snapshots[i].snapshot_id == id)
            return &dev->snapshots[i];
    }
    return NULL;
}

static NB_STATUS nvolsnap_create_snapshot(NVOLSNAP_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                           NB_DEVICE_OBJECT *source, void *buffer,
                                           uint32_t buffer_length)
{
    nb_lock_acquire(&dev->lock);

    uint32_t slot = NVOLSNAP_MAX_SNAPSHOTS;
    for (uint32_t i = 0; i < NVOLSNAP_MAX_SNAPSHOTS; i++) {
        if (!dev->snapshots[i].active) {
            slot = i;
            break;
        }
    }

    if (slot == NVOLSNAP_MAX_SNAPSHOTS) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    NVOLSNAP_SNAPSHOT *snap = &dev->snapshots[slot];
    memset(snap, 0, sizeof(NVOLSNAP_SNAPSHOT));

    snap->snapshot_id = dev->snapshot_count++;
    snap->creation_time = kernel->get_time_us();
    snap->size_bytes = buffer_length;
    snap->source_volume = source;
    snap->active = 1;
    nb_lock_init(&snap->lock);

    if (buffer && buffer_length > 0) {
        snap->snapshot_data = kernel->alloc_pool(buffer_length);
        if (snap->snapshot_data) {
            memcpy(snap->snapshot_data, buffer, buffer_length);
        }
    }

    dev->snapshot_count++;

    nb_lock_release(&dev->lock);

    NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Snapshot created");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolsnap_delete_snapshot(NVOLSNAP_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                           uint32_t snapshot_id)
{
    nb_lock_acquire(&dev->lock);

    NVOLSNAP_SNAPSHOT *snap = nvolsnap_find_snapshot(dev, snapshot_id);
    if (!snap) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_NOT_FOUND;
    }

    if (snap->snapshot_data) {
        kernel->free_pool(snap->snapshot_data);
    }

    snap->active = 0;
    snap->snapshot_data = NULL;

    nb_lock_release(&dev->lock);

    NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Snapshot deleted");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolsnap_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLSNAP_DEVICE *dev = (NVOLSNAP_DEVICE *)device->device_extension;

    uint32_t snapshot_id = (uint32_t)(request->offset >> 32);
    uint64_t read_offset = request->offset & 0xFFFFFFFF;

    nb_lock_acquire(&dev->lock);

    NVOLSNAP_SNAPSHOT *snap = nvolsnap_find_snapshot(dev, snapshot_id);
    if (!snap || !snap->snapshot_data) {
        nb_lock_release(&dev->lock);

        if (device->parent) {
            NB_STATUS status = nb_send_sync(device->parent, NB_IRP_MJ_READ,
                                            request->buffer, request->buffer_length,
                                            &request->bytes_transferred);
            request->status = status;
            nb_request_complete(request, request->status, request->bytes_transferred);
            return status;
        }

        request->status = NB_STATUS_NOT_FOUND;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    if (read_offset + request->buffer_length > snap->size_bytes) {
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    memcpy(request->buffer, (uint8_t *)snap->snapshot_data + read_offset,
           request->buffer_length);

    nb_lock_release(&dev->lock);

    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = request->buffer_length;
    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvolsnap_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLSNAP_DEVICE *dev = (NVOLSNAP_DEVICE *)device->device_extension;

    uint32_t snapshot_id = (uint32_t)(request->offset >> 32);
    uint64_t write_offset = request->offset & 0xFFFFFFFF;

    nb_lock_acquire(&dev->lock);

    NVOLSNAP_SNAPSHOT *snap = nvolsnap_find_snapshot(dev, snapshot_id);
    if (snap && snap->snapshot_data) {
        if (write_offset + request->buffer_length > snap->size_bytes) {
            nb_lock_release(&dev->lock);
            request->status = NB_STATUS_INVALID_PARAMETER;
            request->bytes_transferred = 0;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        memcpy((uint8_t *)snap->snapshot_data + write_offset,
               request->buffer, request->buffer_length);

        nb_lock_release(&dev->lock);

        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
        nb_request_complete(request, request->status, request->bytes_transferred);
        return request->status;
    }

    nb_lock_release(&dev->lock);

    if (device->parent) {
        NB_STATUS status = nb_send_sync(device->parent, NB_IRP_MJ_WRITE,
                                        request->buffer, request->buffer_length,
                                        &request->bytes_transferred);
        request->status = status;
        nb_request_complete(request, request->status, request->bytes_transferred);
        return status;
    }

    request->status = NB_STATUS_ERROR;
    request->bytes_transferred = 0;
    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_STATUS nvolsnap_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLSNAP_DEVICE *dev = (NVOLSNAP_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NVOLSNAP_IOCTL_CREATE_SNAPSHOT: {
            NB_STATUS status = nvolsnap_create_snapshot(dev, kernel,
                                                         device->parent,
                                                         request->buffer,
                                                         request->buffer_length);
            if (status == NB_STATUS_SUCCESS) {
                if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                    nb_lock_acquire(&dev->lock);
                    *(uint32_t *)request->buffer = dev->snapshot_count - 1;
                    nb_lock_release(&dev->lock);
                    request->bytes_transferred = sizeof(uint32_t);
                }
            }
            request->status = status;
            break;
        }
        case NVOLSNAP_IOCTL_DELETE_SNAPSHOT: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                uint32_t id = *(uint32_t *)request->buffer;
                request->status = nvolsnap_delete_snapshot(dev, kernel, id);
            } else {
                request->status = NB_STATUS_INVALID_PARAMETER;
            }
            request->bytes_transferred = 0;
            break;
        }
        case NVOLSNAP_IOCTL_LIST_SNAPSHOTS: {
            nb_lock_acquire(&dev->lock);

            uint32_t count = 0;
            uint32_t max_count = request->buffer_length / sizeof(uint32_t);
            uint32_t *ids = (uint32_t *)request->buffer;

            for (uint32_t i = 0; i < NVOLSNAP_MAX_SNAPSHOTS && count < max_count; i++) {
                if (dev->snapshots[i].active) {
                    ids[count++] = dev->snapshots[i].snapshot_id;
                }
            }

            nb_lock_release(&dev->lock);

            request->bytes_transferred = count * sizeof(uint32_t);
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NVOLSNAP_IOCTL_GET_SNAPSHOT_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 2 + sizeof(uint64_t) * 2) {
                uint32_t id = *(uint32_t *)request->buffer;
                nb_lock_acquire(&dev->lock);

                NVOLSNAP_SNAPSHOT *snap = nvolsnap_find_snapshot(dev, id);
                if (snap) {
                    uint8_t *buf = (uint8_t *)request->buffer;
                    *(uint32_t *)(buf + 0)  = snap->snapshot_id;
                    *(uint64_t *)(buf + 4)  = snap->creation_time;
                    *(uint64_t *)(buf + 12) = snap->size_bytes;
                    request->bytes_transferred = sizeof(uint32_t) * 2 + sizeof(uint64_t) * 2;
                    request->status = NB_STATUS_SUCCESS;
                } else {
                    request->status = NB_STATUS_NOT_FOUND;
                    request->bytes_transferred = 0;
                }

                nb_lock_release(&dev->lock);
            } else {
                request->status = NB_STATUS_INVALID_PARAMETER;
                request->bytes_transferred = 0;
            }
            break;
        }
        default:
            request->status = NB_STATUS_NOT_SUPPORTED;
            request->bytes_transferred = 0;
            break;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvolsnap_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLSNAP_DEVICE *dev = (NVOLSNAP_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor = request->minor_function;

    if (minor == NB_PNP_MN_START_DEVICE) {
        NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Starting snapshot manager");

        nb_lock_acquire(&dev->lock);
        dev->snapshot_count = 0;
        for (uint32_t i = 0; i < NVOLSNAP_MAX_SNAPSHOTS; i++) {
            dev->snapshots[i].active = 0;
        }
        nb_lock_release(&dev->lock);

        NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Snapshot manager started");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_STOP_DEVICE) {
        NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Stopping snapshot manager");

        nb_lock_acquire(&dev->lock);
        for (uint32_t i = 0; i < NVOLSNAP_MAX_SNAPSHOTS; i++) {
            if (dev->snapshots[i].active && dev->snapshots[i].snapshot_data) {
                kernel->free_pool(dev->snapshots[i].snapshot_data);
                dev->snapshots[i].snapshot_data = NULL;
                dev->snapshots[i].active = 0;
            }
        }
        nb_lock_release(&dev->lock);

        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nvolsnap_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nvolsnap_read,
    .write = nvolsnap_write,
    .device_control = nvolsnap_device_control,
    .internal_device_control = NULL,
    .pnp = nvolsnap_pnp,
    .power = NULL
};

void nvolsnap_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nvolsnap", kernel, sizeof(NVOLSNAP_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nvolsnap_dispatch);
        NB_LOG_INFO(kernel, "SNAP", "nvolsnap", "Driver registered");
    }
}
