#include <nmbr/nmbr.h>
#include <stdint.h>
#include <string.h>

extern NB_STATUS npartition_add_partition(NB_DEVICE_OBJECT *parent_device,
                                          uint32_t index, uint64_t start_lba,
                                          uint64_t end_lba, uint32_t type);

static NB_STATUS nmbr_read_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    if (!kernel) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint32_t sector_size = kernel->sector_size ? kernel->sector_size : 512;

    void *mbr_buf = kernel->alloc_zero_pool(sector_size);
    if (!mbr_buf) {
        nb_request_complete(request, NB_STATUS_INSUFFICIENT_RESOURCES, 0);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    NB_STATUS status = kernel->read_sectors(kernel->partition_lba + 0, 1, mbr_buf);
    if (status != NB_STATUS_SUCCESS) {
        kernel->free_pool(mbr_buf);
        nb_request_complete(request, status, 0);
        return status;
    }

    MBR_TABLE *mbr = (MBR_TABLE *)mbr_buf;
    if (mbr->signature != MBR_SIGNATURE) {
        NB_LOG_ERROR(kernel, "MBR", "nmbr", "Invalid MBR signature");
        kernel->free_pool(mbr_buf);
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    for (int i = 0; i < 4; i++) {
        MBR_PARTITION_ENTRY *entry = &mbr->partitions[i];
        if (entry->type == 0 || entry->sector_count == 0)
            continue;

        npartition_add_partition(device, i, entry->lba_first,
                                 entry->lba_first + entry->sector_count - 1,
                                 entry->type);
    }

    kernel->free_pool(mbr_buf);

    nb_request_complete(request, NB_STATUS_SUCCESS, 0);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nmbr_write_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    (void)device;
    nb_request_complete(request, NB_STATUS_NOT_SUPPORTED, 0);
    return NB_STATUS_NOT_SUPPORTED;
}

static NB_DISPATCH_TABLE nmbr_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nmbr_read_handler,
    .write = nmbr_write_handler,
    .device_control = NULL,
    .internal_device_control = NULL,
    .pnp = NULL,
    .power = NULL
};

NB_STATUS nmbr_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel)
{
    NB_STATUS status = nb_driver_register(driver, &nmbr_dispatch);
    if (status == NB_STATUS_SUCCESS)
        NB_LOG_INFO(kernel, "MBR", "nmbr", "MBR parser registered");
    return status;
}

void nmbr_fini(void)
{
}
