#include <nvirtioblk/nvirtioblk.h>
#include <stdint.h>
#include <string.h>

static void virtio_write32(VIRTIO_BLK_DEVICE *dev, uint32_t offset, uint32_t value);
static uint32_t virtio_read32(VIRTIO_BLK_DEVICE *dev, uint32_t offset);
static uint16_t virtio_alloc_desc(VIRTIO_BLK_DEVICE *dev);
static void virtio_free_desc(VIRTIO_BLK_DEVICE *dev, uint16_t idx);
static NB_STATUS virtio_submit_request(VIRTIO_BLK_DEVICE *dev,
                                        uint16_t *desc_chain, uint16_t chain_len);
static NB_STATUS nvirtioblk_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioblk_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioblk_flush(VIRTIO_BLK_DEVICE *dev, NB_KERNEL_IFACE *kernel);
static NB_STATUS nvirtioblk_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nvirtioblk_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static void virtio_write32(VIRTIO_BLK_DEVICE *dev, uint32_t offset, uint32_t value)
{
    dev->regs[offset / 4] = value;
}

static uint32_t virtio_read32(VIRTIO_BLK_DEVICE *dev, uint32_t offset)
{
    return dev->regs[offset / 4];
}

static uint16_t virtio_alloc_desc(VIRTIO_BLK_DEVICE *dev)
{
    if (dev->num_free == 0)
        return 0xFFFF;
    uint16_t idx = dev->free_head;
    dev->free_head = dev->desc[idx].next;
    dev->num_free--;
    return idx;
}

static void virtio_free_desc(VIRTIO_BLK_DEVICE *dev, uint16_t idx)
{
    dev->desc[idx].next = dev->free_head;
    dev->free_head = idx;
    dev->num_free++;
}

static NB_STATUS virtio_submit_request(VIRTIO_BLK_DEVICE *dev,
                                        uint16_t *desc_chain, uint16_t chain_len)
{
    uint16_t head = desc_chain[0];
    for (uint16_t i = 0; i < chain_len - 1; i++) {
        dev->desc[desc_chain[i]].next = desc_chain[i + 1];
        dev->desc[desc_chain[i]].flags |= VIRTIO_VRING_DESC_F_NEXT;
    }
    dev->desc[desc_chain[chain_len - 1]].flags &= ~VIRTIO_VRING_DESC_F_NEXT;

    uint16_t avail_idx = dev->avail->idx;
    dev->avail->ring[avail_idx % dev->queue_size] = head;
    __sync_synchronize();
    dev->avail->idx = avail_idx + 1;

    virtio_write32(dev, VIRTIO_REG_QUEUE_NOTIFY, 0);

    for (int i = 0; i < 1000000; i++) {
        uint16_t new_used = dev->used->idx;
        if (new_used != dev->last_used_idx)
            break;
    }

    if (dev->used->idx == dev->last_used_idx)
        return NB_STATUS_ERROR;

    __sync_synchronize();
    dev->last_used_idx = dev->used->idx;

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvirtioblk_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_BLK_DEVICE *dev = (VIRTIO_BLK_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t sector = request->offset / dev->sector_size;

    VIRTIO_BLK_REQUEST_HEADER *hdr = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_HEADER));
    VIRTIO_BLK_REQUEST_STATUS *status = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_STATUS));
    if (!hdr || !status) {
        if (hdr) kernel->free_pool(hdr);
        if (status) kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    hdr->type = VIRTIO_BLK_T_IN;
    hdr->sector = sector;

    uint16_t hdr_desc = virtio_alloc_desc(dev);
    uint16_t data_desc = virtio_alloc_desc(dev);
    uint16_t stat_desc = virtio_alloc_desc(dev);

    if (hdr_desc == 0xFFFF || data_desc == 0xFFFF || stat_desc == 0xFFFF) {
        if (hdr_desc != 0xFFFF) virtio_free_desc(dev, hdr_desc);
        if (data_desc != 0xFFFF) virtio_free_desc(dev, data_desc);
        if (stat_desc != 0xFFFF) virtio_free_desc(dev, stat_desc);
        kernel->free_pool(hdr);
        kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t buf_phys = (uint64_t)request->buffer;

    dev->desc[hdr_desc].addr = (uint64_t)hdr;
    dev->desc[hdr_desc].len = sizeof(VIRTIO_BLK_REQUEST_HEADER);
    dev->desc[hdr_desc].flags = 0;

    dev->desc[data_desc].addr = buf_phys;
    dev->desc[data_desc].len = request->buffer_length;
    dev->desc[data_desc].flags = VIRTIO_VRING_DESC_F_WRITE;

    dev->desc[stat_desc].addr = (uint64_t)status;
    dev->desc[stat_desc].len = sizeof(VIRTIO_BLK_REQUEST_STATUS);
    dev->desc[stat_desc].flags = VIRTIO_VRING_DESC_F_WRITE;

    uint16_t chain[] = { hdr_desc, data_desc, stat_desc };
    NB_STATUS result = virtio_submit_request(dev, chain, 3);

    virtio_free_desc(dev, hdr_desc);
    virtio_free_desc(dev, data_desc);
    virtio_free_desc(dev, stat_desc);

    nb_lock_release(&dev->lock);

    if (result == NB_STATUS_SUCCESS && status->status == VIRTIO_BLK_S_OK) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "VirtIO-Blk", "nvirtioblk", "Read failed");
        request->status = NB_STATUS_ERROR;
    }

    kernel->free_pool(hdr);
    kernel->free_pool(status);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvirtioblk_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_BLK_DEVICE *dev = (VIRTIO_BLK_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    nb_lock_acquire(&dev->lock);

    uint64_t sector = request->offset / dev->sector_size;

    VIRTIO_BLK_REQUEST_HEADER *hdr = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_HEADER));
    VIRTIO_BLK_REQUEST_STATUS *status = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_STATUS));
    if (!hdr || !status) {
        if (hdr) kernel->free_pool(hdr);
        if (status) kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    hdr->type = VIRTIO_BLK_T_OUT;
    hdr->sector = sector;

    uint16_t hdr_desc = virtio_alloc_desc(dev);
    uint16_t data_desc = virtio_alloc_desc(dev);
    uint16_t stat_desc = virtio_alloc_desc(dev);

    if (hdr_desc == 0xFFFF || data_desc == 0xFFFF || stat_desc == 0xFFFF) {
        if (hdr_desc != 0xFFFF) virtio_free_desc(dev, hdr_desc);
        if (data_desc != 0xFFFF) virtio_free_desc(dev, data_desc);
        if (stat_desc != 0xFFFF) virtio_free_desc(dev, stat_desc);
        kernel->free_pool(hdr);
        kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        request->status = NB_STATUS_ERROR;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t buf_phys = (uint64_t)request->buffer;

    dev->desc[hdr_desc].addr = (uint64_t)hdr;
    dev->desc[hdr_desc].len = sizeof(VIRTIO_BLK_REQUEST_HEADER);
    dev->desc[hdr_desc].flags = 0;

    dev->desc[data_desc].addr = buf_phys;
    dev->desc[data_desc].len = request->buffer_length;
    dev->desc[data_desc].flags = 0;

    dev->desc[stat_desc].addr = (uint64_t)status;
    dev->desc[stat_desc].len = sizeof(VIRTIO_BLK_REQUEST_STATUS);
    dev->desc[stat_desc].flags = VIRTIO_VRING_DESC_F_WRITE;

    uint16_t chain[] = { hdr_desc, data_desc, stat_desc };
    NB_STATUS result = virtio_submit_request(dev, chain, 3);

    virtio_free_desc(dev, hdr_desc);
    virtio_free_desc(dev, data_desc);
    virtio_free_desc(dev, stat_desc);

    nb_lock_release(&dev->lock);

    if (result == NB_STATUS_SUCCESS && status->status == VIRTIO_BLK_S_OK) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = request->buffer_length;
    } else {
        NB_LOG_ERROR(kernel, "VirtIO-Blk", "nvirtioblk", "Write failed");
        request->status = NB_STATUS_ERROR;
    }

    kernel->free_pool(hdr);
    kernel->free_pool(status);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nvirtioblk_flush(VIRTIO_BLK_DEVICE *dev, NB_KERNEL_IFACE *kernel)
{
    nb_lock_acquire(&dev->lock);

    VIRTIO_BLK_REQUEST_HEADER *hdr = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_HEADER));
    VIRTIO_BLK_REQUEST_STATUS *status = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_STATUS));
    if (!hdr || !status) {
        if (hdr) kernel->free_pool(hdr);
        if (status) kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        return NB_STATUS_ERROR;
    }

    hdr->type = VIRTIO_BLK_T_FLUSH;

    uint16_t hdr_desc = virtio_alloc_desc(dev);
    uint16_t stat_desc = virtio_alloc_desc(dev);

    if (hdr_desc == 0xFFFF || stat_desc == 0xFFFF) {
        if (hdr_desc != 0xFFFF) virtio_free_desc(dev, hdr_desc);
        if (stat_desc != 0xFFFF) virtio_free_desc(dev, stat_desc);
        kernel->free_pool(hdr);
        kernel->free_pool(status);
        nb_lock_release(&dev->lock);
        return NB_STATUS_ERROR;
    }

    dev->desc[hdr_desc].addr = (uint64_t)hdr;
    dev->desc[hdr_desc].len = sizeof(VIRTIO_BLK_REQUEST_HEADER);
    dev->desc[hdr_desc].flags = 0;

    dev->desc[stat_desc].addr = (uint64_t)status;
    dev->desc[stat_desc].len = sizeof(VIRTIO_BLK_REQUEST_STATUS);
    dev->desc[stat_desc].flags = VIRTIO_VRING_DESC_F_WRITE;

    uint16_t chain[] = { hdr_desc, stat_desc };
    NB_STATUS result = virtio_submit_request(dev, chain, 2);

    virtio_free_desc(dev, hdr_desc);
    virtio_free_desc(dev, stat_desc);

    nb_lock_release(&dev->lock);

    NB_STATUS final_status = (result == NB_STATUS_SUCCESS && status->status == VIRTIO_BLK_S_OK)
                      ? NB_STATUS_SUCCESS : NB_STATUS_ERROR;

    kernel->free_pool(hdr);
    kernel->free_pool(status);
    return final_status;
}

static NB_STATUS nvirtioblk_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_BLK_DEVICE *dev = (VIRTIO_BLK_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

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
        case 2: {
            if (request->buffer && request->buffer_length >= sizeof(VIRTIO_BLK_GEOMETRY)) {
                VIRTIO_BLK_REQUEST_HEADER *hdr = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_HEADER));
                VIRTIO_BLK_REQUEST_STATUS *status_buf = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_STATUS));
                VIRTIO_BLK_GEOMETRY *geo = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_GEOMETRY));
                if (hdr && status_buf && geo) {
                    hdr->type = VIRTIO_BLK_T_GET_GEOMETRY;
                    uint16_t hdr_d = virtio_alloc_desc(dev);
                    uint16_t data_d = virtio_alloc_desc(dev);
                    uint16_t stat_d = virtio_alloc_desc(dev);
                    if (hdr_d != 0xFFFF && data_d != 0xFFFF && stat_d != 0xFFFF) {
                        dev->desc[hdr_d].addr = (uint64_t)hdr;
                        dev->desc[hdr_d].len = sizeof(VIRTIO_BLK_REQUEST_HEADER);
                        dev->desc[hdr_d].flags = 0;
                        dev->desc[data_d].addr = (uint64_t)geo;
                        dev->desc[data_d].len = sizeof(VIRTIO_BLK_GEOMETRY);
                        dev->desc[data_d].flags = VIRTIO_VRING_DESC_F_WRITE;
                        dev->desc[stat_d].addr = (uint64_t)status_buf;
                        dev->desc[stat_d].len = sizeof(VIRTIO_BLK_REQUEST_STATUS);
                        dev->desc[stat_d].flags = VIRTIO_VRING_DESC_F_WRITE;
                        uint16_t chain[] = { hdr_d, data_d, stat_d };
                        virtio_submit_request(dev, chain, 3);
                        memcpy(request->buffer, geo, sizeof(VIRTIO_BLK_GEOMETRY));
                        request->bytes_transferred = sizeof(VIRTIO_BLK_GEOMETRY);
                        virtio_free_desc(dev, hdr_d);
                        virtio_free_desc(dev, data_d);
                        virtio_free_desc(dev, stat_d);
                    }
                    kernel->free_pool(hdr);
                    kernel->free_pool(status_buf);
                    kernel->free_pool(geo);
                }
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case 3: {
            NB_STATUS flush_result = nvirtioblk_flush(dev, kernel);
            request->status = flush_result;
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

static NB_STATUS nvirtioblk_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    VIRTIO_BLK_DEVICE *dev = (VIRTIO_BLK_DEVICE *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t minor_fn = request->minor_function;

    if (minor_fn == 0) {
        nb_lock_init(&dev->lock);

        dev->io_base = device->device_node->resource_count > 0 ? (uint32_t)device->device_node->resources[0].base : 0xC000;
        dev->regs = (volatile uint32_t *)(uint64_t)dev->io_base;

        virtio_write32(dev, VIRTIO_REG_STATUS, 0);
        virtio_write32(dev, VIRTIO_REG_STATUS,
            VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

        uint32_t host_features = virtio_read32(dev, VIRTIO_REG_DEVICE_FEATURES);
        uint32_t negotiated = host_features & (VIRTIO_BLK_F_BLK_SIZE | VIRTIO_BLK_F_GEOMETRY);
        virtio_write32(dev, VIRTIO_REG_DRIVER_FEATURES, negotiated);

        virtio_write32(dev, VIRTIO_REG_QUEUE_SELECT, 0);
        dev->queue_size = virtio_read32(dev, VIRTIO_REG_QUEUE_SIZE);
        if (dev->queue_size == 0 || dev->queue_size > VIRTIO_QUEUE_SIZE)
            dev->queue_size = VIRTIO_QUEUE_SIZE;

        uint32_t desc_size = dev->queue_size * sizeof(VIRTIO_VRING_DESCRIPTOR);
        uint32_t avail_size = sizeof(VIRTIO_VRING_AVAILABLE) + dev->queue_size * sizeof(uint16_t);
        uint32_t used_size = sizeof(VIRTIO_VRING_USED) + dev->queue_size * sizeof(VIRTIO_VRING_USED_ELEMENT);

        dev->desc = kernel->alloc_zero_pool(desc_size);
        dev->avail = kernel->alloc_zero_pool(avail_size);
        dev->used = kernel->alloc_zero_pool(used_size);

        if (!dev->desc || !dev->avail || !dev->used) {
            NB_LOG_ERROR(kernel, "VirtIO-Blk", "nvirtioblk", "Failed to allocate virtqueue");
            virtio_write32(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_FAILED);
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        dev->desc_phys = (uint32_t)(uint64_t)dev->desc;
        dev->avail_phys = (uint32_t)(uint64_t)dev->avail;
        dev->used_phys = (uint32_t)(uint64_t)dev->used;

        virtio_write32(dev, VIRTIO_REG_QUEUE_ADDR, dev->desc_phys);

        dev->free_head = 0;
        dev->num_free = dev->queue_size;
        dev->last_used_idx = 0;

        for (uint16_t i = 0; i < dev->queue_size - 1; i++) {
            dev->desc[i].next = i + 1;
        }
        dev->desc[dev->queue_size - 1].next = 0xFFFF;

        dev->sector_size = 512;

        virtio_write32(dev, VIRTIO_REG_STATUS,
            VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_DRIVER_OK);

        VIRTIO_BLK_REQUEST_HEADER *geo_hdr = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_HEADER));
        VIRTIO_BLK_REQUEST_STATUS *geo_status = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_REQUEST_STATUS));
        VIRTIO_BLK_GEOMETRY *geo = kernel->alloc_zero_pool(sizeof(VIRTIO_BLK_GEOMETRY));

        if (geo_hdr && geo_status && geo) {
            geo_hdr->type = VIRTIO_BLK_T_GET_GEOMETRY;
            uint16_t h = virtio_alloc_desc(dev);
            uint16_t d = virtio_alloc_desc(dev);
            uint16_t s = virtio_alloc_desc(dev);
            if (h != 0xFFFF && d != 0xFFFF && s != 0xFFFF) {
                dev->desc[h].addr = (uint64_t)geo_hdr;
                dev->desc[h].len = sizeof(VIRTIO_BLK_REQUEST_HEADER);
                dev->desc[h].flags = 0;
                dev->desc[d].addr = (uint64_t)geo;
                dev->desc[d].len = sizeof(VIRTIO_BLK_GEOMETRY);
                dev->desc[d].flags = VIRTIO_VRING_DESC_F_WRITE;
                dev->desc[s].addr = (uint64_t)geo_status;
                dev->desc[s].len = sizeof(VIRTIO_BLK_REQUEST_STATUS);
                dev->desc[s].flags = VIRTIO_VRING_DESC_F_WRITE;
                uint16_t chain[] = { h, d, s };
                virtio_submit_request(dev, chain, 3);

                if (geo->heads > 0 && geo->sectors > 0) {
                    dev->total_sectors = (uint64_t)geo->cylinders * geo->heads * geo->sectors;
                }
                virtio_free_desc(dev, h);
                virtio_free_desc(dev, d);
                virtio_free_desc(dev, s);
            }
            kernel->free_pool(geo_hdr);
            kernel->free_pool(geo_status);
            kernel->free_pool(geo);
        }

        if (dev->total_sectors == 0)
            dev->total_sectors = 2048 * 1024 * 2;

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nvirtioblk_disk", sizeof(VIRTIO_BLK_DEVICE));
        if (child_device) {
            VIRTIO_BLK_DEVICE *child_dev = (VIRTIO_BLK_DEVICE *)child_device->device_extension;
            memcpy(child_dev, dev, sizeof(VIRTIO_BLK_DEVICE));
        }

        NB_LOG_INFO(kernel, "VirtIO-Blk", "nvirtioblk", "Device initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (minor_fn == 1) {
        virtio_write32(dev, VIRTIO_REG_STATUS, 0);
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

static NB_DISPATCH_TABLE nvirtioblk_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nvirtioblk_read,
    .write = nvirtioblk_write,
    .device_control = nvirtioblk_device_control,
    .internal_device_control = NULL,
    .pnp = nvirtioblk_pnp,
    .power = NULL
};

void nvirtioblk_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nvirtioblk", kernel, sizeof(VIRTIO_BLK_DEVICE));
    if (driver) {
        nb_driver_register(driver, &nvirtioblk_dispatch);
        NB_LOG_INFO(kernel, "VirtIO-Blk", "nvirtioblk", "Driver registered");
    }
}
