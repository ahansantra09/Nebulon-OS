#include <nclasspnp/nclasspnp.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nclasspnp_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NCLASSPNP_DEVICE *dev = (NCLASSPNP_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NCLASSPNP_IOCTL_GET_DEVICE_CLASS: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 3) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = dev->device_class;
                info[1] = dev->device_subclass;
                info[2] = dev->device_revision;
                request->bytes_transferred = sizeof(uint32_t) * 3;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NCLASSPNP_IOCTL_GET_CAPABILITIES: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->capabilities;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NCLASSPNP_IOCTL_GET_HARDWARE_ID: {
            uint32_t len = nb_strlen(dev->hardware_id) + 1;
            if (request->buffer && request->buffer_length >= len) {
                nb_strncpy((char *)request->buffer, dev->hardware_id, request->buffer_length);
                request->bytes_transferred = len;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NCLASSPNP_IOCTL_GET_COMPATIBLE_ID: {
            uint32_t len = nb_strlen(dev->compatible_id) + 1;
            if (request->buffer && request->buffer_length >= len) {
                nb_strncpy((char *)request->buffer, dev->compatible_id, request->buffer_length);
                request->bytes_transferred = len;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NCLASSPNP_IOCTL_GET_INSTANCE_ID: {
            uint32_t len = nb_strlen(dev->instance_id) + 1;
            if (request->buffer && request->buffer_length >= len) {
                nb_strncpy((char *)request->buffer, dev->instance_id, request->buffer_length);
                request->bytes_transferred = len;
            }
            request->status = NB_STATUS_SUCCESS;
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

static NB_STATUS nclasspnp_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NCLASSPNP_DEVICE *dev = (NCLASSPNP_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor = request->minor_function;

    if (minor == NB_PNP_MN_START_DEVICE) {
        NB_LOG_INFO(kernel, "PNP", "nclasspnp", "Starting PnP class device");

        nb_lock_acquire(&dev->lock);

        dev->capabilities = NCLASSPNP_CAP_DMA | NCLASSPNP_CAP_BUS_MASTER |
                            NCLASSPNP_CAP_INTERRUPT;

        if (device->parent) {
            dev->device_class = NCLASSPNP_CLASS_STORAGE;
        }

        nb_lock_release(&dev->lock);

        NB_LOG_INFO(kernel, "PNP", "nclasspnp", "PnP class device started");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_STOP_DEVICE) {
        NB_LOG_INFO(kernel, "PNP", "nclasspnp", "Stopping PnP class device");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_QUERY_CAPABILITIES) {
        if (request->buffer && request->buffer_length >= sizeof(NB_DEVICE_CAPABILITIES)) {
            NB_DEVICE_CAPABILITIES *caps = (NB_DEVICE_CAPABILITIES *)request->buffer;
            caps->bus_master = (dev->capabilities & NCLASSPNP_CAP_BUS_MASTER) ? 1 : 0;
            caps->io_port = (dev->capabilities & NCLASSPNP_CAP_IO_PORT) ? 1 : 0;
            caps->interrupt_capable = (dev->capabilities & NCLASSPNP_CAP_INTERRUPT) ? 1 : 0;
            caps->memory_mapped = (dev->capabilities & NCLASSPNP_CAP_MEMORY_MAPPED) ? 1 : 0;
            caps->dma_32bit = (dev->capabilities & NCLASSPNP_CAP_DMA) ? 1 : 0;
            request->bytes_transferred = sizeof(NB_DEVICE_CAPABILITIES);
        }
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nclasspnp_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = NULL,
    .write = NULL,
    .device_control = nclasspnp_device_control,
    .internal_device_control = NULL,
    .pnp = nclasspnp_pnp,
    .power = NULL
};

void nclasspnp_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nclasspnp", kernel, sizeof(NCLASSPNP_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nclasspnp_dispatch);
        NB_LOG_INFO(kernel, "PNP", "nclasspnp", "Driver registered");
    }
}
