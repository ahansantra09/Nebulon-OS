#include <nvolmgr/nvolmgr.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nvolmgr_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLMGR_VOLUME *vol = (NVOLMGR_VOLUME *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (!vol->parent_partition) {
        request->status = NB_STATUS_NO_SUCH_DEVICE;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint32_t sector_size = vol->sector_size;
    uint64_t lba = request->offset / sector_size;
    uint32_t count = request->buffer_length / sector_size;
    if (count == 0) count = 1;

    uint64_t end_lba = lba + count;
    if (end_lba > vol->size_lba) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&vol->lock);

    NB_STATUS status = nb_send_sync(vol->parent_partition, NB_IRP_MJ_READ,
                                    request->buffer, count * sector_size,
                                    &request->bytes_transferred);

    nb_lock_release(&vol->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        NB_LOG_ERROR(kernel, "VOL", "nvolmgr", "Read failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvolmgr_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLMGR_VOLUME *vol = (NVOLMGR_VOLUME *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (!vol->parent_partition) {
        request->status = NB_STATUS_NO_SUCH_DEVICE;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint32_t sector_size = vol->sector_size;
    uint64_t lba = request->offset / sector_size;
    uint32_t count = request->buffer_length / sector_size;
    if (count == 0) count = 1;

    uint64_t end_lba = lba + count;
    if (end_lba > vol->size_lba) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&vol->lock);

    NB_STATUS status = nb_send_sync(vol->parent_partition, NB_IRP_MJ_WRITE,
                                    request->buffer, count * sector_size,
                                    &request->bytes_transferred);

    nb_lock_release(&vol->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        NB_LOG_ERROR(kernel, "VOL", "nvolmgr", "Write failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvolmgr_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLMGR_VOLUME *vol = (NVOLMGR_VOLUME *)device->device_extension;

    nb_lock_acquire(&vol->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NVOLMGR_IOCTL_GET_VOLUME_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 4 + sizeof(uint64_t) * 2) {
                uint8_t *buf = (uint8_t *)request->buffer;
                *(uint32_t *)(buf + 0)  = vol->volume_number;
                *(uint32_t *)(buf + 4)  = vol->sector_size;
                *(uint64_t *)(buf + 8)  = vol->offset_lba;
                *(uint64_t *)(buf + 16) = vol->size_lba;
                request->bytes_transferred = sizeof(uint32_t) * 4 + sizeof(uint64_t) * 2;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NVOLMGR_IOCTL_GET_VOLUME_NUMBER: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = vol->volume_number;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NVOLMGR_IOCTL_GET_VOLUME_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = vol->size_lba;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NVOLMGR_IOCTL_GET_OFFSET_LBA: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = vol->offset_lba;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NVOLMGR_IOCTL_GET_SECTOR_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = vol->sector_size;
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

    nb_lock_release(&vol->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvolmgr_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NVOLMGR_DEVICE *dev = (NVOLMGR_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor = request->minor_function;

    if (minor == NB_PNP_MN_START_DEVICE) {
        NB_LOG_INFO(kernel, "VOL", "nvolmgr", "Starting volume manager");

        nb_lock_acquire(&dev->lock);
        dev->volume_count = 0;
        nb_lock_release(&dev->lock);

        NB_DEVICE_OBJECT *vol_device = NULL;
        NB_STATUS status = nb_device_create(device->driver, &vol_device,
                                            "nvolmgr_volume", sizeof(NVOLMGR_VOLUME));
        if (status != NB_STATUS_SUCCESS || !vol_device) {
            NB_LOG_ERROR(kernel, "VOL", "nvolmgr", "Failed to create volume device");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        nb_device_set_parent(vol_device, device);

        NVOLMGR_VOLUME *vol = (NVOLMGR_VOLUME *)vol_device->device_extension;
        memset(vol, 0, sizeof(NVOLMGR_VOLUME));
        vol->parent_partition = device->parent;
        vol->sector_size = 512;
        nb_lock_init(&vol->lock);

        nb_lock_acquire(&dev->lock);
        vol->volume_number = dev->volume_count++;
        nb_lock_release(&dev->lock);

        NB_LOG_INFO(kernel, "VOL", "nvolmgr", "Volume manager started");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_STOP_DEVICE) {
        NB_LOG_INFO(kernel, "VOL", "nvolmgr", "Stopping volume manager");
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nvolmgr_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nvolmgr_read,
    .write = nvolmgr_write,
    .device_control = nvolmgr_device_control,
    .internal_device_control = NULL,
    .pnp = nvolmgr_pnp,
    .power = NULL
};

void nvolmgr_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nvolmgr", kernel, sizeof(NVOLMGR_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nvolmgr_dispatch);
        NB_LOG_INFO(kernel, "VOL", "nvolmgr", "Driver registered");
    }
}
