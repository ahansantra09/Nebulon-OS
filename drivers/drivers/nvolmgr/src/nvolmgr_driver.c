#include "nvolmgr/nvolmgr.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

#define GPT_SIGNATURE "EFI PART"
#define MBR_SIG_OFF 0x1FE
#define MBR_PART_OFF 446

typedef struct {
    char     signature[8];
    uint32_t revision;
    uint32_t header_size;
    uint32_t header_crc32;
    uint32_t reserved;
    uint64_t my_lba;
    uint64_t alternate_lba;
    uint64_t first_usable_lba;
    uint64_t last_usable_lba;
    uint8_t  disk_guid[16];
    uint64_t partition_entry_lba;
    uint32_t num_partition_entries;
    uint32_t partition_entry_size;
    uint32_t partition_array_crc32;
} NVOLMGR_GPT_HDR;

typedef struct {
    uint8_t  type_guid[16];
    uint8_t  unique_guid[16];
    uint64_t start_lba;
    uint64_t end_lba;
    uint64_t attributes;
    char     name[72];
} NVOLMGR_GPT_ENTRY;

static NB_STATUS nvolmgr_read_sector(NVOLMGR_DEVICE_EXT *ext, uint64_t lba, void *buf) {
    if (ext->kernel && ext->kernel->read_sectors)
        return ext->kernel->read_sectors(lba, 1, buf);
    return NB_STATUS_DEVICE_ERROR;
}

static void nvolmgr_add_volume(NVOLMGR_DEVICE_EXT *ext, uint32_t disk, uint32_t part_idx,
                               uint64_t start, uint64_t count, uint32_t ss, const char *fs,
                               int ro) {
    if (ext->volume_count >= NVOLMGR_MAX_VOLUMES) return;
    NVOLMGR_VOLUME *v = &ext->volumes[ext->volume_count];
    memset(v, 0, sizeof(*v));
    v->volume_id = ext->next_volume_id++;
    v->disk_number = disk;
    v->partition_index = part_idx;
    v->state = NVOLMGR_STATE_ONLINE;
    v->start_lba = start;
    v->sector_count = count;
    v->sector_size = ss;
    v->capacity_bytes = count * ss;
    v->read_only = ro;
    v->active = 1;
    if (fs) nb_strncpy(v->fs_type, fs, 16);

    char mp[8];
    mp[0] = '/'; mp[1] = 'v'; mp[2] = 'o'; mp[3] = 'l';
    mp[4] = '0' + (char)(v->volume_id % 10); mp[5] = 0;
    nb_strncpy(v->mount_point, mp, 8);

    char vn[NVOLMGR_MAX_NAME];
    memset(vn, 0, NVOLMGR_MAX_NAME);
    vn[0] = 'v'; vn[1] = 'o'; vn[2] = 'l';
    vn[3] = '0' + (char)(v->volume_id % 10); vn[4] = 0;
    nb_strncpy(v->volume_name, vn, NVOLMGR_MAX_NAME);

    ext->volume_count++;
}

static NB_STATUS nvolmgr_scan_gpt(NVOLMGR_DEVICE_EXT *ext, uint32_t disk) {
    uint8_t buf[512];
    NB_STATUS st = nvolmgr_read_sector(ext, 1, buf);
    if (st != NB_STATUS_SUCCESS) return st;

    NVOLMGR_GPT_HDR *hdr = (NVOLMGR_GPT_HDR *)buf;
    if (memcmp(hdr->signature, GPT_SIGNATURE, 8) != 0)
        return NB_STATUS_NOT_FOUND;

    uint32_t epp = 512 / hdr->partition_entry_size;
    uint32_t total = hdr->num_partition_entries;
    uint32_t sect = (total + epp - 1) / epp;
    if (sect > 32) sect = 32;

    void *ebuf = NULL;
    if (ext->kernel && ext->kernel->alloc_zero_pool)
        ebuf = ext->kernel->alloc_zero_pool(sect * 512);
    if (!ebuf) return NB_STATUS_INSUFFICIENT_RESOURCES;

    st = ext->kernel->read_sectors(hdr->partition_entry_lba, sect, ebuf);
    if (st != NB_STATUS_SUCCESS) {
        if (ext->kernel->free_pool) ext->kernel->free_pool(ebuf);
        return st;
    }

    uint8_t zero[16];
    memset(zero, 0, 16);

    for (uint32_t i = 0; i < total; i++) {
        NVOLMGR_GPT_ENTRY *e = (NVOLMGR_GPT_ENTRY *)((uint8_t *)ebuf + i * hdr->partition_entry_size);
        if (memcmp(e->type_guid, zero, 16) == 0) continue;
        uint64_t cnt = e->end_lba - e->start_lba + 1;
        nvolmgr_add_volume(ext, disk, i, e->start_lba, cnt, 512, "nxfs", 0);
    }

    if (ext->kernel->free_pool) ext->kernel->free_pool(ebuf);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolmgr_scan_mbr(NVOLMGR_DEVICE_EXT *ext, uint32_t disk) {
    uint8_t mbr[512];
    NB_STATUS st = nvolmgr_read_sector(ext, 0, mbr);
    if (st != NB_STATUS_SUCCESS) return st;

    if (mbr[MBR_SIG_OFF] != 0x55 || mbr[MBR_SIG_OFF + 1] != 0xAA)
        return NB_STATUS_NOT_FOUND;

    for (uint32_t i = 0; i < 4; i++) {
        uint8_t *e = &mbr[MBR_PART_OFF + i * 16];
        if (e[4] == 0 || e[4] == 0xEE) continue;
        uint64_t start = ((uint64_t)e[8] | ((uint64_t)e[9] << 8) |
                          ((uint64_t)e[10] << 16) | ((uint64_t)e[11] << 24));
        uint64_t cnt = ((uint64_t)e[12] | ((uint64_t)e[13] << 8) |
                        ((uint64_t)e[14] << 16) | ((uint64_t)e[15] << 24));
        if (cnt == 0) continue;
        nvolmgr_add_volume(ext, disk, i, start, cnt, 512, "nxfs", 0);
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolmgr_scan_volumes(NVOLMGR_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);
    ext->volume_count = 0;
    ext->next_volume_id = 0;

    for (uint32_t d = 0; d < 4; d++) {
        NB_STATUS st = nvolmgr_scan_gpt(ext, d);
        if (st != NB_STATUS_SUCCESS)
            nvolmgr_scan_mbr(ext, d);
    }

    nb_lock_release(&ext->lock);
    NB_LOG_INFO(ext->kernel, "nvolmgr", "scan", "Volume scan complete");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolmgr_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nvolmgr_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nvolmgr_drv_pnp(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS nvolmgr_drv_power(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}

static NB_STATUS nvolmgr_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NVOLMGR_DEVICE_EXT *ext = (NVOLMGR_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NVOLMGR_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "nvolmgr", "start", "Volume manager started");
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_STOP: {
        ext->initialized = 0;
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_SCAN_VOLUMES: {
        return nvolmgr_scan_volumes(ext);
    }
    case NVOLMGR_IOCTL_GET_VOLUME_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NVOLMGR_VOLUME_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t vid = *(uint32_t *)req->buffer;
        if (vid >= ext->volume_count) return NB_STATUS_INVALID_PARAMETER;
        NVOLMGR_VOLUME *v = &ext->volumes[vid];
        NVOLMGR_VOLUME_INFO *info = (NVOLMGR_VOLUME_INFO *)req->buffer;
        info->volume_id = v->volume_id;
        info->disk_number = v->disk_number;
        info->partition_index = v->partition_index;
        info->state = v->state;
        info->start_lba = v->start_lba;
        info->sector_count = v->sector_count;
        info->sector_size = v->sector_size;
        info->capacity_bytes = v->capacity_bytes;
        nb_strncpy(info->fs_type, v->fs_type, 16);
        nb_strncpy(info->mount_point, v->mount_point, 8);
        nb_strncpy(info->volume_name, v->volume_name, NVOLMGR_MAX_NAME);
        info->read_only = v->read_only;
        info->active = v->active;
        req->bytes_transferred = sizeof(NVOLMGR_VOLUME_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_MOUNT_VOLUME: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t vid = *(uint32_t *)req->buffer;
        if (vid >= ext->volume_count) return NB_STATUS_INVALID_PARAMETER;
        ext->volumes[vid].state = NVOLMGR_STATE_MOUNTED;
        ext->mounted_count++;
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_DISMOUNT_VOLUME: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t vid = *(uint32_t *)req->buffer;
        if (vid >= ext->volume_count) return NB_STATUS_INVALID_PARAMETER;
        ext->volumes[vid].state = NVOLMGR_STATE_ONLINE;
        if (ext->mounted_count > 0) ext->mounted_count--;
        return NB_STATUS_SUCCESS;
    }
    case NVOLMGR_IOCTL_READ_VOLUME: {
        if (!req->buffer || req->buffer_length < sizeof(NVOLMGR_VOLUME_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NVOLMGR_VOLUME_IO *io = (NVOLMGR_VOLUME_IO *)req->buffer;
        if (io->volume_id >= ext->volume_count) return NB_STATUS_INVALID_PARAMETER;
        NVOLMGR_VOLUME *v = &ext->volumes[io->volume_id];
        uint64_t lba = v->start_lba + (io->offset / v->sector_size);
        uint32_t cnt = io->buffer_length / v->sector_size;
        if (ext->kernel && ext->kernel->read_sectors)
            return ext->kernel->read_sectors(lba, cnt, io->buffer);
        return NB_STATUS_DEVICE_ERROR;
    }
    case NVOLMGR_IOCTL_WRITE_VOLUME: {
        if (!req->buffer || req->buffer_length < sizeof(NVOLMGR_VOLUME_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NVOLMGR_VOLUME_IO *io = (NVOLMGR_VOLUME_IO *)req->buffer;
        if (io->volume_id >= ext->volume_count) return NB_STATUS_INVALID_PARAMETER;
        NVOLMGR_VOLUME *v = &ext->volumes[io->volume_id];
        if (v->read_only) return NB_STATUS_ACCESS_DENIED;
        uint64_t lba = v->start_lba + (io->offset / v->sector_size);
        uint32_t cnt = io->buffer_length / v->sector_size;
        if (ext->kernel && ext->kernel->write_sectors)
            return ext->kernel->write_sectors(lba, cnt, io->buffer);
        return NB_STATUS_DEVICE_ERROR;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nvolmgr_drv_read(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}
static NB_STATUS nvolmgr_drv_write(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = nvolmgr_drv_create;
    dt.close = nvolmgr_drv_close;
    dt.pnp = nvolmgr_drv_pnp;
    dt.power = nvolmgr_drv_power;
    dt.device_control = nvolmgr_drv_devctl;
    dt.read = nvolmgr_drv_read;
    dt.write = nvolmgr_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "nvolmgr0", sizeof(NVOLMGR_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NVOLMGR_DEVICE_EXT *ext = (NVOLMGR_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    nvolmgr_scan_volumes(ext);

    NB_LOG_INFO(kernel, "nvolmgr", "entry", "Volume manager initialized");
    return NB_STATUS_SUCCESS;
}
