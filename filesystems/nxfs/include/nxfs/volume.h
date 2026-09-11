/*
 * volume.h - Volume Manager (STEP 3.20)
 */

#ifndef NXFS_VOLUME_H
#define NXFS_VOLUME_H

#include "nxfs.h"
#include "nvl.h"
#include "block.h"

/* Maximum volumes */
#define NXFS_MAX_VOLUMES    16

/* Volume manager handle */
typedef struct {
    nvl_volume_t        volumes[NXFS_MAX_VOLUMES];
    nxfs_volume_t       nxfs_volumes[NXFS_MAX_VOLUMES];
    uint32_t            count;
    nxfs_block_device_t *devices[NXFS_MAX_VOLUMES];
    uint32_t            device_count;
} nxfs_volume_manager_t;

/* Volume operations */
nxfs_status_t nxfs_volmgr_init(nxfs_volume_manager_t *vm);
nxfs_status_t nxfs_volmgr_register_device(nxfs_volume_manager_t *vm, nxfs_block_device_t *dev);
nxfs_status_t nxfs_volmgr_scan(nxfs_volume_manager_t *vm);
nxfs_status_t nxfs_volmgr_mount(nxfs_volume_manager_t *vm, uint32_t index);
nxfs_status_t nxfs_volmgr_unmount(nxfs_volume_manager_t *vm, uint32_t index);
nxfs_status_t nxfs_volmgr_get_volume(nxfs_volume_manager_t *vm, uint32_t index,
                                      nxfs_volume_t **vol);
nxfs_status_t nxfs_volmgr_get_volume_by_label(nxfs_volume_manager_t *vm, const char *label,
                                                nxfs_volume_t **vol);

#endif /* NXFS_VOLUME_H */
