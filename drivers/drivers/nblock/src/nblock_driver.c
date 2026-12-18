#include <nblock/nblock.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nblock_create_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    (void)device;
    (void)request;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nblock_close_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    (void)device;
    (void)request;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nblock_read_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_BLOCK_DEVICE *blk = (NB_BLOCK_DEVICE *)device->device_extension;
    if (!blk || !blk->read_sectors) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint64_t lba = request->offset / blk->sector_size;
    uint32_t count = request->buffer_length / blk->sector_size;
    if (count == 0) count = 1;

    if (lba + count > blk->total_sectors) {
        nb_request_complete(request, NB_STATUS_INVALID_PARAMETER, 0);
        return NB_STATUS_INVALID_PARAMETER;
    }

    NB_STATUS status = blk->read_sectors(blk, lba, count, request->buffer);
    if (status == NB_STATUS_SUCCESS) {
        uint32_t transferred = count * blk->sector_size;
        nb_request_complete(request, NB_STATUS_SUCCESS, transferred);
    } else {
        nb_request_complete(request, status, 0);
    }
    return status;
}

static NB_STATUS nblock_write_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_BLOCK_DEVICE *blk = (NB_BLOCK_DEVICE *)device->device_extension;
    if (!blk || !blk->write_sectors) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint64_t lba = request->offset / blk->sector_size;
    uint32_t count = request->buffer_length / blk->sector_size;
    if (count == 0) count = 1;

    if (lba + count > blk->total_sectors) {
        nb_request_complete(request, NB_STATUS_INVALID_PARAMETER, 0);
        return NB_STATUS_INVALID_PARAMETER;
    }

    NB_STATUS status = blk->write_sectors(blk, lba, count, request->buffer);
    if (status == NB_STATUS_SUCCESS) {
        uint32_t transferred = count * blk->sector_size;
        nb_request_complete(request, NB_STATUS_SUCCESS, transferred);
    } else {
        nb_request_complete(request, status, 0);
    }
    return status;
}

static NB_DISPATCH_TABLE nblock_dispatch = {
    .create = nblock_create_handler,
    .close = nblock_close_handler,
    .read = nblock_read_handler,
    .write = nblock_write_handler,
    .device_control = NULL,
    .internal_device_control = NULL,
    .pnp = NULL,
    .power = NULL
};

NB_STATUS nblock_create(NB_DRIVER_OBJECT *driver, NB_DEVICE_OBJECT **out_device,
                        uint32_t sector_size, uint64_t total_sectors)
{
    if (!driver || !out_device)
        return NB_STATUS_INVALID_PARAMETER;

    if (sector_size != 512 && sector_size != 1024 &&
        sector_size != 2048 && sector_size != 4096)
        return NB_STATUS_INVALID_PARAMETER;

    NB_DEVICE_OBJECT *device;
    NB_STATUS status = nb_device_create(driver, &device, "nblock", sizeof(NB_BLOCK_DEVICE));
    if (status != NB_STATUS_SUCCESS)
        return status;

    NB_BLOCK_DEVICE *blk = (NB_BLOCK_DEVICE *)device->device_extension;
    memset(blk, 0, sizeof(NB_BLOCK_DEVICE));
    blk->device = device;
    blk->sector_size = sector_size;
    blk->total_sectors = total_sectors;

    device->dispatch = nblock_dispatch;

    *out_device = device;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nblock_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel)
{
    NB_DISPATCH_TABLE dispatch = {
        .create = NULL,
        .close = NULL,
        .read = NULL,
        .write = NULL,
        .device_control = NULL,
        .internal_device_control = NULL,
        .pnp = NULL,
        .power = NULL
    };
    NB_STATUS status = nb_driver_register(driver, &dispatch);
    if (status == NB_STATUS_SUCCESS)
        NB_LOG_INFO(kernel, "Block", "nblock", "Block I/O layer registered");
    return status;
}

void nblock_fini(void)
{
}
