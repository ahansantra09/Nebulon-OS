#include <nstorport/nstorport.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nstorport_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NSTORPORT_DEVICE *dev = (NSTORPORT_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (!dev->miniport) {
        request->status = NB_STATUS_NO_SUCH_DEVICE;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&dev->lock);

    uint32_t length = request->buffer_length;
    if (length > dev->max_transfer_size)
        length = dev->max_transfer_size;

    NB_STATUS status = nb_send_sync(dev->miniport, NB_IRP_MJ_READ,
                                    request->buffer, length,
                                    &request->bytes_transferred);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        NB_LOG_ERROR(kernel, "STOR", "nstorport", "Read failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nstorport_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NSTORPORT_DEVICE *dev = (NSTORPORT_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (!dev->miniport) {
        request->status = NB_STATUS_NO_SUCH_DEVICE;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&dev->lock);

    uint32_t length = request->buffer_length;
    if (length > dev->max_transfer_size)
        length = dev->max_transfer_size;

    NB_STATUS status = nb_send_sync(dev->miniport, NB_IRP_MJ_WRITE,
                                    request->buffer, length,
                                    &request->bytes_transferred);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        NB_LOG_ERROR(kernel, "STOR", "nstorport", "Write failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nstorport_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NSTORPORT_DEVICE *dev = (NSTORPORT_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NSTORPORT_IOCTL_GET_PORT_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 4) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = dev->port_number;
                info[1] = dev->max_transfer_size;
                info[2] = dev->max_segments;
                info[3] = dev->alignment;
                request->bytes_transferred = sizeof(uint32_t) * 4;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSTORPORT_IOCTL_GET_MAX_TRANSFER: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->max_transfer_size;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSTORPORT_IOCTL_GET_MAX_SEGMENTS: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->max_segments;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSTORPORT_IOCTL_GET_ALIGNMENT: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->alignment;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSTORPORT_IOCTL_RESET_BUS: {
            NB_LOG_INFO(kernel, "STOR", "nstorport", "Bus reset requested");
            request->status = NB_STATUS_SUCCESS;
            request->bytes_transferred = 0;
            break;
        }
        default:
            request->status = NB_STATUS_NOT_SUPPORTED;
            request->bytes_transferred = 0;
            break;
    }

    nb_lock_release(&dev->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nstorport_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NSTORPORT_DEVICE *dev = (NSTORPORT_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor = request->minor_function;

    if (minor == NB_PNP_MN_START_DEVICE) {
        NB_LOG_INFO(kernel, "STOR", "nstorport", "Starting storage port");

        nb_lock_acquire(&dev->lock);

        dev->max_transfer_size = NSTORPORT_MAX_TRANSFER_SIZE;
        dev->max_segments = NSTORPORT_MAX_SEGMENTS;
        dev->alignment = NSTORPORT_DEFAULT_ALIGNMENT;
        dev->scatter_gather = 1;
        dev->cache_line_size = 64;

        nb_lock_release(&dev->lock);

        NB_LOG_INFO(kernel, "STOR", "nstorport", "Storage port started");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_STOP_DEVICE) {
        NB_LOG_INFO(kernel, "STOR", "nstorport", "Stopping storage port");
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nstorport_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nstorport_read,
    .write = nstorport_write,
    .device_control = nstorport_device_control,
    .internal_device_control = NULL,
    .pnp = nstorport_pnp,
    .power = NULL
};

void nstorport_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nstorport", kernel, sizeof(NSTORPORT_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nstorport_dispatch);
        NB_LOG_INFO(kernel, "STOR", "nstorport", "Driver registered");
    }
}
