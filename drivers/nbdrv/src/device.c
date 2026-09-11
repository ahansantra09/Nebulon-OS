#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_device_create(NB_DRIVER_OBJECT *driver, NB_DEVICE_OBJECT **out,
                           const char *name, uint32_t ext_size) {
    if (!driver || !out || !name) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_OBJECT *dev = calloc(1, sizeof(NB_DEVICE_OBJECT));
    if (!dev) return NB_STATUS_INSUFFICIENT_RESOURCES;
    strncpy(dev->name, name, sizeof(dev->name) - 1);
    dev->device_id = nbdrv_next_device_id();
    dev->power_state = NB_POWER_D0;
    dev->driver = driver;
    nb_ref_init(&dev->ref_count);
    if (ext_size > 0) {
        dev->device_extension = calloc(1, ext_size);
        if (!dev->device_extension) { free(dev); return NB_STATUS_INSUFFICIENT_RESOURCES; }
        dev->extension_size = ext_size;
    }
    dev->next = driver->device_list;
    driver->device_list = dev;
    driver->device_count++;
    *out = dev;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_device_destroy(NB_DEVICE_OBJECT *device) {
    if (!device) return NB_STATUS_INVALID_PARAMETER;
    for (int i = 0; i < NB_IRP_MJ_MAXIMUM_FUNCTION; i++) {
        if (device->queues[i]) {
            nb_queue_destroy(device->queues[i]);
            device->queues[i] = NULL;
        }
    }
    if (device->stack) { nb_stack_destroy(device->stack); device->stack = NULL; }
    if (device->interrupt) { nb_interrupt_destroy(device->interrupt); device->interrupt = NULL; }
    if (device->dma) { nb_dma_destroy(device->dma); device->dma = NULL; }
    if (device->device_extension) free(device->device_extension);
    free(device);
    return NB_STATUS_SUCCESS;
}

NB_DEVICE_OBJECT *nb_device_find_by_id(NB_DRIVER_OBJECT *driver, uint32_t device_id) {
    if (!driver) return NULL;
    NB_DEVICE_OBJECT *dev = driver->device_list;
    while (dev) {
        if (dev->device_id == device_id) return dev;
        dev = dev->next;
    }
    return NULL;
}

NB_DEVICE_OBJECT *nb_device_find_by_name(NB_DRIVER_OBJECT *driver, const char *name) {
    if (!driver || !name) return NULL;
    NB_DEVICE_OBJECT *dev = driver->device_list;
    while (dev) {
        if (nb_strncmp(dev->name, name, 64) == 0) return dev;
        dev = dev->next;
    }
    return NULL;
}

NB_STATUS nb_device_set_parent(NB_DEVICE_OBJECT *device, NB_DEVICE_OBJECT *parent) {
    if (!device) return NB_STATUS_INVALID_PARAMETER;
    device->parent = parent;
    return NB_STATUS_SUCCESS;
}
