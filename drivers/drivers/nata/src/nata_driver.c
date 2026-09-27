#include <nata/nata.h>
#include <stdint.h>
#include <string.h>

static void nata_select_drive(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel);
static NB_STATUS nata_wait_bsy(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel);
static NB_STATUS nata_wait_drq(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel);
static NB_STATUS nata_identify(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel);
static NB_STATUS nata_read_sectors(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel, NB_REQUEST *request);
static NB_STATUS nata_write_sectors(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel, NB_REQUEST *request);
static NB_STATUS nata_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nata_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nata_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nata_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static void nata_select_drive(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel)
{
    kernel->io_write8(ata->io_base + ATA_DRIVE, 0xA0 | (ata->slave << 4));
}

static NB_STATUS nata_wait_bsy(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel)
{
    for (int i = 0; i < 1000000; i++) {
        uint8_t status = kernel->io_read8(ata->io_base + ATA_STATUS);
        if (!(status & ATA_SR_BSY))
            return NB_STATUS_SUCCESS;
    }
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nata_wait_drq(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel)
{
    for (int i = 0; i < 1000000; i++) {
        uint8_t status = kernel->io_read8(ata->io_base + ATA_STATUS);
        if (status & ATA_SR_ERR)
            return NB_STATUS_DEVICE_ERROR;
        if (status & ATA_SR_DRQ)
            return NB_STATUS_SUCCESS;
    }
    return NB_STATUS_IO_TIMEOUT;
}

static NB_STATUS nata_identify(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel)
{
    kernel->io_write8(ata->ctrl_base + 0, ATA_CTRL_NIEN);

    nata_select_drive(ata, kernel);

    kernel->io_write8(ata->io_base + ATA_SECCOUNT, 0);
    kernel->io_write8(ata->io_base + ATA_LBA_LOW, 0);
    kernel->io_write8(ata->io_base + ATA_LBA_MID, 0);
    kernel->io_write8(ata->io_base + ATA_LBA_HIGH, 0);

    kernel->io_write8(ata->io_base + ATA_COMMAND, ATA_CMD_IDENTIFY);

    for (int i = 0; i < 1000000; i++) {
        uint8_t status = kernel->io_read8(ata->io_base + ATA_STATUS);
        if (!(status & ATA_SR_BSY))
            break;
    }

    uint8_t status = kernel->io_read8(ata->io_base + ATA_STATUS);
    if (status == 0)
        return NB_STATUS_NOT_FOUND;

    if (status & ATA_SR_ERR)
        return NB_STATUS_DEVICE_ERROR;

    NB_STATUS result = nata_wait_drq(ata, kernel);
    if (result != NB_STATUS_SUCCESS)
        return result;

    uint16_t identify_buf[256];
    for (int i = 0; i < 256; i++) {
        identify_buf[i] = kernel->io_read8(ata->io_base + ATA_DATA) |
                          ((uint16_t)kernel->io_read8(ata->io_base + ATA_DATA + 1) << 8);
    }

    ata->total_sectors = ((uint64_t)identify_buf[103] << 48) |
                          ((uint64_t)identify_buf[102] << 32) |
                          ((uint64_t)identify_buf[101] << 16) |
                          (uint64_t)identify_buf[60];
    ata->sector_size = 512;
    ata->cylinders = identify_buf[1];
    ata->head_count = identify_buf[3];
    ata->sectors_per_track = identify_buf[6];

    if (ata->total_sectors == 0)
        ata->total_sectors = (uint64_t)ata->cylinders * ata->head_count * ata->sectors_per_track;

    kernel->io_write8(ata->ctrl_base + 0, 0);

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nata_read_sectors(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel, NB_REQUEST *request)
{
    uint64_t lba = request->offset / ata->sector_size;
    uint32_t count = request->buffer_length / ata->sector_size;
    if (count == 0) count = 1;

    nb_lock_acquire(&ata->lock);

    NB_STATUS status = nata_wait_bsy(ata, kernel);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&ata->lock);
        request->status = NB_STATUS_IO_TIMEOUT;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nata_select_drive(ata, kernel);

    status = nata_wait_bsy(ata, kernel);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&ata->lock);
        request->status = NB_STATUS_IO_TIMEOUT;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    kernel->io_write8(ata->io_base + ATA_SECCOUNT, count & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_LOW, lba & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_MID, (lba >> 8) & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_HIGH, (lba >> 16) & 0xFF);
    kernel->io_write8(ata->io_base + ATA_DRIVE, 0x40 | (ata->slave << 4) | ((lba >> 24) & 0x0F));
    kernel->io_write8(ata->io_base + ATA_COMMAND, ATA_CMD_READ_PIO);

    uint8_t *buf = (uint8_t *)request->buffer;
    uint32_t bytes_read = 0;

    for (uint32_t s = 0; s < count; s++) {
        status = nata_wait_drq(ata, kernel);
        if (status != NB_STATUS_SUCCESS) {
            nb_lock_release(&ata->lock);
            NB_LOG_ERROR(kernel, "ATA", "nata", "Read DRQ timeout");
            request->status = NB_STATUS_ERROR;
            request->bytes_transferred = bytes_read;
            nb_request_complete(request, request->status, bytes_read);
            return request->status;
        }

        for (int i = 0; i < 256; i++) {
            uint16_t word = kernel->io_read8(ata->io_base + ATA_DATA) |
                           ((uint16_t)kernel->io_read8(ata->io_base + ATA_DATA + 1) << 8);
            buf[bytes_read + i * 2] = word & 0xFF;
            buf[bytes_read + i * 2 + 1] = (word >> 8) & 0xFF;
        }
        bytes_read += ata->sector_size;
    }

    nb_lock_release(&ata->lock);

    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = bytes_read;
    nb_request_complete(request, request->status, bytes_read);
    return request->status;
}

static NB_STATUS nata_write_sectors(ATA_DEVICE *ata, NB_KERNEL_IFACE *kernel, NB_REQUEST *request)
{
    uint64_t lba = request->offset / ata->sector_size;
    uint32_t count = request->buffer_length / ata->sector_size;
    if (count == 0) count = 1;

    nb_lock_acquire(&ata->lock);

    NB_STATUS status = nata_wait_bsy(ata, kernel);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&ata->lock);
        request->status = NB_STATUS_IO_TIMEOUT;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    nata_select_drive(ata, kernel);

    status = nata_wait_bsy(ata, kernel);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&ata->lock);
        request->status = NB_STATUS_IO_TIMEOUT;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    kernel->io_write8(ata->io_base + ATA_SECCOUNT, count & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_LOW, lba & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_MID, (lba >> 8) & 0xFF);
    kernel->io_write8(ata->io_base + ATA_LBA_HIGH, (lba >> 16) & 0xFF);
    kernel->io_write8(ata->io_base + ATA_DRIVE, 0x40 | (ata->slave << 4) | ((lba >> 24) & 0x0F));
    kernel->io_write8(ata->io_base + ATA_COMMAND, ATA_CMD_WRITE_PIO);

    uint8_t *buf = (uint8_t *)request->buffer;
    uint32_t bytes_written = 0;

    for (uint32_t s = 0; s < count; s++) {
        status = nata_wait_drq(ata, kernel);
        if (status != NB_STATUS_SUCCESS) {
            nb_lock_release(&ata->lock);
            NB_LOG_ERROR(kernel, "ATA", "nata", "Write DRQ timeout");
            request->status = NB_STATUS_ERROR;
            request->bytes_transferred = bytes_written;
            nb_request_complete(request, request->status, bytes_written);
            return request->status;
        }

        for (int i = 0; i < 256; i++) {
            uint16_t word = buf[bytes_written + i * 2] |
                           ((uint16_t)buf[bytes_written + i * 2 + 1] << 8);
            kernel->io_write8(ata->io_base + ATA_DATA, word & 0xFF);
            kernel->io_write8(ata->io_base + ATA_DATA + 1, (word >> 8) & 0xFF);
        }
        bytes_written += ata->sector_size;
    }

    kernel->io_write8(ata->io_base + ATA_COMMAND, ATA_CMD_FLUSH_CACHE);

    for (int i = 0; i < 1000000; i++) {
        uint8_t st = kernel->io_read8(ata->io_base + ATA_STATUS);
        if (!(st & ATA_SR_BSY))
            break;
    }

    nb_lock_release(&ata->lock);

    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = bytes_written;
    nb_request_complete(request, request->status, bytes_written);
    return request->status;
}

static NB_STATUS nata_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    ATA_DEVICE *ata = (ATA_DEVICE *)device->device_extension;

    if (ata->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t end_lba = (request->offset + request->buffer_length + ata->sector_size - 1) / ata->sector_size;
    if (end_lba > ata->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    return nata_read_sectors(ata, kernel, request);
}

static NB_STATUS nata_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    ATA_DEVICE *ata = (ATA_DEVICE *)device->device_extension;

    if (ata->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t end_lba = (request->offset + request->buffer_length + ata->sector_size - 1) / ata->sector_size;
    if (end_lba > ata->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    return nata_write_sectors(ata, kernel, request);
}

static NB_STATUS nata_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    ATA_DEVICE *ata = (ATA_DEVICE *)device->device_extension;

    nb_lock_acquire(&ata->lock);

    uint32_t ioctl_code = request->minor_function;
    switch (ioctl_code) {
        case ATA_IOCTL_GET_TOTAL_SECTORS: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = ata->total_sectors;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case ATA_IOCTL_GET_SECTOR_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = ata->sector_size;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case ATA_IOCTL_GET_DRIVE_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 4) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = ata->io_base;
                info[1] = ata->cylinders;
                info[2] = ata->head_count;
                info[3] = ata->sectors_per_track;
                request->bytes_transferred = sizeof(uint32_t) * 4;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        default:
            request->status = NB_STATUS_NOT_SUPPORTED;
            request->bytes_transferred = 0;
            break;
    }

    nb_lock_release(&ata->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nata_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    ATA_DEVICE *ata = (ATA_DEVICE *)device->device_extension;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        nb_lock_init(&ata->lock);
        ata->io_base = ATA_PRIMARY_IO;
        ata->ctrl_base = ATA_PRIMARY_CTRL;
        ata->slave = 0;
        ata->total_sectors = 0;
        ata->sector_size = 512;

        kernel->io_write8(ata->ctrl_base, ATA_CTRL_NIEN);

        NB_STATUS status = nata_identify(ata, kernel);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "ATA", "nata", "IDENTIFY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        NB_LOG_INFO(kernel, "ATA", "nata", "Disk found");

        NB_DEVICE_OBJECT *child_device;
        status = nb_device_create(device->driver, &child_device,
                                   "nata_disk", sizeof(ATA_DEVICE));
        if (status == NB_STATUS_SUCCESS && child_device) {
            nb_device_set_parent(child_device, device);
            ATA_DEVICE *child_ata = (ATA_DEVICE *)child_device->device_extension;
            memcpy(child_ata, ata, sizeof(ATA_DEVICE));
        }

        NB_LOG_INFO(kernel, "ATA", "nata", "Device initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nata_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nata_read,
    .write = nata_write,
    .device_control = nata_device_control,
    .internal_device_control = NULL,
    .pnp = nata_pnp,
    .power = NULL
};

void nata_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nata", kernel, sizeof(ATA_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nata_dispatch);
        NB_LOG_INFO(kernel, "ATA", "nata", "Driver registered");
    }
}
