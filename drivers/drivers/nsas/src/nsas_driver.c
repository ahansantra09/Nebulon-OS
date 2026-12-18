#include <nsas/nsas.h>
#include <stdint.h>
#include <string.h>

static NB_STATUS nsas_discover_phys(SAS_CONTROLLER *sas);
static NB_STATUS nsas_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nsas_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nsas_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nsas_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nsas_discover_phys(SAS_CONTROLLER *sas)
{
    sas->phy_count = 4;
    sas->port_count = 1;

    for (uint32_t i = 0; i < sas->phy_count; i++) {
        sas->phys[i].phy_id = i;
        sas->phys[i].attached_device_type = 0x01;
        sas->phys[i].negotiated_speed = 0x06;
        sas->phys[i].min_speed = 0x01;
        sas->phys[i].max_speed = 0x06;
        sas->phys[i].link_rate = 0x06;
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nsas_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SAS_CONTROLLER *sas = (SAS_CONTROLLER *)device->device_extension;

    nb_lock_acquire(&sas->lock);
    nb_lock_release(&sas->lock);

    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = request->buffer_length;
    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nsas_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SAS_CONTROLLER *sas = (SAS_CONTROLLER *)device->device_extension;

    nb_lock_acquire(&sas->lock);
    nb_lock_release(&sas->lock);

    request->status = NB_STATUS_SUCCESS;
    request->bytes_transferred = request->buffer_length;
    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nsas_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SAS_CONTROLLER *sas = (SAS_CONTROLLER *)device->device_extension;

    nb_lock_acquire(&sas->lock);

    uint32_t ioctl_code = request->io_control_code;
    switch (ioctl_code) {
        case SAS_IOCTL_GET_PHY_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(SAS_PHY) * sas->phy_count) {
                memcpy(request->buffer, sas->phys, sizeof(SAS_PHY) * sas->phy_count);
                request->bytes_transferred = sizeof(SAS_PHY) * sas->phy_count;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case SAS_IOCTL_GET_LINK_STATUS: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                uint32_t max_rate = 0;
                for (uint32_t i = 0; i < sas->phy_count; i++) {
                    if (sas->phys[i].link_rate > max_rate)
                        max_rate = sas->phys[i].link_rate;
                }
                *(uint32_t *)request->buffer = max_rate;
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

    nb_lock_release(&sas->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nsas_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    SAS_CONTROLLER *sas = (SAS_CONTROLLER *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        nb_lock_init(&sas->lock);

        NB_STATUS status = nsas_discover_phys(sas);
        if (status != NB_STATUS_SUCCESS) {
            NB_LOG_ERROR(kernel, "SAS", "nsas", "Phy discovery failed");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        sas->sector_size = 512;
        sas->total_sectors = 0;

        NB_LOG_INFO(kernel, "SAS", "nsas", "SAS controller initialized");

        NB_DEVICE_OBJECT *child_device;
        nb_device_create(device->driver, &child_device, "nsas_disk", sizeof(SAS_CONTROLLER));
        if (child_device) {
            SAS_CONTROLLER *child_sas = (SAS_CONTROLLER *)child_device->device_extension;
            memcpy(child_sas, sas, sizeof(SAS_CONTROLLER));
            sas->scsi_device = child_device;
        }

        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nsas_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nsas_read,
    .write = nsas_write,
    .device_control = nsas_device_control,
    .internal_device_control = NULL,
    .pnp = nsas_pnp,
    .power = NULL
};

void nsas_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nsas", kernel, sizeof(SAS_CONTROLLER));
    if (driver) {
        nb_driver_register(driver, &nsas_dispatch);
        NB_LOG_INFO(kernel, "SAS", "nsas", "Driver registered");
    }
}
