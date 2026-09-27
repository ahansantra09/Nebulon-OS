#include <nahci/nahci.h>
#include <stdint.h>
#include <string.h>

static void ahci_mmio_write(AHCI_CONTROLLER *ctrl, uint32_t offset, uint32_t value);
static uint32_t ahci_mmio_read(AHCI_CONTROLLER *ctrl, uint32_t offset);
static void ahci_port_write(AHCI_CONTROLLER *ctrl, uint32_t port, uint32_t offset, uint32_t value);
static uint32_t ahci_port_read(AHCI_CONTROLLER *ctrl, uint32_t port, uint32_t offset);
static int ahci_find_free_slot(AHCI_CONTROLLER *ctrl, uint32_t port);
static NB_STATUS ahci_identify_device(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, uint32_t port, AHCI_PORT_DATA *port_data);
static NB_STATUS ahci_read_sectors(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, AHCI_PORT_DATA *port_data, NB_REQUEST *request);
static NB_STATUS ahci_write_sectors(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel, AHCI_PORT_DATA *port_data, NB_REQUEST *request);
static NB_STATUS nahci_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nahci_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nahci_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nahci_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static void ahci_mmio_write(AHCI_CONTROLLER *ctrl, uint32_t offset, uint32_t value)
{
    ctrl->abar[offset / 4] = value;
}

static uint32_t ahci_mmio_read(AHCI_CONTROLLER *ctrl, uint32_t offset)
{
    return ctrl->abar[offset / 4];
}

static void ahci_port_write(AHCI_CONTROLLER *ctrl, uint32_t port, uint32_t offset, uint32_t value)
{
    ahci_mmio_write(ctrl, 0x100 + port * 0x80 + offset, value);
}

static uint32_t ahci_port_read(AHCI_CONTROLLER *ctrl, uint32_t port, uint32_t offset)
{
    return ahci_mmio_read(ctrl, 0x100 + port * 0x80 + offset);
}

static int ahci_find_free_slot(AHCI_CONTROLLER *ctrl, uint32_t port)
{
    uint32_t slots = ahci_port_read(ctrl, port, AHCI_PORT_CMD);
    uint32_t serr = ahci_port_read(ctrl, port, AHCI_PORT_SERR);
    (void)serr;
    for (int i = 0; i < AHCI_MAX_CMD_SLOTS; i++) {
        if (slots & (1u << i))
            continue;
        return i;
    }
    return -1;
}

static NB_STATUS ahci_identify_device(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel,
                                       uint32_t port, AHCI_PORT_DATA *port_data)
{
    int slot = ahci_find_free_slot(ctrl, port);
    if (slot < 0)
        return NB_STATUS_ERROR;

    uint8_t *cmd_table = (uint8_t *)ctrl->cmd_table_virt[port];
    memset(cmd_table, 0, AHCI_CMD_TABLE_SIZE);

    AHCI_H2D_FIS *fis = (AHCI_H2D_FIS *)cmd_table;
    fis->fis_type = AHCI_FIS_TYPE_H2D;
    fis->pmport_crio = 0x80;
    fis->command = AHCI_CMD_IDENTIFY_DEVICE;
    fis->features_lo = 0;
    fis->device = 0;
    fis->count = 1;

    void *buf = kernel->alloc_zero_pool(512);
    if (!buf)
        return NB_STATUS_INSUFFICIENT_RESOURCES;

    uint32_t buf_phys = 0;

    AHCI_PRDT_ENTRY *prdt = (AHCI_PRDT_ENTRY *)(cmd_table + 0x80);
    prdt->base_addr_lo = buf_phys;
    prdt->base_addr_hi = 0;
    prdt->reserved = 0;
    prdt->byte_count = 511;

    AHCI_CMD_HEADER *hdr = (AHCI_CMD_HEADER *)((uint8_t *)ctrl->cmd_list_virt[port] + slot * 32);
    hdr->cfl = 5;
    hdr->a = 0;
    hdr->prdtl = 1;
    hdr->prdbc = 0;
    hdr->ctba = ctrl->cmd_table_phys[port];
    hdr->reserved = 0;

    ahci_port_write(ctrl, port, AHCI_PORT_IS, 0xFFFFFFFF);

    uint32_t cmd = ahci_port_read(ctrl, port, AHCI_PORT_CMD);
    ahci_port_write(ctrl, port, AHCI_PORT_CMD, cmd | (1u << slot));

    NB_STATUS status = NB_STATUS_IO_TIMEOUT;
    for (int i = 0; i < 1000000; i++) {
        uint32_t is = ahci_port_read(ctrl, port, AHCI_PORT_IS);
        if (is & 1) {
            ahci_port_write(ctrl, port, AHCI_PORT_IS, is);
            uint32_t tfd = ahci_port_read(ctrl, port, AHCI_PORT_TFD);
            if (tfd & AHCI_PORT_TFD_ERR) {
                status = NB_STATUS_DEVICE_ERROR;
            } else {
                status = NB_STATUS_SUCCESS;
            }
            break;
        }
    }

    if (status == NB_STATUS_SUCCESS) {
        uint16_t *id = (uint16_t *)buf;
        port_data->total_sectors = ((uint64_t)id[103] << 48) |
                                   ((uint64_t)id[102] << 32) |
                                   ((uint64_t)id[101] << 16) |
                                   (uint64_t)id[60];
        port_data->sector_size = 512;
    }

    kernel->free_pool(buf);
    return status;
}

static NB_STATUS ahci_read_sectors(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel,
                                    AHCI_PORT_DATA *port_data, NB_REQUEST *request)
{
    uint32_t port = port_data->port;
    uint64_t lba = request->offset / port_data->sector_size;
    uint32_t count = request->buffer_length / port_data->sector_size;
    if (count == 0) count = 1;

    nb_lock_acquire(&port_data->lock);

    int slot = ahci_find_free_slot(ctrl, port);
    if (slot < 0) {
        nb_lock_release(&port_data->lock);
        return NB_STATUS_ERROR;
    }

    uint8_t *cmd_table = (uint8_t *)ctrl->cmd_table_virt[port];
    memset(cmd_table, 0, AHCI_CMD_TABLE_SIZE);

    AHCI_H2D_FIS *fis = (AHCI_H2D_FIS *)cmd_table;
    fis->fis_type = AHCI_FIS_TYPE_H2D;
    fis->pmport_crio = 0x80;
    fis->command = AHCI_CMD_READ_DMA_EXT;
    fis->features_lo = 0;
    fis->lba_low = lba & 0xFF;
    fis->lba_mid = (lba >> 8) & 0xFF;
    fis->lba_high = (lba >> 16) & 0xFF;
    fis->device = 0x40;
    fis->lba_ext_lo = (lba >> 24) & 0xFF;
    fis->lba_ext_mid = (lba >> 32) & 0xFF;
    fis->lba_ext_high = (lba >> 40) & 0xFF;
    fis->features_hi = 0;
    fis->count = count & 0xFFFF;
    fis->icc = 0;
    fis->control = 0;

    uint32_t buf_phys = 0;

    AHCI_PRDT_ENTRY *prdt = (AHCI_PRDT_ENTRY *)(cmd_table + 0x80);
    prdt->base_addr_lo = buf_phys;
    prdt->base_addr_hi = 0;
    prdt->reserved = 0;
    prdt->byte_count = (count * port_data->sector_size) - 1;

    AHCI_CMD_HEADER *hdr = (AHCI_CMD_HEADER *)((uint8_t *)ctrl->cmd_list_virt[port] + slot * 32);
    hdr->cfl = 5;
    hdr->a = 0;
    hdr->prdtl = 1;
    hdr->prdbc = 0;
    hdr->ctba = ctrl->cmd_table_phys[port];
    hdr->reserved = 0;

    ahci_port_write(ctrl, port, AHCI_PORT_IS, 0xFFFFFFFF);

    uint32_t cmd = ahci_port_read(ctrl, port, AHCI_PORT_CMD);
    ahci_port_write(ctrl, port, AHCI_PORT_CMD, cmd | (1u << slot));

    NB_STATUS status = NB_STATUS_IO_TIMEOUT;
    for (int i = 0; i < 1000000; i++) {
        uint32_t is = ahci_port_read(ctrl, port, AHCI_PORT_IS);
        if (is & 1) {
            ahci_port_write(ctrl, port, AHCI_PORT_IS, is);
            uint32_t tfd = ahci_port_read(ctrl, port, AHCI_PORT_TFD);
            if (tfd & AHCI_PORT_TFD_ERR)
                status = NB_STATUS_DEVICE_ERROR;
            else
                status = NB_STATUS_SUCCESS;
            break;
        }
    }

    nb_lock_release(&port_data->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = count * port_data->sector_size;
    } else {
        NB_LOG_ERROR(kernel, "AHCI", "nahci", "Read failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS ahci_write_sectors(AHCI_CONTROLLER *ctrl, NB_KERNEL_IFACE *kernel,
                                     AHCI_PORT_DATA *port_data, NB_REQUEST *request)
{
    uint32_t port = port_data->port;
    uint64_t lba = request->offset / port_data->sector_size;
    uint32_t count = request->buffer_length / port_data->sector_size;
    if (count == 0) count = 1;

    nb_lock_acquire(&port_data->lock);

    int slot = ahci_find_free_slot(ctrl, port);
    if (slot < 0) {
        nb_lock_release(&port_data->lock);
        return NB_STATUS_ERROR;
    }

    uint8_t *cmd_table = (uint8_t *)ctrl->cmd_table_virt[port];
    memset(cmd_table, 0, AHCI_CMD_TABLE_SIZE);

    AHCI_H2D_FIS *fis = (AHCI_H2D_FIS *)cmd_table;
    fis->fis_type = AHCI_FIS_TYPE_H2D;
    fis->pmport_crio = 0x80;
    fis->command = AHCI_CMD_WRITE_DMA_EXT;
    fis->features_lo = 0;
    fis->lba_low = lba & 0xFF;
    fis->lba_mid = (lba >> 8) & 0xFF;
    fis->lba_high = (lba >> 16) & 0xFF;
    fis->device = 0x40;
    fis->lba_ext_lo = (lba >> 24) & 0xFF;
    fis->lba_ext_mid = (lba >> 32) & 0xFF;
    fis->lba_ext_high = (lba >> 40) & 0xFF;
    fis->features_hi = 0;
    fis->count = count & 0xFFFF;
    fis->icc = 0;
    fis->control = 0;

    uint32_t buf_phys = 0;

    AHCI_PRDT_ENTRY *prdt = (AHCI_PRDT_ENTRY *)(cmd_table + 0x80);
    prdt->base_addr_lo = buf_phys;
    prdt->base_addr_hi = 0;
    prdt->reserved = 0;
    prdt->byte_count = (count * port_data->sector_size) - 1;

    AHCI_CMD_HEADER *hdr = (AHCI_CMD_HEADER *)((uint8_t *)ctrl->cmd_list_virt[port] + slot * 32);
    hdr->cfl = 5;
    hdr->a = 0;
    hdr->prdtl = 1;
    hdr->prdbc = 0;
    hdr->ctba = ctrl->cmd_table_phys[port];
    hdr->reserved = 0;

    ahci_port_write(ctrl, port, AHCI_PORT_IS, 0xFFFFFFFF);

    uint32_t cmd = ahci_port_read(ctrl, port, AHCI_PORT_CMD);
    ahci_port_write(ctrl, port, AHCI_PORT_CMD, cmd | (1u << slot));

    NB_STATUS status = NB_STATUS_IO_TIMEOUT;
    for (int i = 0; i < 1000000; i++) {
        uint32_t is = ahci_port_read(ctrl, port, AHCI_PORT_IS);
        if (is & 1) {
            ahci_port_write(ctrl, port, AHCI_PORT_IS, is);
            uint32_t tfd = ahci_port_read(ctrl, port, AHCI_PORT_TFD);
            if (tfd & AHCI_PORT_TFD_ERR)
                status = NB_STATUS_DEVICE_ERROR;
            else
                status = NB_STATUS_SUCCESS;
            break;
        }
    }

    nb_lock_release(&port_data->lock);

    if (status == NB_STATUS_SUCCESS) {
        request->status = NB_STATUS_SUCCESS;
        request->bytes_transferred = count * port_data->sector_size;
    } else {
        NB_LOG_ERROR(kernel, "AHCI", "nahci", "Write failed");
        request->status = NB_STATUS_ERROR;
        request->bytes_transferred = 0;
    }

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nahci_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    AHCI_PORT_DATA *port_data = (AHCI_PORT_DATA *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (port_data->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t end_lba = (request->offset + request->buffer_length + port_data->sector_size - 1) / port_data->sector_size;
    if (end_lba > port_data->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    return ahci_read_sectors(port_data->controller, kernel, port_data, request);
}

static NB_STATUS nahci_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    AHCI_PORT_DATA *port_data = (AHCI_PORT_DATA *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    if (port_data->total_sectors == 0) {
        request->status = NB_STATUS_NO_MEDIA;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    uint64_t end_lba = (request->offset + request->buffer_length + port_data->sector_size - 1) / port_data->sector_size;
    if (end_lba > port_data->total_sectors) {
        request->status = NB_STATUS_INVALID_PARAMETER;
        request->bytes_transferred = 0;
        nb_request_complete(request, request->status, 0);
        return request->status;
    }

    return ahci_write_sectors(port_data->controller, kernel, port_data, request);
}

static NB_STATUS nahci_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    AHCI_PORT_DATA *port_data = (AHCI_PORT_DATA *)device->device_extension;

    nb_lock_acquire(&port_data->lock);

    uint32_t ioctl_code = request->minor_function;
    switch (ioctl_code) {
        case AHCI_IOCTL_GET_TOTAL_SECTORS: {
            if (request->buffer && request->buffer_length >= sizeof(uint64_t)) {
                *(uint64_t *)request->buffer = port_data->total_sectors;
                request->bytes_transferred = sizeof(uint64_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case AHCI_IOCTL_GET_SECTOR_SIZE: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t)) {
                *(uint32_t *)request->buffer = port_data->sector_size;
                request->bytes_transferred = sizeof(uint32_t);
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        case AHCI_IOCTL_GET_PORT_INFO: {
            if (request->buffer && request->buffer_length >= sizeof(uint32_t) * 3) {
                uint32_t *info = (uint32_t *)request->buffer;
                info[0] = port_data->port;
                info[1] = port_data->sector_size;
                info[2] = (uint32_t)(port_data->total_sectors & 0xFFFFFFFF);
                request->bytes_transferred = sizeof(uint32_t) * 3;
            }
            request->status = NB_STATUS_SUCCESS;
            break;
        }
        default:
            request->status = NB_STATUS_NOT_SUPPORTED;
            request->bytes_transferred = 0;
            break;
    }

    nb_lock_release(&port_data->lock);

    nb_request_complete(request, request->status, request->bytes_transferred);
    return request->status;
}

static NB_STATUS nahci_pnp(NB_DEVICE_OBJECT *device, NB_REQUEST *request)
{
    AHCI_CONTROLLER *ctrl = (AHCI_CONTROLLER *)device->device_extension;
    NB_KERNEL_IFACE *kernel = device->driver->kernel;

    uint32_t major_function = (request->minor_function >> 0) & 0xFF;

    if (major_function == 0) {
        uint32_t abar_phys = (uint32_t)request->offset;
        if (abar_phys == 0) {
            NB_LOG_ERROR(kernel, "AHCI", "nahci", "No ABAR provided");
            request->status = NB_STATUS_ERROR;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        ctrl->abar = (volatile uint32_t *)kernel->map_physical(abar_phys, 0x1100);
        if (!ctrl->abar) {
            NB_LOG_ERROR(kernel, "AHCI", "nahci", "Failed to map ABAR");
            request->status = NB_STATUS_INSUFFICIENT_RESOURCES;
            nb_request_complete(request, request->status, 0);
            return request->status;
        }

        uint32_t ghc = ahci_mmio_read(ctrl, AHCI_GHC);
        ahci_mmio_write(ctrl, AHCI_GHC, ghc | AHCI_GHC_HR);
        for (int i = 0; i < 1000000; i++) {
            ghc = ahci_mmio_read(ctrl, AHCI_GHC);
            if (!(ghc & AHCI_GHC_HR))
                break;
        }

        ghc = ahci_mmio_read(ctrl, AHCI_GHC);
        ahci_mmio_write(ctrl, AHCI_GHC, ghc | AHCI_GHC_AE);

        uint32_t cap = ahci_mmio_read(ctrl, AHCI_CAP);
        ctrl->port_count = (cap & 0x1F) + 1;
        ctrl->ports_implemented = ahci_mmio_read(ctrl, AHCI_PI);

        NB_LOG_INFO(kernel, "AHCI", "nahci", "Controller detected");

        for (uint32_t p = 0; p < ctrl->port_count; p++) {
            if (!(ctrl->ports_implemented & (1u << p)))
                continue;

            uint32_t ssts = ahci_port_read(ctrl, p, AHCI_PORT_SSTS);
            if ((ssts & AHCI_PORT_SSTS_DET_MASK) != AHCI_PORT_SSTS_DET_PRESENT)
                continue;

            ctrl->cmd_list_virt[p] = kernel->alloc_zero_pool(AHCI_CMD_LIST_SIZE);
            ctrl->fis_virt[p] = kernel->alloc_zero_pool(AHCI_FIS_SIZE);
            ctrl->cmd_table_virt[p] = kernel->alloc_zero_pool(AHCI_CMD_TABLE_SIZE);

            if (!ctrl->cmd_list_virt[p] || !ctrl->fis_virt[p] || !ctrl->cmd_table_virt[p]) {
                NB_LOG_ERROR(kernel, "AHCI", "nahci", "Allocation failed for port");
                continue;
            }

            ctrl->cmd_list_phys[p] = 0;
            ctrl->fis_phys[p] = 0;
            ctrl->cmd_table_phys[p] = 0;

            uint32_t cmd = ahci_port_read(ctrl, p, AHCI_PORT_CMD);
            cmd &= ~(AHCI_PORT_CMD_ST | AHCI_PORT_CMD_FRE);
            ahci_port_write(ctrl, p, AHCI_PORT_CMD, cmd);

            for (int i = 0; i < 1000000; i++) {
                cmd = ahci_port_read(ctrl, p, AHCI_PORT_CMD);
                if (!(cmd & (AHCI_PORT_CMD_FR | AHCI_PORT_CMD_CR)))
                    break;
            }

            ahci_port_write(ctrl, p, AHCI_PORT_CMD_ADDR, ctrl->cmd_list_phys[p]);
            ahci_port_write(ctrl, p, AHCI_PORT_CMD_ADDRU, 0);
            ahci_port_write(ctrl, p, AHCI_PORT_FBS_ADDR, ctrl->fis_phys[p]);
            ahci_port_write(ctrl, p, AHCI_PORT_FBS_ADDRU, 0);

            ahci_port_write(ctrl, p, AHCI_PORT_SERR, 0xFFFFFFFF);
            ahci_port_write(ctrl, p, AHCI_PORT_IS, 0xFFFFFFFF);
            ahci_port_write(ctrl, p, AHCI_PORT_IE, 0x01);

            cmd = ahci_port_read(ctrl, p, AHCI_PORT_CMD);
            cmd |= AHCI_PORT_CMD_FRE | AHCI_PORT_CMD_ST;
            ahci_port_write(ctrl, p, AHCI_PORT_CMD, cmd);

            AHCI_PORT_DATA *port_data;
            NB_DEVICE_OBJECT *child_device;
            NB_STATUS status = nb_device_create(device->driver, &child_device,
                                                 "nahci_disk", sizeof(AHCI_PORT_DATA));
            if (status != NB_STATUS_SUCCESS || !child_device) {
                NB_LOG_ERROR(kernel, "AHCI", "nahci", "Failed to create child device");
                continue;
            }

            nb_device_set_parent(child_device, device);
            port_data = (AHCI_PORT_DATA *)child_device->device_extension;
            port_data->controller = ctrl;
            port_data->port = p;
            port_data->total_sectors = 0;
            port_data->sector_size = 512;
            nb_lock_init(&port_data->lock);

            status = ahci_identify_device(ctrl, kernel, p, port_data);
            if (status == NB_STATUS_SUCCESS) {
                NB_LOG_INFO(kernel, "AHCI", "nahci", "Disk found on port");
            } else {
                NB_LOG_ERROR(kernel, "AHCI", "nahci", "No disk on port");
            }
        }

        NB_LOG_INFO(kernel, "AHCI", "nahci", "Controller initialized");
        request->status = NB_STATUS_SUCCESS;
    } else if (major_function == 1) {
        for (uint32_t p = 0; p < ctrl->port_count; p++) {
            if (!(ctrl->ports_implemented & (1u << p)))
                continue;

            uint32_t cmd = ahci_port_read(ctrl, p, AHCI_PORT_CMD);
            cmd &= ~(AHCI_PORT_CMD_ST | AHCI_PORT_CMD_FRE);
            ahci_port_write(ctrl, p, AHCI_PORT_CMD, cmd);

            if (ctrl->cmd_list_virt[p]) kernel->free_pool(ctrl->cmd_list_virt[p]);
            if (ctrl->fis_virt[p]) kernel->free_pool(ctrl->fis_virt[p]);
            if (ctrl->cmd_table_virt[p]) kernel->free_pool(ctrl->cmd_table_virt[p]);
        }

        request->status = NB_STATUS_SUCCESS;
    } else {
        request->status = NB_STATUS_NOT_SUPPORTED;
    }

    nb_request_complete(request, request->status, 0);
    return request->status;
}

static NB_DISPATCH_TABLE nahci_dispatch = {
    .create = NULL,
    .close = NULL,
    .read = nahci_read,
    .write = nahci_write,
    .device_control = nahci_device_control,
    .internal_device_control = NULL,
    .pnp = nahci_pnp,
    .power = NULL
};

void nahci_init(NB_KERNEL_IFACE *kernel)
{
    NB_DRIVER_OBJECT *driver;
    nb_driver_create(&driver, "nahci", kernel, sizeof(AHCI_CONTROLLER));
    if (driver) {
        nb_driver_register(driver, &nahci_dispatch);
        NB_LOG_INFO(kernel, "AHCI", "nahci", "Driver registered");
    }
}
