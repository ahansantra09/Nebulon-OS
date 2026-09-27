#include <nusbstor/nusbstor.h>
#include <stdint.h>
#include <string.h>

static uint32_t nusbstor_next_tag(USBSTOR_DEVICE *dev);
static NB_STATUS nusbstor_send_csw(USBSTOR_DEVICE *dev, USBSTOR_CSW *csw);
static NB_STATUS nusbstor_test_unit_ready(USBSTOR_DEVICE *dev);
static NB_STATUS nusbstor_inquiry(USBSTOR_DEVICE *dev, void *buffer, uint32_t size);
static NB_STATUS nusbstor_read_capacity(USBSTOR_DEVICE *dev);
static NB_STATUS nusbstor_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbstor_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbstor_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nusbstor_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static uint32_t nusbstor_next_tag(USBSTOR_DEVICE *dev)
{
    return ++dev->tag_counter;
}

static NB_STATUS nusbstor_send_csw(USBSTOR_DEVICE *dev, USBSTOR_CSW *csw)
{
    uint32_t received = 0;
    NB_STATUS status = nb_send_sync(dev->device, NB_IRP_MJ_READ, csw, sizeof(USBSTOR_CSW), &received);
    if (status != NB_STATUS_SUCCESS || received < sizeof(USBSTOR_CSW))
        return NB_STATUS_ERROR;

    if (csw->dCSWSignature != USBSTOR_CSW_SIGNATURE)
        return NB_STATUS_ERROR;

    return (csw->bCSWStatus == USBSTOR_CSW_STATUS_PASSED) ? NB_STATUS_SUCCESS : NB_STATUS_ERROR;
}

static NB_STATUS nusbstor_test_unit_ready(USBSTOR_DEVICE *dev)
{
    USBSTOR_CBW cbw;
    memset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = USBSTOR_CBW_SIGNATURE;
    cbw.dCBWTag = nusbstor_next_tag(dev);
    cbw.dCBWDataTransferLength = 0;
    cbw.bmCBWFlags = 0;
    cbw.bCBWLUN = dev->lun;
    cbw.bCBWCBLength = 6;
    cbw.CBWCB[0] = 0x00;

    uint32_t sent = 0;
    NB_STATUS status = nb_send_sync(dev->device, NB_IRP_MJ_WRITE, &cbw, sizeof(cbw), &sent);
    if (status != NB_STATUS_SUCCESS || sent < sizeof(cbw))
        return NB_STATUS_ERROR;

    USBSTOR_CSW csw;
    return nusbstor_send_csw(dev, &csw);
}

static NB_STATUS nusbstor_inquiry(USBSTOR_DEVICE *dev, void *buffer, uint32_t size)
{
    USBSTOR_CBW cbw;
    memset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = USBSTOR_CBW_SIGNATURE;
    cbw.dCBWTag = nusbstor_next_tag(dev);
    cbw.dCBWDataTransferLength = size;
    cbw.bmCBWFlags = 0x80;
    cbw.bCBWLUN = dev->lun;
    cbw.bCBWCBLength = 6;
    cbw.CBWCB[0] = 0x12;
    cbw.CBWCB[4] = size;

    uint32_t sent = 0;
    NB_STATUS status = nb_send_sync(dev->device, NB_IRP_MJ_WRITE, &cbw, sizeof(cbw), &sent);
    if (status != NB_STATUS_SUCCESS || sent < sizeof(cbw))
        return NB_STATUS_ERROR;

    uint32_t received = 0;
    status = nb_send_sync(dev->device, NB_IRP_MJ_READ, buffer, size, &received);
    if (status != NB_STATUS_SUCCESS || received < size)
        return NB_STATUS_ERROR;

    USBSTOR_CSW csw;
    return nusbstor_send_csw(dev, &csw);
}

static NB_STATUS nusbstor_read_capacity(USBSTOR_DEVICE *dev)
{
    typedef struct __attribute__((packed)) {
        uint32_t last_lba;
        uint32_t block_size;
    } CAP_DATA;

    USBSTOR_CBW cbw;
    memset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = USBSTOR_CBW_SIGNATURE;
    cbw.dCBWTag = nusbstor_next_tag(dev);
    cbw.dCBWDataTransferLength = sizeof(CAP_DATA);
    cbw.bmCBWFlags = 0x80;
    cbw.bCBWLUN = dev->lun;
    cbw.bCBWCBLength = 10;
    cbw.CBWCB[0] = 0x25;

    uint32_t sent = 0;
    NB_STATUS status = nb_send_sync(dev->device, NB_IRP_MJ_WRITE, &cbw, sizeof(cbw), &sent);
    if (status != NB_STATUS_SUCCESS || sent < sizeof(cbw))
        return NB_STATUS_ERROR;

    CAP_DATA cap_data;
    uint32_t received = 0;
    status = nb_send_sync(dev->device, NB_IRP_MJ_READ, &cap_data, sizeof(cap_data), &received);
    if (status != NB_STATUS_SUCCESS || received < sizeof(cap_data))
        return NB_STATUS_ERROR;

    dev->total_sectors = __builtin_bswap32(cap_data.last_lba) + 1;
    dev->sector_size = __builtin_bswap32(cap_data.block_size);
    if (dev->sector_size == 0)
        dev->sector_size = 512;

    USBSTOR_CSW csw;
    return nusbstor_send_csw(dev, &csw);
}

static NB_STATUS nusbstor_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    USBSTOR_DEVICE *dev = (USBSTOR_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t lba = request->offset / dev->sector_size;
    uint32_t count = request->buffer_length / dev->sector_size;
    if (count == 0) count = 1;

    USBSTOR_CBW cbw;
    memset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = USBSTOR_CBW_SIGNATURE;
    cbw.dCBWTag = nusbstor_next_tag(dev);
    cbw.dCBWDataTransferLength = request->buffer_length;
    cbw.bmCBWFlags = 0x80;
    cbw.bCBWLUN = dev->lun;
    cbw.bCBWCBLength = 10;
    cbw.CBWCB[0] = 0x28;
    cbw.CBWCB[2] = (lba >> 24) & 0xFF;
    cbw.CBWCB[3] = (lba >> 16) & 0xFF;
    cbw.CBWCB[4] = (lba >> 8) & 0xFF;
    cbw.CBWCB[5] = lba & 0xFF;
    cbw.CBWCB[7] = (count >> 8) & 0xFF;
    cbw.CBWCB[8] = count & 0xFF;

    uint32_t sent = 0;
    NB_STATUS status = nb_send_sync(device, NB_IRP_MJ_WRITE, &cbw, sizeof(cbw), &sent);
    if (status != NB_STATUS_SUCCESS || sent < sizeof(cbw)) {
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint32_t received = 0;
    status = nb_send_sync(device, NB_IRP_MJ_READ, request->buffer, request->buffer_length, &received);
    if (status != NB_STATUS_SUCCESS || received < request->buffer_length) {
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    USBSTOR_CSW csw;
    status = nusbstor_send_csw(dev, &csw);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "USBStor", "nusbstor", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nusbstor_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    USBSTOR_DEVICE *dev = (USBSTOR_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t lba = request->offset / dev->sector_size;
    uint32_t count = request->buffer_length / dev->sector_size;
    if (count == 0) count = 1;

    USBSTOR_CBW cbw;
    memset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = USBSTOR_CBW_SIGNATURE;
    cbw.dCBWTag = nusbstor_next_tag(dev);
    cbw.dCBWDataTransferLength = request->buffer_length;
    cbw.bmCBWFlags = 0x00;
    cbw.bCBWLUN = dev->lun;
    cbw.bCBWCBLength = 10;
    cbw.CBWCB[0] = 0x2A;
    cbw.CBWCB[2] = (lba >> 24) & 0xFF;
    cbw.CBWCB[3] = (lba >> 16) & 0xFF;
    cbw.CBWCB[4] = (lba >> 8) & 0xFF;
    cbw.CBWCB[5] = lba & 0xFF;
    cbw.CBWCB[7] = (count >> 8) & 0xFF;
    cbw.CBWCB[8] = count & 0xFF;

    uint32_t sent = 0;
    NB_STATUS status = nb_send_sync(device, NB_IRP_MJ_WRITE, &cbw, sizeof(cbw), &sent);
    if (status != NB_STATUS_SUCCESS || sent < sizeof(cbw)) {
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    status = nb_send_sync(device, NB_IRP_MJ_WRITE, request->buffer, request->buffer_length, &sent);
    if (status != NB_STATUS_SUCCESS || sent < request->buffer_length) {
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    USBSTOR_CSW csw;
    status = nusbstor_send_csw(dev, &csw);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "USBStor", "nusbstor", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nusbstor_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    USBSTOR_DEVICE *dev = (USBSTOR_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case USBSTOR_IOCTL_GET_DISK_INFO: {
            if (request->buffer && request->buffer_length >= 8) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = (uint32_t)(dev->total_sectors & 0xFFFFFFFF);
                info[1] = (uint32_t)(dev->total_sectors >> 32);
                info[2] = dev->sector_size;
                request->bytes_transferred = 12;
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

static NB_STATUS nusbstor_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    USBSTOR_DEVICE *dev = (USBSTOR_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        nb_lock_init(&dev->lock);
        dev->device = device;
        dev->lun = 0;
        dev->tag_counter = 0;

        NB_STATUS status = nusbstor_test_unit_ready(dev);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "USBStor", "nusbstor", "TEST UNIT READY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        uint8_t inquiry_buf[96];
        memset(inquiry_buf, 0, sizeof(inquiry_buf));
        status = nusbstor_inquiry(dev, inquiry_buf, sizeof(inquiry_buf));
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "USBStor", "nusbstor", "INQUIRY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        NB_LOG_INFO(kernel, "USBStor", "nusbstor", "USB storage device found");

        status = nusbstor_read_capacity(dev);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "USBStor", "nusbstor", "READ CAPACITY failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nusbstor_disk", sizeof(USBSTOR_DEVICE));
        if (child_device) {
            USBSTOR_DEVICE *child_dev = (USBSTOR_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(USBSTOR_DEVICE));
        }

        NB_LOG_INFO(kernel, "USBStor", "nusbstor", "Device initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nusbstor_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nusbstor_read,
    .write = nusbstor_write,
    .device_control = nusbstor_device_control,
    .internal_device_control = NULL,
    .pnp = nusbstor_pnp,
    .power = NULL
};

void nusbstor_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nusbstor", kernel, sizeof(USBSTOR_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nusbstor_dispatch);
        NB_LOG_INFO(kernel, "USBStor", "nusbstor", "Driver registered");
    }
}
