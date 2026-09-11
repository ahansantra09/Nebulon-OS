#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_driver_create(NB_DRIVER_OBJECT **out, const char *name,
                           NB_KERNEL_IFACE *kernel, uint32_t ext_size) {
    if (!out || !name) return NB_STATUS_INVALID_PARAMETER;
    NB_DRIVER_OBJECT *drv = calloc(1, sizeof(NB_DRIVER_OBJECT));
    if (!drv) return NB_STATUS_INSUFFICIENT_RESOURCES;
    strncpy(drv->name, name, sizeof(drv->name) - 1);
    drv->kernel = kernel;
    drv->version_major = NBDRV_VERSION_MAJOR;
    drv->version_minor = NBDRV_VERSION_MINOR;
    nb_ref_init(&drv->ref_count);
    if (ext_size > 0) {
        drv->driver_extension = calloc(1, ext_size);
        if (!drv->driver_extension) { free(drv); return NB_STATUS_INSUFFICIENT_RESOURCES; }
        drv->extension_size = ext_size;
    }
    *out = drv;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_register(NB_DRIVER_OBJECT *driver, const NB_DISPATCH_TABLE *dispatch) {
    if (!driver || !dispatch) return NB_STATUS_INVALID_PARAMETER;
    memcpy(&driver->dispatch, dispatch, sizeof(NB_DISPATCH_TABLE));
    driver->started = 1;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_destroy(NB_DRIVER_OBJECT *driver) {
    if (!driver) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_OBJECT *dev = driver->device_list;
    while (dev) {
        NB_DEVICE_OBJECT *next = dev->next;
        nb_device_destroy(dev);
        dev = next;
    }
    if (driver->driver_extension) free(driver->driver_extension);
    free(driver);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_add_dependency(NB_DRIVER_OBJECT *driver, const char *dep_name) {
    if (!driver || !dep_name) return NB_STATUS_INVALID_PARAMETER;
    if (driver->dependency_count >= 8) return NB_STATUS_INSUFFICIENT_RESOURCES;
    nb_strncpy(driver->dependencies[driver->dependency_count], dep_name, 63);
    driver->dependency_count++;
    return NB_STATUS_SUCCESS;
}
