#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NVOLSNAP_MAX_SNAPSHOTS    16

#define NVOLSNAP_IOCTL_CREATE_SNAPSHOT  0x700
#define NVOLSNAP_IOCTL_DELETE_SNAPSHOT  0x701
#define NVOLSNAP_IOCTL_LIST_SNAPSHOTS   0x702
#define NVOLSNAP_IOCTL_GET_SNAPSHOT_INFO 0x703

typedef struct {
    uint32_t snapshot_id;
    uint64_t creation_time;
    uint64_t size_bytes;
    NB_DEVICE_OBJECT *source_volume;
    void    *snapshot_data;
    int      active;
    NB_LOCK  lock;
} NVOLSNAP_SNAPSHOT;

typedef struct {
    uint32_t snapshot_count;
    NVOLSNAP_SNAPSHOT snapshots[NVOLSNAP_MAX_SNAPSHOTS];
    NB_LOCK  lock;
} NVOLSNAP_DEVICE;

void nvolsnap_init(NB_KERNEL_IFACE *kernel);
