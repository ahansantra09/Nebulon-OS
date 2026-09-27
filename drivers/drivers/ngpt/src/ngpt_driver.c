#include <ngpt/ngpt.h>
#include <stdint.h>
#include <string.h>

extern NB_STATUS npartition_add_partition(NB_DEVICE_OBJECT *parent_device,
                                          uint32_t index, uint64_t start_lba,
                                          uint64_t end_lba, uint32_t type);

static int ngpt_guid_is_zero(const uint8_t *guid)
{
    for (int i = 0; i < 16; i++) {
        if (guid[i] != 0) return 0;
    }
    return 1;
}

static NB_STATUS ngpt_read_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    NB_KERNEL_IFACE *kernel = device->driver->kernel;
    if (!kernel) {
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint32_t sector_size = kernel->sector_size ? kernel->sector_size : 512;

    void *header_buf = kernel->alloc_zero_pool(sector_size);
    if (!header_buf) {
        nb_request_complete(request, NB_STATUS_INSUFFICIENT_RESOURCES, 0);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    NB_STATUS status = kernel->read_sectors(kernel->partition_lba + 1, 1, header_buf);
    if (status != NB_STATUS_SUCCESS) {
        kernel->free_pool(header_buf);
        nb_request_complete(request, status, 0);
        return status;
    }

    GPT_HEADER *gpt = (GPT_HEADER *)header_buf;
    if (gpt->signature != GPT_SIGNATURE) {
        NB_LOG_ERROR(kernel, "GPT", "ngpt", "Invalid GPT signature");
        kernel->free_pool(header_buf);
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint32_t entry_count = gpt->partition_entry_count;
    uint32_t entry_size = gpt->partition_entry_size;
    if (entry_count == 0 || entry_size == 0 || entry_count > 128) {
        kernel->free_pool(header_buf);
        nb_request_complete(request, NB_STATUS_ERROR, 0);
        return NB_STATUS_ERROR;
    }

    uint32_t table_size = entry_count * entry_size;
    uint32_t table_sectors = (table_size + sector_size - 1) / sector_size;
    void *entry_buf = kernel->alloc_zero_pool(table_sectors * sector_size);
    if (!entry_buf) {
        kernel->free_pool(header_buf);
        nb_request_complete(request, NB_STATUS_INSUFFICIENT_RESOURCES, 0);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    status = kernel->read_sectors(kernel->partition_lba + gpt->partition_entry_lba, table_sectors, entry_buf);
    if (status != NB_STATUS_SUCCESS) {
        kernel->free_pool(entry_buf);
        kernel->free_pool(header_buf);
        nb_request_complete(request, status, 0);
        return status;
    }

    for (uint32_t i = 0; i < entry_count; i++) {
        GPT_PARTITION_ENTRY *entry = (GPT_PARTITION_ENTRY *)((uint8_t *)entry_buf + i * entry_size);
        if (ngpt_guid_is_zero(entry->type_guid))
            continue;

        uint32_t type = 0;
        memcpy(&type, entry->type_guid, sizeof(uint32_t));

        npartition_add_partition(device, i, entry->start_lba, entry->end_lba, type);
    }

    kernel->free_pool(entry_buf);
    kernel->free_pool(header_buf);

    nb_request_complete(request, NB_STATUS_SUCCESS, 0);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ngpt_write_handler(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    (void)device;
    nb_request_complete(request, NB_STATUS_NOT_SUPPORTED, 0);
    return NB_STATUS_NOT_SUPPORTED;
}

static NB_DISPATCH_TABLE ngpt_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = ngpt_read_handler,
    .write = ngpt_write_handler,
    .device_control = NULL,
    .internal_device_control = NULL,
    .pnp = NULL,
    .power = NULL
};

NB_STATUS ngpt_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel)
{
    NB_STATUS status = nb_driver_register(driver, &ngpt_dispatch);
    if (status == NB_STATUS_SUCCESS)
        NB_LOG_INFO(kernel, "GPT", "ngpt", "GPT parser registered");
    return status;
}

void ngpt_fini(void)
{
}
