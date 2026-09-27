#include <ndisk/ndisk.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS ndisk_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS ndisk_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS ndisk_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS ndisk_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS ndisk_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NDISK_DEVICE *dev = (NDISK_DEVICE *)device->device_extension;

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
        NB_LOG_ERROR(kernel, "Disk", "ndisk", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS ndisk_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NDISK_DEVICE *dev = (NDISK_DEVICE *)device->device_extension;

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
        NB_LOG_ERROR(kernel, "Disk", "ndisk", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS ndisk_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NDISK_DEVICE *dev = (NDISK_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NDISK_IOCTL_GET_DISK_INFO: {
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
        case NDISK_IOCTL_GET_MODEL: {
            if (request->buffer && request->buffer_length >= 41) {
                memcpy(request->buffer, dev->model, 41);
                request->bytes_transferred = 41;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NDISK_IOCTL_GET_SERIAL: {
            if (request->buffer && request->buffer_length >= 21) {
                memcpy(request->buffer, dev->serial, 21);
                request->bytes_transferred = 21;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NDISK_IOCTL_GET_FIRMWARE: {
            if (request->buffer && request->buffer_length >= 9) {
                memcpy(request->buffer, dev->firmware, 9);
                request->bytes_transferred = 9;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NDISK_IOCTL_GET_DISK_TYPE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->disk_type;
                request->bytes_transferred = sizeof(uint32_t);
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

static NB_STATUS ndisk_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NDISK_DEVICE *dev = (NDISK_DEVICE *)device->device_extension;

    uint32_t minor_fn = request->minor_function;

    if (minor_fn == 0) {
        nb_lock_init(&dev->lock);

        dev->sector_size = kernel->sector_size ? kernel->sector_size : 512;
        dev->total_sectors = 0;
        dev->disk_type = NDISK_TYPE_HDD;
        memset(dev->model, 0, sizeof(dev->model));
        memset(dev->serial, 0, sizeof(dev->serial));
        memset(dev->firmware, 0, sizeof(dev->firmware));

        nb_strncpy(dev->model, "Generic Disk", sizeof(dev->model));
        nb_strncpy(dev->serial, "N/A", sizeof(dev->serial));
        nb_strncpy(dev->firmware, "1.0", sizeof(dev->firmware));

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "ndisk_unit", sizeof(NDISK_DEVICE));
        if (child_device) {
            NDISK_DEVICE *child_dev = (NDISK_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(NDISK_DEVICE));
        }

        NB_LOG_INFO(kernel, "Disk", "ndisk", "Disk class driver initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor_fn == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE ndisk_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = ndisk_read,
    .write = ndisk_write,
    .device_control = ndisk_device_control,
    .internal_device_control = NULL,
    .pnp = ndisk_pnp,
    .power = NULL
};

void ndisk_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "ndisk", kernel, sizeof(NDISK_DEVICE));
    if (driver) {
        nb_driver_register(driver, &ndisk_dispatch);
        NB_LOG_INFO(kernel, "Disk", "ndisk", "Driver registered");
    }
}
