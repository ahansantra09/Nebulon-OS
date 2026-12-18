#include <nvirtioscsi/nvirtioscsi.h>
#include <stdint.h>
#include <string.h>

static void scsi_vio_write32(VIRTIO_SCSI_DEVICE *dev, uint32_t offset, uint32_t value);
static uint32_t scsi_vio_read32(VIRTIO_SCSI_DEVICE *dev, uint32_t offset);
static uint16_t scsi_alloc_desc(VIRTIO_SCSI_DEVICE *dev);
static void scsi_free_desc(VIRTIO_SCSI_DEVICE *dev, uint16_t idx);
static NB_STATUS scsi_submit(VIRTIO_SCSI_DEVICE *dev,
                              uint16_t *chain, uint16_t chain_len);
static uint32_t scsi_next_tag(VIRTIO_SCSI_DEVICE *dev);
static NB_STATUS scsi_send_cdb(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                uint8_t *cdb, uint8_t cdb_len,
                                void *data_buf, uint32_t data_len, int is_write);
static NB_STATUS nvirtioscsi_send_inquiry(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel, void *buf, uint32_t len);
static NB_STATUS nvirtioscsi_read_capacity(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel);
static NB_STATUS nvirtioscsi_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioscsi_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioscsi_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioscsi_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static void scsi_vio_write32(VIRTIO_SCSI_DEVICE *dev, uint32_t offset, uint32_t value)
{
    dev->regs[offset / 4] = value;
}

static uint32_t scsi_vio_read32(VIRTIO_SCSI_DEVICE *dev, uint32_t offset)
{
    return dev->regs[offset / 4];
}

static uint16_t scsi_alloc_desc(VIRTIO_SCSI_DEVICE *dev)
{
    if (dev->num_free == 0)
        return 0xFFFF;
    uint16_t idx = dev->free_head;
    dev->free_head = dev->desc[idx].next;
    dev->num_free--;
    return idx;
}

static void scsi_free_desc(VIRTIO_SCSI_DEVICE *dev, uint16_t idx)
{
    dev->desc[idx].next = dev->free_head;
    dev->free_head = idx;
    dev->num_free++;
}

static NB_STATUS scsi_submit(VIRTIO_SCSI_DEVICE *dev,
                              uint16_t *chain, uint16_t chain_len)
{
    uint16_t head = chain[0];
    for (uint16_t i = 0; i < chain_len - 1; i++) {
        dev->desc[chain[i]].next = chain[i + 1];
        dev->desc[chain[i]].flags |= VIRTIO_VRING_DESC_F_NEXT;
    }
    dev->desc[chain[chain_len - 1]].flags &= ~VIRTIO_VRING_DESC_F_NEXT;

    uint16_t avail_idx = dev->avail->idx;
    dev->avail->ring[avail_idx % dev->queue_size] = head;
    __sync_synchronize();
    dev->avail->idx = avail_idx + 1;

    scsi_vio_write32(dev, VIRTIO_SCSI_REG_QUEUE_NOTIFY, VIRTIO_SCSI_VQ_REQUESTS);

    for (int i = 0; i < 1000000; i++) {
        if (dev->used->idx != dev->last_used_idx)
            break;
    }

    if (dev->used->idx == dev->last_used_idx)
        return NB_STATUS_ERROR;

    __sync_synchronize();
    dev->last_used_idx = dev->used->idx;
    return NB_STATUS_SUCCESS;
}

static uint32_t scsi_next_tag(VIRTIO_SCSI_DEVICE *dev)
{
    return ++dev->tag_counter;
}

static NB_STATUS scsi_send_cdb(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel,
                                uint8_t *cdb, uint8_t cdb_len,
                                void *data_buf, uint32_t data_len, int is_write)
{
    VIRTIO_SCSI_REQ_HEADER *req = kernel->alloc_zero_pool(sizeof(VIRTIO_SCSI_REQ_HEADER));
    VIRTIO_SCSI_RESP_HEADER *resp = kernel->alloc_zero_pool(sizeof(VIRTIO_SCSI_RESP_HEADER));
    if (!req || !resp) {
        if (req) kernel->free_pool(req);
        if (resp) kernel->free_pool(resp);
        return NB_STATUS_ERROR;
    }

    memset(req->lun, 0, sizeof(req->lun));
    uint32_t tag = scsi_next_tag(dev);
    req->tag[0] = (tag >> 24) & 0xFF;
    req->tag[1] = (tag >> 16) & 0xFF;
    req->tag[2] = (tag >> 8) & 0xFF;
    req->tag[3] = tag & 0xFF;
    req->cdb_length = cdb_len;
    memcpy(req->cdb, cdb, cdb_len);

    uint16_t req_d = scsi_alloc_desc(dev);
    uint16_t data_d = 0xFFFF;
    uint16_t resp_d = scsi_alloc_desc(dev);

    if (req_d == 0xFFFF || resp_d == 0xFFFF) {
        if (req_d != 0xFFFF) scsi_free_desc(dev, req_d);
        if (resp_d != 0xFFFF) scsi_free_desc(dev, resp_d);
        kernel->free_pool(req);
        kernel->free_pool(resp);
        return NB_STATUS_ERROR;
    }

    dev->desc[req_d].addr = (uint64_t)req;
    dev->desc[req_d].len = sizeof(VIRTIO_SCSI_REQ_HEADER);
    dev->desc[req_d].flags = 0;

    dev->desc[resp_d].addr = (uint64_t)resp;
    dev->desc[resp_d].len = sizeof(VIRTIO_SCSI_RESP_HEADER);
    dev->desc[resp_d].flags = VIRTIO_VRING_DESC_F_WRITE;

    uint16_t chain[3];
    uint16_t chain_len = 0;
    chain[chain_len++] = req_d;

    if (data_buf && data_len > 0) {
        data_d = scsi_alloc_desc(dev);
        if (data_d == 0xFFFF) {
            scsi_free_desc(dev, req_d);
            scsi_free_desc(dev, resp_d);
            kernel->free_pool(req);
            kernel->free_pool(resp);
            return NB_STATUS_ERROR;
        }
        dev->desc[data_d].addr = (uint64_t)data_buf;
        dev->desc[data_d].len = data_len;
        dev->desc[data_d].flags = is_write ? 0 : VIRTIO_VRING_DESC_F_WRITE;
        chain[chain_len++] = data_d;
    }

    chain[chain_len++] = resp_d;

    NB_STATUS result = scsi_submit(dev, chain, chain_len);

    NB_STATUS final_status = NB_STATUS_ERROR;
    if (result == NB_STATUS_SUCCESS && resp->response == VIRTIO_SCSI_S_OK) {
        final_status = NB_STATUS_SUCCESS;
    }

    if (req_d != 0xFFFF) scsi_free_desc(dev, req_d);
    if (data_d != 0xFFFF) scsi_free_desc(dev, data_d);
    if (resp_d != 0xFFFF) scsi_free_desc(dev, resp_d);
    kernel->free_pool(req);
    kernel->free_pool(resp);

    return final_status;
}

static NB_STATUS nvirtioscsi_send_inquiry(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel, void *buf, uint32_t len)
{
    uint8_t cdb[6];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_INQUIRY;
    cdb[4] = len & 0xFF;
    return scsi_send_cdb(dev, kernel, cdb, 6, buf, len, 0);
}

static NB_STATUS nvirtioscsi_read_capacity(VIRTIO_SCSI_DEVICE *dev, NB_KERNEL_IFACE *kernel)
{
    typedef struct __attribute__((packed)) {
        uint32_t last_lba;
        uint32_t block_size;
    } CAP_DATA;

    uint8_t cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_READ_CAPACITY_10;

    CAP_DATA cap_data;
    memset(&cap_data, 0, sizeof(cap_data));

    NB_STATUS status = scsi_send_cdb(dev, kernel, cdb, 10, &cap_data, sizeof(cap_data), 0);
    if (status == NB_STATUS_SUCCESS) {
        dev->total_sectors = __builtin_bswap32(cap_data.last_lba) + 1;
        dev->sector_size = __builtin_bswap32(cap_data.block_size);
        if (dev->sector_size == 0)
            dev->sector_size = 512;
    }
    return status;
}

static NB_STATUS nvirtioscsi_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_SCSI_DEVICE *dev = (VIRTIO_SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t lba = request->offset / dev->sector_size;
    uint32_t count = request->buffer_length / dev->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_READ_10;
    cdb[2] = (lba >> 24) & 0xFF;
    cdb[3] = (lba >> 16) & 0xFF;
    cdb[4] = (lba >> 8) & 0xFF;
    cdb[5] = lba & 0xFF;
    cdb[7] = (count >> 8) & 0xFF;
    cdb[8] = count & 0xFF;

    NB_STATUS status = scsi_send_cdb(dev, kernel, cdb, 10, request->buffer, request->buffer_length, 0);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "VirtIO-SCSI", "nvirtioscsi", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvirtioscsi_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_SCSI_DEVICE *dev = (VIRTIO_SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t lba = request->offset / dev->sector_size;
    uint32_t count = request->buffer_length / dev->sector_size;
    if (count == 0) count = 1;

    uint8_t cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = SCSI_CMD_WRITE_10;
    cdb[2] = (lba >> 24) & 0xFF;
    cdb[3] = (lba >> 16) & 0xFF;
    cdb[4] = (lba >> 8) & 0xFF;
    cdb[5] = lba & 0xFF;
    cdb[7] = (count >> 8) & 0xFF;
    cdb[8] = count & 0xFF;

    NB_STATUS status = scsi_send_cdb(dev, kernel, cdb, 10, request->buffer, request->buffer_length, 1);

    nb_lock_release(&dev->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "VirtIO-SCSI", "nvirtioscsi", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvirtioscsi_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_SCSI_DEVICE *dev = (VIRTIO_SCSI_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case 0: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = dev->total_sectors;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case 1: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = dev->sector_size;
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

static NB_STATUS nvirtioscsi_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_SCSI_DEVICE *dev = (VIRTIO_SCSI_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor_fn = request->minor_function;

    if (minor_fn == 0) {
        nb_lock_init(&dev->lock);

        dev->io_base = device->device_node->resource_count > 0 ? (uint32_t)device->device_node->resources[0].base : 0xC400;
        dev->regs = (volatile uint32_t *)(uint64_t)dev->io_base;

        scsi_vio_write32(dev, VIRTIO_SCSI_REG_STATUS, 0);
        scsi_vio_write32(dev, VIRTIO_SCSI_REG_STATUS,
            VIRTIO_SCSI_STATUS_ACKNOWLEDGE | VIRTIO_SCSI_STATUS_DRIVER);

        uint32_t host_features = scsi_vio_read32(dev, VIRTIO_SCSI_REG_DEVICE_FEATURES);
        (void)host_features;
        scsi_vio_write32(dev, VIRTIO_SCSI_REG_DRIVER_FEATURES, 0);

        scsi_vio_write32(dev, VIRTIO_SCSI_REG_QUEUE_SELECT, VIRTIO_SCSI_VQ_REQUESTS);
        dev->queue_size = scsi_vio_read32(dev, VIRTIO_SCSI_REG_QUEUE_SIZE);
        if (dev->queue_size == 0 || dev->queue_size > VIRTIO_SCSI_QUEUE_SIZE)
            dev->queue_size = VIRTIO_SCSI_QUEUE_SIZE;

        uint32_t desc_size = dev->queue_size * sizeof(SCSI_VRING_DESCRIPTOR);
        uint32_t avail_size = sizeof(SCSI_VRING_AVAILABLE) + dev->queue_size * sizeof(uint16_t);
        uint32_t used_size = sizeof(SCSI_VRING_USED) + dev->queue_size * sizeof(SCSI_VRING_USED_ELEMENT);

        dev->desc = kernel->alloc_zero_pool(desc_size);
        dev->avail = kernel->alloc_zero_pool(avail_size);
        dev->used = kernel->alloc_zero_pool(used_size);

        if (!dev->desc || !dev->avail || !dev->used) {
            NB_LOG_ERROR(kernel, "VirtIO-SCSI", "nvirtioscsi", "Failed to allocate virtqueue");
            scsi_vio_write32(dev, VIRTIO_SCSI_REG_STATUS, VIRTIO_SCSI_STATUS_FAILED);
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        dev->desc_phys = (uint32_t)(uint64_t)dev->desc;
        dev->avail_phys = (uint32_t)(uint64_t)dev->avail;
        dev->used_phys = (uint32_t)(uint64_t)dev->used;

        scsi_vio_write32(dev, VIRTIO_SCSI_REG_QUEUE_ADDR, dev->desc_phys);

        dev->free_head = 0;
        dev->num_free = dev->queue_size;
        dev->last_used_idx = 0;
        dev->sector_size = 512;
        dev->tag_counter = 0;

        for (uint16_t i = 0; i < dev->queue_size - 1; i++)
            dev->desc[i].next = i + 1;
        dev->desc[dev->queue_size - 1].next = 0xFFFF;

        scsi_vio_write32(dev, VIRTIO_SCSI_REG_STATUS,
            VIRTIO_SCSI_STATUS_ACKNOWLEDGE | VIRTIO_SCSI_STATUS_DRIVER | VIRTIO_SCSI_STATUS_DRIVER_OK);

        uint8_t inquiry_buf[96];
        memset(inquiry_buf, 0, sizeof(inquiry_buf));
        NB_STATUS status = nvirtioscsi_send_inquiry(dev, kernel, inquiry_buf, sizeof(inquiry_buf));
        if (status == NB_STATUS_SUCCESS)
            NB_LOG_INFO(kernel, "VirtIO-SCSI", "nvirtioscsi", "Device found");

        status = nvirtioscsi_read_capacity(dev, kernel);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "VirtIO-SCSI", "nvirtioscsi", "READ CAPACITY failed");
        }

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nvirtioscsi_disk", sizeof(VIRTIO_SCSI_DEVICE));
        if (child_device) {
            VIRTIO_SCSI_DEVICE *child_dev = (VIRTIO_SCSI_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(VIRTIO_SCSI_DEVICE));
        }

        NB_LOG_INFO(kernel, "VirtIO-SCSI", "nvirtioscsi", "Device initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor_fn == 1) {
        scsi_vio_write32(dev, VIRTIO_SCSI_REG_STATUS, 0);
        if (dev->desc) kernel->free_pool(dev->desc);
        if (dev->avail) kernel->free_pool(dev->avail);
        if (dev->used) kernel->free_pool(dev->used);
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nvirtioscsi_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nvirtioscsi_read,
    .write = nvirtioscsi_write,
    .device_control = nvirtioscsi_device_control,
    .internal_device_control = NULL,
    .pnp = nvirtioscsi_pnp,
    .power = NULL
};

void nvirtioscsi_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nvirtioscsi", kernel, sizeof(VIRTIO_SCSI_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nvirtioscsi_dispatch);
        NB_LOG_INFO(kernel, "VirtIO-SCSI", "nvirtioscsi", "Driver registered");
    }
}
