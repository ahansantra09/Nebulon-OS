#include <nusbuas/nusbuas.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nusbuas_send_command(NB_DEVICE_OBJECT *device,
                                      UAS_SCSI_COMMAND_IU *cmd_iu, void *data,
                                      uint32_t data_len);
static NB_STATUS nusbuas_inquiry(NB_DEVICE_OBJECT *device, NUSBUAS_CHILD *child);
static NB_STATUS nusbuas_read_capacity(NB_DEVICE_OBJECT *device, NUSBUAS_CHILD *child);
static NB_STATUS nusbuas_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbuas_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbuas_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbuas_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nusbuas_send_command(NB_DEVICE_OBJECT *device,
                                      UAS_SCSI_COMMAND_IU *cmd_iu, void *data,
                                      uint32_t data_len)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    NUSBUAS_DEVICE *dev = (NUSBUAS_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    void *iu_buf = kernel->alloc_zero_pool(sizeof(UAS_SCSI_COMMAND_IU));
    if (!iu_buf) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    memcpy(iu_buf, cmd_iu, sizeof(UAS_SCSI_COMMAND_IU));

    NB_STATUS status = nb_send_sync(dev->target, NB_IRP_MJ_WRITE,
                                    iu_buf, sizeof(UAS_SCSI_COMMAND_IU), NULL);
    kernel->free_pool(iu_buf);

    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&dev->lock);
        return status;
    }

    if (data && data_len > 0) {
        status = nb_send_sync(dev->target, NB_IRP_MJ_READ,
                              data, data_len, NULL);
        if (status != NB_STATUS_SUCCESS) {
            nb_lock_release(&dev->lock);
            return status;
        }
    }

    UAS_RESPONSE_IU rsp;
    memset(&rsp, 0, sizeof(rsp));
    status = nb_send_sync(dev->target, NB_IRP_MJ_READ,
                          &rsp, sizeof(rsp), NULL);

    nb_lock_release(&dev->lock);

    if (status != NB_STATUS_SUCCESS)
        return status;

    if (rsp.status != 0)
        return NB_STATUS_DEVICE_ERROR;

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nusbuas_inquiry(NB_DEVICE_OBJECT *device, NUSBUAS_CHILD *child)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint8_t *inquiry_data = kernel->alloc_zero_pool(96);
    if (!inquiry_data)
        return NB_STATUS_INSUFFICIENT_RESOURCES;

    UAS_SCSI_COMMAND_IU cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.iu_id = UAS_IU_COMMAND;
    cmd.lun = child->device_data->lun;
    cmd.cdb_length = 6;
    cmd.cdb[0] = UAS_CDB_INQUIRY;
    cmd.cdb[1] = 0;
    cmd.cdb[2] = 0;
    cmd.cdb[3] = 0;
    cmd.cdb[4] = 96;
    cmd.cdb[5] = 0;

    NB_STATUS status = nusbuas_send_command(device, &cmd, inquiry_data, 96);

    if (status == NB_STATUS_SUCCESS) {
        NB_LOG_INFO(kernel, "UAS", "nusbuas", "SCSI INQUIRY succeeded");
    }

    kernel->free_pool(inquiry_data);
    return status;
}

static NB_STATUS nusbuas_read_capacity(NB_DEVICE_OBJECT *device, NUSBUAS_CHILD *child)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint8_t *cap_data = kernel->alloc_zero_pool(8);
    if (!cap_data)
        return NB_STATUS_INSUFFICIENT_RESOURCES;

    UAS_SCSI_COMMAND_IU cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.iu_id = UAS_IU_COMMAND;
    cmd.lun = child->device_data->lun;
    cmd.cdb_length = 10;
    cmd.cdb[0] = UAS_CDB_READ_CAPACITY10;
    cmd.cdb[1] = 0;
    cmd.cdb[8] = 0;

    NB_STATUS status = nusbuas_send_command(device, &cmd, cap_data, 8);

    if (status == NB_STATUS_SUCCESS) {
        uint32_t last_lba = ((uint32_t)cap_data[0] << 24) |
                            ((uint32_t)cap_data[1] << 16) |
                            ((uint32_t)cap_data[2] << 8) |
                            (uint32_t)cap_data[3];
        uint32_t block_size = ((uint32_t)cap_data[4] << 24) |
                              ((uint32_t)cap_data[5] << 16) |
                              ((uint32_t)cap_data[6] << 8) |
                              (uint32_t)cap_data[7];

        child->total_sectors = last_lba + 1;
        child->sector_size = block_size ? block_size : 512;

        NB_LOG_INFO(kernel, "UAS", "nusbuas", "Read Capacity succeeded");
    }

    kernel->free_pool(cap_data);
    return status;
}

static NB_STATUS nusbuas_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NUSBUAS_CHILD *child = (NUSBUAS_CHILD *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (child->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint32_t sector_size = child->sector_size;
    uint64_t lba = request->offset / sector_size;
    uint32_t count = request->buffer_length / sector_size;
    if (count == 0) count = 1;

    uint64_t end_lba = lba + count;
    if (end_lba > child->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&child->lock);

    UAS_SCSI_COMMAND_IU cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.iu_id = UAS_IU_COMMAND;
    cmd.lun = child->device_data->lun;
    cmd.cdb_length = 10;
    cmd.cdb[0] = UAS_CDB_READ10;
    cmd.cdb[2] = (lba >> 24) & 0xFF;
    cmd.cdb[3] = (lba >> 16) & 0xFF;
    cmd.cdb[4] = (lba >> 8) & 0xFF;
    cmd.cdb[5] = lba & 0xFF;
    cmd.cdb[7] = (count >> 8) & 0xFF;
    cmd.cdb[8] = count & 0xFF;

    NB_STATUS status = nusbuas_send_command(device, &cmd,
                                            request->buffer, count * sector_size);

    nb_lock_release(&child->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = count * sector_size;
    } else {
        NB_LOG_ERROR(kernel, "UAS", "nusbuas", "Read failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nusbuas_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NUSBUAS_CHILD *child = (NUSBUAS_CHILD *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (child->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint32_t sector_size = child->sector_size;
    uint64_t lba = request->offset / sector_size;
    uint32_t count = request->buffer_length / sector_size;
    if (count == 0) count = 1;

    uint64_t end_lba = lba + count;
    if (end_lba > child->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nb_lock_acquire(&child->lock);

    UAS_SCSI_COMMAND_IU cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.iu_id = UAS_IU_COMMAND;
    cmd.lun = child->device_data->lun;
    cmd.cdb_length = 10;
    cmd.cdb[0] = UAS_CDB_WRITE10;
    cmd.cdb[2] = (lba >> 24) & 0xFF;
    cmd.cdb[3] = (lba >> 16) & 0xFF;
    cmd.cdb[4] = (lba >> 8) & 0xFF;
    cmd.cdb[5] = lba & 0xFF;
    cmd.cdb[7] = (count >> 8) & 0xFF;
    cmd.cdb[8] = count & 0xFF;

    NB_STATUS status = nusbuas_send_command(device, &cmd, NULL, 0);

    nb_lock_release(&child->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = count * sector_size;
    } else {
        NB_LOG_ERROR(kernel, "UAS", "nusbuas", "Write failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nusbuas_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NUSBUAS_CHILD *child = (NUSBUAS_CHILD *)device->device_extension;

    nb_lock_acquire(&child->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case NUSBUAS_IOCTL_GET_TOTAL_SECTORS: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = child->total_sectors;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case NUSBUAS_IOCTL_GET_SECTOR_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = child->sector_size;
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

    nb_lock_release(&child->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nusbuas_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NUSBUAS_DEVICE *dev = (NUSBUAS_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor = request->minor_function;

    if (minor == NB_PNP_MN_START_DEVICE) {
        NB_LOG_INFO(kernel, "UAS", "nusbuas", "Starting UAS device");

        NB_DEVICE_OBJECT *child_device = NULL;
        NB_STATUS status = nb_device_create(device->driver, &child_device,
                                            "nusbuas_disk", sizeof(NUSBUAS_CHILD));
        if (status != NB_STATUS_SUCCESS || !child_device) {
            NB_LOG_ERROR(kernel, "UAS", "nusbuas", "Failed to create child device");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        nb_device_set_parent(child_device, device);

        NUSBUAS_CHILD *child = (NUSBUAS_CHILD *)child_device->device_extension;
        memset(child, 0, sizeof(NUSBUAS_CHILD));
        child->device_data = dev;
        child->sector_size = 512;
        nb_lock_init(&child->lock);

        dev->target = child_device;

        nusbuas_inquiry(device, child);
        nusbuas_read_capacity(device, child);

        NB_LOG_INFO(kernel, "UAS", "nusbuas", "UAS device started");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor == NB_PNP_MN_STOP_DEVICE) {
        NB_LOG_INFO(kernel, "UAS", "nusbuas", "Stopping UAS device");
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nusbuas_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nusbuas_read,
    .write = nusbuas_write,
    .device_control = nusbuas_device_control,
    .internal_device_control = NULL,
    .pnp = nusbuas_pnp,
    .power = NULL
};

void nusbuas_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nusbuas", kernel, sizeof(NUSBUAS_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nusbuas_dispatch);
        NB_LOG_INFO(kernel, "UAS", "nusbuas", "Driver registered");
    }
}
