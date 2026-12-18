#include <nssd/nssd.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nssd_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nssd_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nssd_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nssd_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nssd_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NSSD_DEVICE *dev = (NSSD_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    NB_DEVICE_OBJECT *parent = device->parent;
    if (parent) {
        nb_request_forward(request, parent);
        nb_lock_release(&dev->lock);
        return request->status;
    }

    NB_STATUS status = kernel->read_sectors(
        request->offset / dev->sector_size,
        request->buffer_length / dev->sector_size,
        request->buffer);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "SSD", "nssd", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nssd_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NSSD_DEVICE *dev = (NSSD_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    NB_DEVICE_OBJECT *parent = device->parent;
    if (parent) {
        nb_request_forward(request, parent);
        nb_lock_release(&dev->lock);
        return request->status;
    }

    NB_STATUS status = kernel->write_sectors(
        request->offset / dev->sector_size,
        request->buffer_length / dev->sector_size,
        request->buffer);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "SSD", "nssd", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nssd_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NSSD_DEVICE *dev = (NSSD_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NSSD_IOCTL_GET_DISK_INFO: {
            if (request->buffer && request->buffer_length >= 12) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = (uint32_t)(dev->total_sectors & 0xFFFFFFFF);
                info[1] = (uint32_t)(dev->total_sectors >> 32);
                info[2] = dev->sector_size;
                request->bytes_transferred = 12;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSSD_IOCTL_GET_MAX_TRIM: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->max_trim_size;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSSD_IOCTL_IS_TRIM_SUPPORTED: {
            if (request->buffer && request->buffer_length >= sizeof(uint8_t)) {
                *(uint8_t *)request->buffer = dev->trim_supported;
                request->bytes_transferred = sizeof(uint8_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NSSD_IOCTL_SEND_TRIM: {
            if (!dev->trim_supported) {
                request->status = NB_STATUS_NOT_SUPPORTED;
                request->bytes_transferred = 0;
                break;
            }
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

static NB_STATUS nssd_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NSSD_DEVICE *dev = (NSSD_DEVICE *)device->device_extension;

    uint32_t minor_fn = request->minor_function;

    if (minor_fn == 0) {
        nb_lock_init(&dev->lock);

        dev->sector_size = kernel->sector_size ? kernel->sector_size : 512;
        dev->total_sectors = 0;
        dev->max_trim_size = 65536;
        dev->trim_supported = 1;

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nssd_unit", sizeof(NSSD_DEVICE));
        if (child_device) {
            NSSD_DEVICE *child_dev = (NSSD_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(NSSD_DEVICE));
        }

        NB_LOG_INFO(kernel, "SSD", "nssd", "SSD driver initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor_fn == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nssd_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nssd_read,
    .write = nssd_write,
    .device_control = nssd_device_control,
    .internal_device_control = NULL,
    .pnp = nssd_pnp,
    .power = NULL
};

void nssd_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nssd", kernel, sizeof(NSSD_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nssd_dispatch);
        NB_LOG_INFO(kernel, "SSD", "nssd", "Driver registered");
    }
}
