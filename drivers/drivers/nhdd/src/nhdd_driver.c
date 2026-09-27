#include <nhdd/nhdd.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nhdd_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nhdd_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nhdd_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nhdd_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nhdd_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NHDD_DEVICE *dev = (NHDD_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    if (dev->spun_down) {
        NB_LOG_WARN(kernel, "HDD", "nhdd", "Read while spun down");
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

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
        NB_LOG_ERROR(kernel, "HDD", "nhdd", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nhdd_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NHDD_DEVICE *dev = (NHDD_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    if (dev->spun_down) {
        NB_LOG_WARN(kernel, "HDD", "nhdd", "Write while spun down");
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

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
        NB_LOG_ERROR(kernel, "HDD", "nhdd", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nhdd_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NHDD_DEVICE *dev = (NHDD_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NHDD_IOCTL_GET_DISK_INFO: {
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
        case NHDD_IOCTL_GET_RPM: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->rpm;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NHDD_IOCTL_GET_CACHE_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->cache_size_mb;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NHDD_IOCTL_GET_NCQ_DEPTH: {
            if (request->buffer && request->buffer_length >= sizeof(uint8_t)) {
                *(uint8_t *)request->buffer = dev->ncq_depth;
                request->bytes_transferred = sizeof(uint8_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NHDD_IOCTL_SPIN_DOWN: {
            dev->spun_down = 1;
            NB_LOG_INFO(kernel, "HDD", "nhdd", "Disk spun down");
            request->status = NB_STATUS_SUCCESS;
            request->bytes_transferred = 0;
            break;
        }
        case NHDD_IOCTL_SPIN_UP: {
            dev->spun_down = 0;
            NB_LOG_INFO(kernel, "HDD", "nhdd", "Disk spun up");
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

static NB_STATUS nhdd_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NHDD_DEVICE *dev = (NHDD_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor_fn = request->minor_function;

    if (minor_fn == 0) {
        nb_lock_init(&dev->lock);

        dev->sector_size = kernel->sector_size ? kernel->sector_size : 512;
        dev->total_sectors = 0;
        dev->rpm = 7200;
        dev->cache_size_mb = 64;
        dev->ncq_depth = 32;
        dev->spun_down = 0;

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nhdd_unit", sizeof(NHDD_DEVICE));
        if (child_device) {
            NHDD_DEVICE *child_dev = (NHDD_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(NHDD_DEVICE));
        }

        NB_LOG_INFO(kernel, "HDD", "nhdd", "HDD driver initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor_fn == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nhdd_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nhdd_read,
    .write = nhdd_write,
    .device_control = nhdd_device_control,
    .internal_device_control = NULL,
    .pnp = nhdd_pnp,
    .power = NULL
};

void nhdd_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nhdd", kernel, sizeof(NHDD_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nhdd_dispatch);
        NB_LOG_INFO(kernel, "HDD", "nhdd", "Driver registered");
    }
}
