#include <nscsi/nscsi.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nscsi_send_inquiry(SCSI_DEVICE *scsi);
static NB_STATUS nscsi_send_read_capacity(SCSI_DEVICE *scsi);
static NB_STATUS nscsi_read_10(SCSI_DEVICE *scsi, NB_REQUEST *request);
static NB_STATUS nscsi_read_16(SCSI_DEVICE *scsi, NB_REQUEST *request);
static NB_STATUS nscsi_write_10(SCSI_DEVICE *scsi, NB_REQUEST *request);
static NB_STATUS nscsi_write_16(SCSI_DEVICE *scsi, NB_REQUEST *request);
static NB_STATUS nscsi_send_start_stop(SCSI_DEVICE *scsi, int start);
static NB_STATUS nscsi_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nscsi_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nscsi_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nscsi_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nscsi_send_inquiry(SCSI_DEVICE *scsi)
{
    uint8_t cdb[SCSI_CDB_10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_INQUIRY;
    cdb[4] = 96;

    memset(scsi->inquiry_data, 0, sizeof(scsi->inquiry_data));
    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_6,
                          scsi->inquiry_data, 96, 0);
}

static NB_STATUS nscsi_send_read_capacity(SCSI_DEVICE *scsi)
{
    uint8_t cdb[SCSI_CDB_10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_READ_CAPACITY_10;

    SCSI_READ_CAPACITY_10_DATA cap_data;
    memset(&cap_data, 0, sizeof(cap_data));

    NB_STATUS status = scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_10,
                                       &cap_data, sizeof(cap_data), 0);
    if (status == NB_STATUS_SUCCESS) {
        scsi->total_sectors = __builtin_bswap32(cap_data.last_lba) + 1;
        scsi->sector_size = __builtin_bswap32(cap_data.block_size);
        if (scsi->sector_size == 0)
            scsi->sector_size = 512;
    }
    return status;
}

static NB_STATUS nscsi_read_10(SCSI_DEVICE *scsi, NB_REQUEST *request)
{
    uint64_t lba = request->offset / scsi->sector_size;
    uint32_t count = request->buffer_length / scsi->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[SCSI_CDB_10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_READ_10;
    cdb[2] = (lba >> 24) & 0xFF;
    cdb[3] = (lba >> 16) & 0xFF;
    cdb[4] = (lba >> 8) & 0xFF;
    cdb[5] = lba & 0xFF;
    cdb[7] = (count >> 8) & 0xFF;
    cdb[8] = count & 0xFF;

    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_10,
                          request->buffer, request->buffer_length, 0);
}

static NB_STATUS nscsi_read_16(SCSI_DEVICE *scsi, NB_REQUEST *request)
{
    uint64_t lba = request->offset / scsi->sector_size;
    uint32_t count = request->buffer_length / scsi->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[SCSI_CDB_16];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_READ_16;
    cdb[2] = (lba >> 56) & 0xFF;
    cdb[3] = (lba >> 48) & 0xFF;
    cdb[4] = (lba >> 40) & 0xFF;
    cdb[5] = (lba >> 32) & 0xFF;
    cdb[6] = (lba >> 24) & 0xFF;
    cdb[7] = (lba >> 16) & 0xFF;
    cdb[8] = (lba >> 8) & 0xFF;
    cdb[9] = lba & 0xFF;
    cdb[10] = (count >> 24) & 0xFF;
    cdb[11] = (count >> 16) & 0xFF;
    cdb[12] = (count >> 8) & 0xFF;
    cdb[13] = count & 0xFF;

    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_16,
                          request->buffer, request->buffer_length, 0);
}

static NB_STATUS nscsi_write_10(SCSI_DEVICE *scsi, NB_REQUEST *request)
{
    uint64_t lba = request->offset / scsi->sector_size;
    uint32_t count = request->buffer_length / scsi->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[SCSI_CDB_10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_WRITE_10;
    cdb[2] = (lba >> 24) & 0xFF;
    cdb[3] = (lba >> 16) & 0xFF;
    cdb[4] = (lba >> 8) & 0xFF;
    cdb[5] = lba & 0xFF;
    cdb[7] = (count >> 8) & 0xFF;
    cdb[8] = count & 0xFF;

    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_10,
                          request->buffer, request->buffer_length, 1);
}

static NB_STATUS nscsi_write_16(SCSI_DEVICE *scsi, NB_REQUEST *request)
{
    uint64_t lba = request->offset / scsi->sector_size;
    uint32_t count = request->buffer_length / scsi->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[SCSI_CDB_16];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_WRITE_16;
    cdb[2] = (lba >> 56) & 0xFF;
    cdb[3] = (lba >> 48) & 0xFF;
    cdb[4] = (lba >> 40) & 0xFF;
    cdb[5] = (lba >> 32) & 0xFF;
    cdb[6] = (lba >> 24) & 0xFF;
    cdb[7] = (lba >> 16) & 0xFF;
    cdb[8] = (lba >> 8) & 0xFF;
    cdb[9] = lba & 0xFF;
    cdb[10] = (count >> 24) & 0xFF;
    cdb[11] = (count >> 16) & 0xFF;
    cdb[12] = (count >> 8) & 0xFF;
    cdb[13] = count & 0xFF;

    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_16,
                          request->buffer, request->buffer_length, 1);
}

static NB_STATUS nscsi_send_start_stop(SCSI_DEVICE *scsi, int start)
{
    uint8_t cdb[SCSI_CDB_6];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_START_STOP_UNIT;
    cdb[4] = start ? 0x01 : 0x00;

    return scsi->send_cdb(scsi->controller_data, cdb, SCSI_CDB_6, NULL, 0, 0);
}

static NB_STATUS nscsi_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SCSI_DEVICE *scsi = (SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&scsi->lock);

    NB_STATUS status;
    if (scsi->total_sectors > 0xFFFFFFFF) {
        status = nscsi_read_16(scsi, request);
    } else {
        status = nscsi_read_10(scsi, request);
    }

    nb_lock_release(&scsi->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "SCSI", "nscsi", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nscsi_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SCSI_DEVICE *scsi = (SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&scsi->lock);

    NB_STATUS status;
    if (scsi->total_sectors > 0xFFFFFFFF) {
        status = nscsi_write_16(scsi, request);
    } else {
        status = nscsi_write_10(scsi, request);
    }

    if (status == NB_STATUS_SUCCESS) {
        uint8_t flush_cdb[SCSI_CDB_6];
        memset(flush_cdb, 0, sizeof(flush_cdb));
        flush_cdb[0] = 0x35;
        scsi->send_cdb(scsi->controller_data, flush_cdb, SCSI_CDB_6, NULL, 0, 1);
    }

    nb_lock_release(&scsi->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "SCSI", "nscsi", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nscsi_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SCSI_DEVICE *scsi = (SCSI_DEVICE *)device->device_extension;

    nb_lock_acquire(&scsi->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case 0: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = scsi->total_sectors;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case 1: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = scsi->sector_size;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case 2: {
            if (request->buffer && request->buffer_length >= 96) {
                memcpy(request->buffer, scsi->inquiry_data, 96);
                request->bytes_transferred = 96;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        default:
            request->status = NB_STATUS_NOT_SUPPORTED;
            request->bytes_transferred = 0;
            break;
    }

    nb_lock_release(&scsi->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nscsi_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SCSI_DEVICE *scsi = (SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        nb_lock_init(&scsi->lock);

        NB_STATUS status = nscsi_send_inquiry(scsi);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "SCSI", "nscsi", "INQUIRY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        NB_LOG_INFO(kernel, "SCSI", "nscsi", "Device found");

        status = nscsi_send_read_capacity(scsi);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "SCSI", "nscsi", "READ CAPACITY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        nscsi_send_start_stop(scsi, 1);

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nscsi_disk", sizeof(SCSI_DEVICE));
        if (child_device) {
            SCSI_DEVICE *child_scsi = (SCSI_DEVICE *)child_device->device_extension;
            memcpy(child_scsi, scsi, sizeof(SCSI_DEVICE));
        }

        NB_LOG_INFO(kernel, "SCSI", "nscsi", "Device initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        nscsi_send_start_stop(scsi, 0);
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nscsi_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nscsi_read,
    .write = nscsi_write,
    .device_control = nscsi_device_control,
    .internal_device_control = NULL,
    .pnp = nscsi_pnp,
    .power = NULL
};

void nscsi_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nscsi", kernel, sizeof(SCSI_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nscsi_dispatch);
        NB_LOG_INFO(kernel, "SCSI", "nscsi", "Driver registered");
    }
}
