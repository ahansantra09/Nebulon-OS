#include "npartmgr/npartmgr.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

#define GPT_SIGNATURE "EFI PART"
#define MBR_SIG_OFFSET 0x1FE
#define MBR_PART_OFFSET 446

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
} NPARTMGR_GPT_HDR;

typedef struct {
    uint8_t  type_guid[16];
    uint8_t  unique_guid[16];
    uint64_t start_lba;
    uint64_t end_lba;
    uint64_t attributes;
    char     name[72];
} NPARTMGR_GPT_ENTRY;

static NB_STATUS npartmgr_read_sector(NPARTMGR_DEVICE_EXT *ext, uint64_t lba, void *buf) {
    if (ext->kernel && ext->kernel->read_sectors)
        return ext->kernel->read_sectors(lba, 1, buf);
    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS npartmgr_parse_mbr(NPARTMGR_DEVICE_EXT *ext, uint32_t disk_idx) {
    NPARTMGR_DISK *disk = &ext->disks[disk_idx];
    uint8_t mbr[512];
    memset(mbr, 0, sizeof(mbr));

    NB_STATUS st = npartmgr_read_sector(ext, 0, mbr);
    if (st != NB_STATUS_SUCCESS) return st;

    if (mbr[MBR_SIG_OFFSET] != 0x55 || mbr[MBR_SIG_OFFSET + 1] != 0xAA)
        return NB_STATUS_NOT_FOUND;

    disk->table_type = NPARTMGR_TABLE_MBR;
    disk->partition_count = 0;

    int has_gpt = 0;
    for (uint32_t i = 0; i < 4; i++) {
        uint8_t *e = &mbr[MBR_PART_OFFSET + i * 16];
        if (e[4] == 0xEE) { has_gpt = 1; break; }
    }

    if (has_gpt) return NB_STATUS_NOT_FOUND;

    for (uint32_t i = 0; i < 4 && disk->partition_count < NPARTMGR_MAX_PARTITIONS; i++) {
        uint8_t *e = &mbr[MBR_PART_OFFSET + i * 16];
        uint8_t type = e[4];
        if (type == 0) continue;

        NPARTMGR_PARTITION *p = &disk->partitions[disk->partition_count];
        memset(p, 0, sizeof(*p));
        p->table_type = NPARTMGR_TABLE_MBR;
        p->active = (e[0] == 0x80);
        p->start_lba = ((uint64_t)e[8] | ((uint64_t)e[9] << 8) |
                         ((uint64_t)e[10] << 16) | ((uint64_t)e[11] << 24));
        p->sector_count = ((uint64_t)e[12] | ((uint64_t)e[13] << 8) |
                            ((uint64_t)e[14] << 16) | ((uint64_t)e[15] << 24));
        p->end_lba = p->start_lba + p->sector_count - 1;

        uint8_t guid[16];
        memset(guid, 0, 16);
        guid[0] = type;
        memcpy(p->type_guid, guid, 16);

        uint8_t uguid[16];
        memset(uguid, 0, 16);
        uguid[0] = (uint8_t)disk->disk_number;
        uguid[1] = (uint8_t)i;
        memcpy(p->unique_guid, uguid, 16);

        char dev[32];
        memset(dev, 0, 32);
        dev[0] = 'n'; dev[1] = 'v'; dev[2] = 'o'; dev[3] = 'l';
        dev[4] = '0' + (char)disk->disk_number;
        dev[5] = 'p'; dev[6] = '0' + (char)i;
        nb_strncpy(p->device_name, dev, 32);
        p->attributes = 0;

        disk->partition_count++;
        ext->total_partitions++;
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS npartmgr_parse_gpt(NPARTMGR_DEVICE_EXT *ext, uint32_t disk_idx) {
    NPARTMGR_DISK *disk = &ext->disks[disk_idx];
    uint8_t hdr_buf[512];

    NB_STATUS st = npartmgr_read_sector(ext, 1, hdr_buf);
    if (st != NB_STATUS_SUCCESS) return st;

    NPARTMGR_GPT_HDR *hdr = (NPARTMGR_GPT_HDR *)hdr_buf;
    if (memcmp(hdr->signature, GPT_SIGNATURE, 8) != 0)
        return NB_STATUS_NOT_FOUND;

    disk->table_type = NPARTMGR_TABLE_GPT;
    memcpy(disk->disk_guid, hdr->disk_guid, 16);

    uint32_t entries_per_sector = 512 / hdr->partition_entry_size;
    uint32_t total = hdr->num_partition_entries;
    uint32_t sectors = (total + entries_per_sector - 1) / entries_per_sector;
    if (sectors > 32) sectors = 32;

    void *buf = NULL;
    if (ext->kernel && ext->kernel->alloc_zero_pool)
        buf = ext->kernel->alloc_zero_pool(sectors * 512);
    if (!buf) return NB_STATUS_INSUFFICIENT_RESOURCES;

    st = ext->kernel->read_sectors(hdr->partition_entry_lba, sectors, buf);
    if (st != NB_STATUS_SUCCESS) {
        if (ext->kernel->free_pool) ext->kernel->free_pool(buf);
        return st;
    }

    disk->partition_count = 0;
    uint8_t zero_guid[16];
    memset(zero_guid, 0, 16);

    for (uint32_t i = 0; i < total && disk->partition_count < NPARTMGR_MAX_PARTITIONS; i++) {
        NPARTMGR_GPT_ENTRY *e = (NPARTMGR_GPT_ENTRY *)((uint8_t *)buf + i * hdr->partition_entry_size);
        if (memcmp(e->type_guid, zero_guid, 16) == 0) continue;

        NPARTMGR_PARTITION *p = &disk->partitions[disk->partition_count];
        memset(p, 0, sizeof(*p));
        p->table_type = NPARTMGR_TABLE_GPT;
        memcpy(p->type_guid, e->type_guid, 16);
        memcpy(p->unique_guid, e->unique_guid, 16);
        p->start_lba = e->start_lba;
        p->end_lba = e->end_lba;
        p->sector_count = e->end_lba - e->start_lba + 1;
        p->attributes = (uint32_t)e->attributes;
        p->active = (i == 0);

        char name[72];
        memset(name, 0, 72);
        uint32_t len = 36;
        if (len > 35) len = 35;
        for (uint32_t j = 0; j < len; j++) {
            uint16_t ch = e->name[j];
            if (ch == 0) break;
            name[j] = (ch < 128) ? (char)ch : '?';
        }
        nb_strncpy(p->name, name, 72);

        char dev[32];
        memset(dev, 0, 32);
        dev[0] = 'n'; dev[1] = 'v'; dev[2] = 'o'; dev[3] = 'l';
        dev[4] = '0' + (char)disk->disk_number;
        dev[5] = 'p';
        uint32_t pnum = disk->partition_count;
        if (pnum < 10) dev[6] = '0' + (char)pnum;
        else { dev[6] = '1'; dev[7] = '0' + (char)(pnum - 10); }
        nb_strncpy(p->device_name, dev, 32);

        disk->partition_count++;
        ext->total_partitions++;
    }

    if (ext->kernel->free_pool) ext->kernel->free_pool(buf);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS npartmgr_scan_disks(NPARTMGR_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);
    ext->disk_count = 0;
    ext->total_partitions = 0;

    for (uint32_t d = 0; d < NPARTMGR_MAX_DISKS; d++) {
        NPARTMGR_DISK *disk = &ext->disks[d];
        memset(disk, 0, sizeof(*disk));
        disk->disk_number = d;
        disk->sector_size = NPARTMGR_SECTOR_SIZE;
        disk->total_sectors = 2048 * 1024 * 2;

        NB_STATUS st = npartmgr_parse_gpt(ext, d);
        if (st != NB_STATUS_SUCCESS) {
            st = npartmgr_parse_mbr(ext, d);
            if (st != NB_STATUS_SUCCESS) continue;
        }

        ext->disk_count++;
    }

    nb_lock_release(&ext->lock);
    NB_LOG_INFO(ext->kernel, "npartmgr", "scan", "Partition scan complete");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS npartmgr_drv_create(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS npartmgr_drv_close(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS npartmgr_drv_pnp(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}
static NB_STATUS npartmgr_drv_power(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_SUCCESS;
}

static NB_STATUS npartmgr_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NPARTMGR_DEVICE_EXT *ext = (NPARTMGR_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NPARTMGR_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "npartmgr", "start", "Partition manager started");
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_STOP: {
        ext->initialized = 0;
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_SCAN_DISKS: {
        return npartmgr_scan_disks(ext);
    }
    case NPARTMGR_IOCTL_GET_PARTITION_INFO: {
        if (!req->buffer || req->buffer_length < sizeof(NPARTMGR_PARTITION_INFO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t *args = (uint32_t *)req->buffer;
        uint32_t dsk = args[0];
        uint32_t pidx = args[1];
        if (dsk >= ext->disk_count) return NB_STATUS_INVALID_PARAMETER;
        NPARTMGR_DISK *disk = &ext->disks[dsk];
        if (pidx >= disk->partition_count) return NB_STATUS_INVALID_PARAMETER;
        NPARTMGR_PARTITION *src = &disk->partitions[pidx];
        NPARTMGR_PARTITION_INFO *info = (NPARTMGR_PARTITION_INFO *)req->buffer;
        info->disk_number = disk->disk_number;
        info->partition_index = pidx;
        info->partition_number = pidx + 1;
        info->table_type = src->table_type;
        memcpy(info->type_guid, src->type_guid, 16);
        memcpy(info->unique_guid, src->unique_guid, 16);
        info->start_lba = src->start_lba;
        info->end_lba = src->end_lba;
        info->sector_count = src->sector_count;
        info->attributes = src->attributes;
        info->active = src->active;
        info->hidden = src->hidden;
        info->read_only = src->read_only;
        nb_strncpy(info->name, src->name, 72);
        nb_strncpy(info->device_name, src->device_name, 32);
        req->bytes_transferred = sizeof(NPARTMGR_PARTITION_INFO);
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_READ_PARTITION: {
        if (!req->buffer || req->buffer_length < sizeof(NPARTMGR_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_WRITE_PARTITION: {
        if (!req->buffer || req->buffer_length < sizeof(NPARTMGR_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return NB_STATUS_SUCCESS;
    }
    case NPARTMGR_IOCTL_GET_TABLE: {
        if (!req->buffer || req->buffer_length < sizeof(NPARTMGR_DISK_TABLE))
            return NB_STATUS_BUFFER_TOO_SMALL;
        uint32_t dsk = *(uint32_t *)req->buffer;
        if (dsk >= ext->disk_count) return NB_STATUS_INVALID_PARAMETER;
        NPARTMGR_DISK *disk = &ext->disks[dsk];
        NPARTMGR_DISK_TABLE *t = (NPARTMGR_DISK_TABLE *)req->buffer;
        t->disk_number = disk->disk_number;
        t->table_type = disk->table_type;
        t->partition_count = disk->partition_count;
        memcpy(t->disk_guid, disk->disk_guid, 16);
        req->bytes_transferred = sizeof(NPARTMGR_DISK_TABLE);
        return NB_STATUS_SUCCESS;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS npartmgr_drv_read(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}
static NB_STATUS npartmgr_drv_write(NB_DEVICE_OBJECT *d, NB_REQUEST *r) {
    (void)d; (void)r; return NB_STATUS_NOT_SUPPORTED;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = npartmgr_drv_create;
    dt.close = npartmgr_drv_close;
    dt.pnp = npartmgr_drv_pnp;
    dt.power = npartmgr_drv_power;
    dt.device_control = npartmgr_drv_devctl;
    dt.read = npartmgr_drv_read;
    dt.write = npartmgr_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "npartmgr0", sizeof(NPARTMGR_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NPARTMGR_DEVICE_EXT *ext = (NPARTMGR_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    npartmgr_scan_disks(ext);

    NB_LOG_INFO(kernel, "npartmgr", "entry", "Partition manager initialized");
    return NB_STATUS_SUCCESS;
}
