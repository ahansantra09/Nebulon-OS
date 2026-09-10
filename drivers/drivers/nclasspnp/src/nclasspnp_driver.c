#include "nclasspnp/nclasspnp.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static NB_STATUS nclasspnp_enumerate(NCLASSPNP_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);
    ext->device_count = 0;

    const char *hw_ids[] = {
        "PCI/VEN_1AF4&DEV_1001",
        "PCI/VEN_8086&DEV_2922",
        "PCI/VEN_1B36&DEV_0010",
        "ACPI/NXCPU0",
        "ACPI/NXSCH0",
        "ROOT/NXSTOR",
        "ROOT/NXDISK",
        "ROOT/NXPART",
    };

    NCLASSPNP_DEVICE_TYPE types[] = {
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
        NCLASSPNP_DEV_STORAGE,
    };

    for (uint32_t i = 0; i < 8 && ext->device_count < NCLASSPNP_MAX_DEVICES; i++) {
        NCLASSPNP_DEVICE_INFO *d = &ext->devices[ext->device_count];
        memset(d, 0, sizeof(*d));
        d->device_id = ext->device_count;
        d->device_type = types[i];
        d->bus_number = 0;
        d->slot_number = i;
        nb_strncpy(d->hardware_id, hw_ids[i], 128);

        char inst[32];
        memset(inst, 0, 32);
        inst[0] = '0' + (char)i;
        nb_strncpy(d->instance_id, inst, 32);

        d->started = 1;
        d->enabled = 1;
        ext->device_count++;
    }

    ext->class_count = 0;

    NCLASSPNP_CLASS *cls;

    cls = &ext->classes[ext->class_count];
    memset(cls, 0, sizeof(*cls));
    cls->type = NCLASSPNP_DEV_STORAGE;
    nb_strncpy(cls->name, "Storage", 32);
    cls->device_count = ext->device_count;
    nb_strncpy(cls->driver_names[0], "nstorport", 64);
    nb_strncpy(cls->driver_names[1], "nstorage", 64);
    nb_strncpy(cls->driver_names[2], "ndisk", 64);
    cls->driver_count = 3;
    ext->class_count++;

    cls = &ext->classes[ext->class_count];
    memset(cls, 0, sizeof(*cls));
    cls->type = NCLASSPNP_DEV_DISPLAY;
    nb_strncpy(cls->name, "Display", 32);
    nb_strncpy(cls->driver_names[0], "ndisplay", 64);
    cls->driver_count = 1;
    ext->class_count++;

    cls = &ext->classes[ext->class_count];
    memset(cls, 0, sizeof(*cls));
    cls->type = NCLASSPNP_DEV_KEYBOARD;
    nb_strncpy(cls->name, "Keyboard", 32);
    nb_strncpy(cls->driver_names[0], "nkeyboard", 64);
    cls->driver_count = 1;
    ext->class_count++;

    cls = &ext->classes[ext->class_count];
    memset(cls, 0, sizeof(*cls));
    cls->type = NCLASSPNP_DEV_MOUSE;
    nb_strncpy(cls->name, "Mouse", 32);
    nb_strncpy(cls->driver_names[0], "nmouse", 64);
    cls->driver_count = 1;
    ext->class_count++;

    cls = &ext->classes[ext->class_count];
    memset(cls, 0, sizeof(*cls));
    cls->type = NCLASSPNP_DEV_SERIAL;
    nb_strncpy(cls->name, "Ports", 32);
    nb_strncpy(cls->driver_names[0], "nserial", 64);
    cls->driver_count = 1;
    ext->class_count++;

    nb_lock_release(&ext->lock);
    NB_LOG_INFO(ext->kernel, "nclasspnp", "enum",
                "Device enumeration complete");
    return NB_STATUS_SUCCESS;
}

static NCLASSPNP_CLASS *nclasspnp_find_class(NCLASSPNP_DEVICE_EXT *ext, NCLASSPNP_DEVICE_TYPE type) {
    for (uint32_t i = 0; i < ext->class_count; i++) {
        if (ext->classes[i].type == type) return &ext->classes[i];
    }
    return NULL;
}

static NB_STATUS nclasspnp_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nclasspnp_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nclasspnp_drv_pnp(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nclasspnp_drv_power(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}

static NB_STATUS nclasspnp_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NCLASSPNP_DEVICE_EXT *ext = (NCLASSPNP_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NCLASSPNP_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "nclasspnp", "start", "ClassPnP started");
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_STOP: {
        ext->initialized = 0;
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_ENUMERATE: {
        return nclasspnp_enumerate(ext);
    }
    case NCLASSPNP_IOCTL_BIND_DRIVER: {
        if (!req->buffer || req->buffer_length < sizeof(NCLASSPNP_BIND_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NCLASSPNP_BIND_INPUT *input = (NCLASSPNP_BIND_INPUT *)req->buffer;
        NCLASSPNP_CLASS *cls = nclasspnp_find_class(ext, input->class_type);
        if (!cls) return NB_STATUS_NOT_FOUND;
        if (cls->driver_count >= NCLASSPNP_MAX_DRIVERS_PER_CLASS)
            return NB_STATUS_INSUFFICIENT_RESOURCES;
        nb_strncpy(cls->driver_names[cls->driver_count], input->driver_name, 64);
        cls->driver_count++;
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_UNBIND_DRIVER: {
        if (!req->buffer || req->buffer_length < sizeof(NCLASSPNP_BIND_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_GET_DEVICE_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NCLASSPNP_DEVICE_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t did = *(uint32_t *)req->buffer;
        if (did >= ext->device_count) return NB_STATUS_INVALID_PARAMETER;
        memcpy(req->buffer, &ext->devices[did], sizeof(NCLASSPNP_DEVICE_INFO));
        req->bytes_transferred = sizeof(NCLASSPNP_DEVICE_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NCLASSPNP_IOCTL_GET_CLASS_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NCLASSPNP_CLASS_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NCLASSPNP_CLASS_INFO *ci = (NCLASSPNP_CLASS_INFO *)req->buffer;
        NCLASSPNP_CLASS *cls = nclasspnp_find_class(ext, ci->class_type);
        if (!cls) return NB_STATUS_NOT_FOUND;
        ci->device_count = cls->device_count;
        ci->driver_count = cls->driver_count;
        nb_strncpy(ci->class_name, cls->name, 32);
        req->bytes_transferred = sizeof(NCLASSPNP_CLASS_INFO);
        return NB_STATUS_SUCCESS;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nclasspnp_drv_read(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}
static NB_STATUS nclasspnp_drv_write(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nclasspnp_drv_create;
    dt.close = nclasspnp_drv_close;
    dt.pnp = nclasspnp_drv_pnp;
    dt.power = nclasspnp_drv_power;
    dt.device_control = nclasspnp_drv_devctl;
    dt.read = nclasspnp_drv_read;
    dt.write = nclasspnp_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nclasspnp0", sizeof(NCLASSPNP_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NCLASSPNP_DEVICE_EXT *ext = (NCLASSPNP_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    nclasspnp_enumerate(ext);

    NB_LOG_INFO(kernel, "nclasspnp", "entry", "ClassPnP driver initialized");
    return NB_STATUS_SUCCESS;
}
