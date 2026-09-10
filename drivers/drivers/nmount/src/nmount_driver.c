#include "nmount/nmount.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static NMOUNT_ENTRY *nmount_find_by_point(NMOUNT_DEVICE_EXT *ext, const char *mp) {
    for (uint32_t i = 0; i < ext->mount_count; i++) {
        if (ext->mounts[i].mount_point[0] == mp[0] && ext->mounts[i].mount_point[1] == mp[1])
            return &ext->mounts[i];
    }
    return NULL;
}

static NMOUNT_ENTRY *nmount_find_by_volume(NMOUNT_DEVICE_EXT *ext, uint32_t vid) {
    for (uint32_t i = 0; i < ext->mount_count; i++) {
        if (ext->mounts[i].volume_id == vid)
            return &ext->mounts[i];
    }
    return NULL;
}

static NB_STATUS nmount_do_mount(NMOUNT_DEVICE_EXT *ext, NMOUNT_MOUNT_INPUT *input) {
    if (nmount_find_by_point(ext, input->mount_point))
        return NB_STATUS_ALREADY_EXISTS;

    if (nmount_find_by_volume(ext, input->volume_id))
        return NB_STATUS_ALREADY_EXISTS;

    if (ext->mount_count >= NMOUNT_MAX_MOUNTS)
        return NB_STATUS_INSUFFICIENT_RESOURCES;

    NMOUNT_ENTRY *e = &ext->mounts[ext->mount_count];
    memset(e, 0, sizeof(*e));
    e->mount_id = ext->next_mount_id++;
    e->volume_id = input->volume_id;
    e->state = NMOUNT_STATE_MOUNTED;
    e->read_only = input->read_only;
    nb_strncpy(e->mount_point, input->mount_point, 8);
    nb_strncpy(e->fs_type, input->fs_type, 16);

    char devpath[32];
    memset(devpath, 0, 32);
    devpath[0] = '/'; devpath[1] = 'd'; devpath[2] = 'e'; devpath[3] = 'v';
    devpath[4] = '/'; devpath[5] = 'v'; devpath[6] = 'o'; devpath[7] = 'l';
    devpath[8] = '0' + (char)(input->volume_id % 10);
    nb_strncpy(e->device_path, devpath, 32);

    ext->mount_count++;

    NB_LOG_INFO(ext->kernel, "nmount", "mount", "Volume mounted");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nmount_do_dismount(NMOUNT_DEVICE_EXT *ext, uint32_t mount_id) {
    for (uint32_t i = 0; i < ext->mount_count; i++) {
        if (ext->mounts[i].mount_id == mount_id) {
            ext->mounts[i].state = NMOUNT_STATE_DISMOUNTED;
            if (i < ext->mount_count - 1) {
                memcpy(&ext->mounts[i], &ext->mounts[ext->mount_count - 1], sizeof(NMOUNT_ENTRY));
            }
            ext->mount_count--;
            NB_LOG_INFO(ext->kernel, "nmount", "dismount", "Volume dismounted");
            return NB_STATUS_SUCCESS;
        }
    }
    return NB_STATUS_NOT_FOUND;
}

static NB_STATUS nmount_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nmount_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nmount_drv_pnp(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nmount_drv_power(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}

static NB_STATUS nmount_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NMOUNT_DEVICE_EXT *ext = (NMOUNT_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NMOUNT_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NMOUNT_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "nmount", "start", "Mount manager started");
        return NB_STATUS_SUCCESS;
    }
    case NMOUNT_IOCTL_STOP: {
        ext->initialized = 0;
        return NB_STATUS_SUCCESS;
    }
    case NMOUNT_IOCTL_MOUNT: {
        if (!req->buffer || req->buffer_length < sizeof(NMOUNT_MOUNT_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return nmount_do_mount(ext, (NMOUNT_MOUNT_INPUT *)req->buffer);
    }
    case NMOUNT_IOCTL_DISMOUNT: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return nmount_do_dismount(ext, *(uint32_t *)req->buffer);
    }
    case NMOUNT_IOCTL_GET_MOUNT_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NMOUNT_ENTRY))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t mid = *(uint32_t *)req->buffer;
        for (uint32_t i = 0; i < ext->mount_count; i++) {
            if (ext->mounts[i].mount_id == mid) {
                memcpy(req->buffer, &ext->mounts[i], sizeof(NMOUNT_ENTRY));
                req->bytes_transferred = sizeof(NMOUNT_ENTRY);
                return NB_STATUS_SUCCESS;
            }
        }
        return NB_STATUS_NOT_FOUND;
    }
    case NMOUNT_IOCTL_LIST_MOUNTS: {
        if (!req->buffer || req->buffer_length < ext->mount_count * sizeof(NMOUNT_ENTRY))
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(req->buffer, ext->mounts, ext->mount_count * sizeof(NMOUNT_ENTRY));
        req->bytes_transferred = ext->mount_count * sizeof(NMOUNT_ENTRY);
        return NB_STATUS_SUCCESS;
    }
    case NMOUNT_IOCTL_RESOLVE_PATH: {
        if (!req->buffer || req->buffer_length < sizeof(NMOUNT_PATH_RESOLVE))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NMOUNT_PATH_RESOLVE *res = (NMOUNT_PATH_RESOLVE *)req->buffer;
        if (res->input_path[0] != '/') return NB_STATUS_INVALID_PARAMETER;
        char mp[8];
        mp[0] = res->input_path[0];
        mp[1] = res->input_path[1];
        mp[2] = 0;
        NMOUNT_ENTRY *e = nmount_find_by_point(ext, mp);
        if (!e) return NB_STATUS_NOT_FOUND;
        res->volume_id = e->volume_id;
        res->mount_id = e->mount_id;
        nb_strncpy(res->resolved_path, res->input_path, NMOUNT_MAX_PATH);
        req->bytes_transferred = sizeof(NMOUNT_PATH_RESOLVE);
        return NB_STATUS_SUCCESS;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nmount_drv_read(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}
static NB_STATUS nmount_drv_write(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nmount_drv_create;
    dt.close = nmount_drv_close;
    dt.pnp = nmount_drv_pnp;
    dt.power = nmount_drv_power;
    dt.device_control = nmount_drv_devctl;
    dt.read = nmount_drv_read;
    dt.write = nmount_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nmount0", sizeof(NMOUNT_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NMOUNT_DEVICE_EXT *ext = (NMOUNT_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    NB_LOG_INFO(kernel, "nmount", "entry", "Mount manager initialized");
    return NB_STATUS_SUCCESS;
}
