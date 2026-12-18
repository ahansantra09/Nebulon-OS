#include <npartition/npartition.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint32_t sector_size;
    uint64_t start_lba;
    uint64_t total_sectors;
    NB_KERNEL_IFACE *kernel;
} NPARTITION_EXT;

static NB_STATUS npartition_read_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NPARTITION_EXT *ext = (NPARTITION_EXT *)device->device_extension;
    if (!ext || !ext->kernel) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint64_t lba = ext->start_lba + (request->offset / ext->sector_size);
    uint32_t count = request->buffer_length / ext->sector_size;

    NB_STATUS status = ext->kernel->read_sectors(lba, count, request->buffer);
    if (status == NB_STATUS_SUCCESS) {
        nb_request_complete(request, NB_STATUS_SUCCESS, request->buffer_length);
    } else {
        nb_request_complete(request, status, 0);
    }
    return status;
}

static NB_STATUS npartition_write_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NPARTITION_EXT *ext = (NPARTITION_EXT *)device->device_extension;
    if (!ext || !ext->kernel) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint64_t lba = ext->start_lba + (request->offset / ext->sector_size);
    uint32_t count = request->buffer_length / ext->sector_size;

    NB_STATUS status = ext->kernel->write_sectors(lba, count, request->buffer);
    if (status == NB_STATUS_SUCCESS) {
        nb_request_complete(request, NB_STATUS_SUCCESS, request->buffer_length);
    } else {
        nb_request_complete(request, status, 0);
    }
    return status;
}

static NB_DISPATCH_TABLE npartition_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = npartition_read_handler,
    .write = npartition_write_handler,
    .device_control = NULL,
    .internal_device_control = NULL,
    .pnp = NULL,
    .power = NULL
};

NB_STATUS npartition_add_partition(NB_DEVICE_OBJECT *parent_device,
                                   uint32_t index, uint64_t start_lba,
                                   uint64_t end_lba, uint32_t type)
{
    (void)index;
    (void)type;
    if (!parent_device)
        return NB_STATUS_INVALID_PARAMETER;

    NB_DRIVER_OBJECT *driver = parent_device->driver;
    NB_KERNEL_IFACE *kernel = driver->kernel;

    NB_DEVICE_OBJECT *child_device;
    NB_STATUS status = nb_device_create(driver, &child_device, "npartition", sizeof(NPARTITION_EXT));
    if (status != NB_STATUS_SUCCESS)
        return status;

    nb_device_set_parent(child_device, parent_device);

    NPARTITION_EXT *ext = (NPARTITION_EXT *)child_device->device_extension;
    memset(ext, 0, sizeof(NPARTITION_EXT));
    ext->kernel = kernel;
    ext->sector_size = kernel->sector_size;
    ext->start_lba = start_lba;
    ext->total_sectors = end_lba - start_lba + 1;

    child_device->dispatch = npartition_dispatch;

    return NB_STATUS_SUCCESS;
}

NB_STATUS npartition_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel)
{
    NB_DISPATCH_TABLE dispatch = {0};
    NB_STATUS status = nb_driver_register(driver, &dispatch);
    if (status == NB_STATUS_SUCCESS)
        NB_LOG_INFO(kernel, "Partition", "npartition", "Partition manager registered");
    return status;
}

void npartition_fini(void)
{
}
