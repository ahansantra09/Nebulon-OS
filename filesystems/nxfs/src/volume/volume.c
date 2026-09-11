/*
 * volume.c - Volume Manager (STEP 3.20)
 */

#include "nxfs/volume.h"
#include "nxfs/mutex.h"
#include <string.h>

static nxfs_mutex_t volmgr_mutex = NXFS_MUTEX_INITIALIZER;

nxfs_status_t nxfs_volmgr_init(nxfs_volume_manager_t *vm)
{
    if (!vm)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);
    memset(vm, 0, sizeof(nxfs_volume_manager_t));
    nxfs_mutex_unlock(&volmgr_mutex);
    return NXFS_OK;
}

nxfs_status_t nxfs_volmgr_register_device(nxfs_volume_manager_t *vm, nxfs_block_device_t *dev)
{
    if (!vm || !dev)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);

    if (vm->device_count >= NXFS_MAX_VOLUMES) {
        nxfs_mutex_unlock(&volmgr_mutex);
        return NXFS_ERR_NOSPACE;
    }

    vm->devices[vm->device_count] = dev;
    vm->device_count++;

    nxfs_mutex_unlock(&volmgr_mutex);
    return NXFS_OK;
}

nxfs_status_t nxfs_volmgr_scan(nxfs_volume_manager_t *vm)
{
    if (!vm)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);

    for (uint32_t i = 0; i < vm->device_count; i++) {
        nxfs_block_device_t *dev = vm->devices[i];
        if (!dev)
            continue;

        /* Try to read NVL header from sector 0 */
        nvl_header_t hdr;
        if (nxfs_block_read(dev, 0, 1, &hdr) == NXFS_OK) {
            if (hdr.magic == NVL_MAGIC) {
                vm->volumes[vm->count].disk = dev;
                vm->volumes[vm->count].header = hdr;
                vm->volumes[vm->count].base_lba = 0;
                vm->count++;
            }
        }
    }

    nxfs_mutex_unlock(&volmgr_mutex);
    return vm->count > 0 ? NXFS_OK : NXFS_ERR_NOSUCHDEVICE;
}

nxfs_status_t nxfs_volmgr_mount(nxfs_volume_manager_t *vm, uint32_t index)
{
    if (!vm || index >= vm->count)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);

    nvl_volume_t *vol = &vm->volumes[index];

    if (vol->mounted) {
        nxfs_mutex_unlock(&volmgr_mutex);
        return NXFS_OK;
    }

    nxfs_status_t st = nvl_open(vol, vol->disk, vol->base_lba);
    if (st != NXFS_OK) {
        nxfs_mutex_unlock(&volmgr_mutex);
        return st;
    }

    st = nxfs_mount(&vm->nxfs_volumes[index], vol);

    nxfs_mutex_unlock(&volmgr_mutex);
    return st;
}

nxfs_status_t nxfs_volmgr_unmount(nxfs_volume_manager_t *vm, uint32_t index)
{
    if (!vm || index >= vm->count)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);

    nxfs_unmount(&vm->nxfs_volumes[index]);
    nvl_close(&vm->volumes[index]);

    nxfs_mutex_unlock(&volmgr_mutex);
    return NXFS_OK;
}

nxfs_status_t nxfs_volmgr_get_volume(nxfs_volume_manager_t *vm, uint32_t index,
                                      nxfs_volume_t **vol)
{
    if (!vm || !vol || index >= vm->count)
        return NXFS_ERR_INVAL;

    *vol = &vm->nxfs_volumes[index];
    return NXFS_OK;
}

nxfs_status_t nxfs_volmgr_get_volume_by_label(nxfs_volume_manager_t *vm, const char *label,
                                                nxfs_volume_t **vol)
{
    if (!vm || !label || !vol)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&volmgr_mutex);

    for (uint32_t i = 0; i < vm->count; i++) {
        if (strcmp(vm->volumes[i].header.volume_label, label) == 0) {
            *vol = &vm->nxfs_volumes[i];
            nxfs_mutex_unlock(&volmgr_mutex);
            return NXFS_OK;
        }
    }

    nxfs_mutex_unlock(&volmgr_mutex);
    return NXFS_ERR_NOTFOUND;
}
