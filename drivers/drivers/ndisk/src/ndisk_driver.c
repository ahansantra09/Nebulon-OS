#include "ndisk/ndisk.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

#define MBR_PARTITION_TABLE_LBA 0
#define MBR_SIGNATURE_OFFSET    0x1FE
#define GPT_HEADER_LBA          1
#define GPT_SIGNATURE           "EFI PART"
#define MBR_PARTITION_TYPE_GPT  0xEE

static NB_STATUS ndisk_read_sectors_from_kernel(NDISK_DEVICE_EXT *ext, uint64_t lba, uint32_t count, void *buf) {
    if (ext->kernel && ext->kernel->read_sectors)
        return ext->kernel->read_sectors(lba, count, buf);
    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS ndisk_write_sectors_to_kernel(NDISK_DEVICE_EXT *ext, uint64_t lba, uint32_t count, const void *buf) {
    if (ext->kernel && ext->kernel->write_sectors)
        return ext->kernel->write_sectors(lba, count, buf);
    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS ndisk_parse_mbr(NDISK_DEVICE_EXT *ext) {
    uint8_t mbr[512];
    memset(mbr, 0, sizeof(mbr));
    NB_STATUS st = ndisk_read_sectors_from_kernel(ext, 0, 1, mbr);
    if (st != NB_STATUS_SUCCESS) return st;

    if (mbr[MBR_SIGNATURE_OFFSET] != 0x55 || mbr[MBR_SIGNATURE_OFFSET + 1] != 0xAA)
        return NB_STATUS_NOT_FOUND;

    ext->partition_count = 0;
    ext->is_gpt = 0;

    for (uint32_t i = 0; i < 4 && ext->partition_count < NDISK_MAX_PARTS; i++) {
        uint8_t *entry = &mbr[446 + i * 16];
        uint8_t type = entry[4];
        if (type == 0) continue;

        if (type == MBR_PARTITION_TYPE_GPT) {
            ext->is_gpt = 1;
            continue;
        }

        NDISK_PARTITION *part = &ext->partitions[ext->partition_count];
        memset(part, 0, sizeof(*part));
        part->type = type;
        part->active = (entry[0] == 0x80) ? 1 : 0;
        part->start_lba = ((uint64_t)entry[8] | ((uint64_t)entry[9] << 8) |
                           ((uint64_t)entry[10] << 16) | ((uint64_t)entry[11] << 24));
        part->sector_count = ((uint64_t)entry[12] | ((uint64_t)entry[13] << 8) |
                              ((uint64_t)entry[14] << 16) | ((uint64_t)entry[15] << 24));
        part->end_lba = part->start_lba + part->sector_count - 1;

        switch (type) {
        case 0x01: case 0x04: case 0x06: case 0x0B: case 0x0C: case 0x0E:
            nb_strncpy(part->name, "FAT", 72);
            break;
        case 0x07:
            nb_strncpy(part->name, "NTFS/HPFS", 72);
            break;
        case 0x82:
            nb_strncpy(part->name, "LinuxSwap", 72);
            break;
        case 0x83:
            nb_strncpy(part->name, "Linux", 72);
            break;
        case 0x8E:
            nb_strncpy(part->name, "LinuxLVM", 72);
            break;
        case 0xA5:
            nb_strncpy(part->name, "BSD", 72);
            break;
        default:
            nb_strncpy(part->name, "Unknown", 72);
            break;
        }

        ext->partition_count++;
    }

    memcpy(ext->disk_id, &mbr[440], 4);
    return NB_STATUS_SUCCESS;
}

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
} GPT_HEADER;

typedef struct {
    uint8_t  type_guid[16];
    uint8_t  unique_guid[16];
    uint64_t start_lba;
    uint64_t end_lba;
    uint64_t attributes;
    char     name[72];
} GPT_PARTITION_ENTRY;

static NB_STATUS ndisk_parse_gpt(NDISK_DEVICE_EXT *ext) {
    uint8_t hdr_buf[512];
    memset(hdr_buf, 0, sizeof(hdr_buf));
    NB_STATUS st = ndisk_read_sectors_from_kernel(ext, GPT_HEADER_LBA, 1, hdr_buf);
    if (st != NB_STATUS_SUCCESS) return st;

    GPT_HEADER *hdr = (GPT_HEADER *)hdr_buf;
    if (memcmp(hdr->signature, GPT_SIGNATURE, 8) != 0) {
        ext->is_gpt = 0;
        return ndisk_parse_mbr(ext);
    }

    ext->is_gpt = 1;
    memcpy(ext->disk_id, hdr->disk_guid, 16);

    uint32_t entries_per_sector = 512 / hdr->partition_entry_size;
    uint32_t total_entries = hdr->num_partition_entries;
    uint32_t sectors_needed = (total_entries + entries_per_sector - 1) / entries_per_sector;

    if (sectors_needed > 32) sectors_needed = 32;

    void *entries_buf = NULL;
    if (ext->kernel && ext->kernel->alloc_zero_pool)
        entries_buf = ext->kernel->alloc_zero_pool(sectors_needed * 512);
    if (!entries_buf) return NB_STATUS_INSUFFICIENT_RESOURCES;

    st = ndisk_read_sectors_from_kernel(ext, hdr->partition_entry_lba, sectors_needed, entries_buf);
    if (st != NB_STATUS_SUCCESS) {
        if (ext->kernel && ext->kernel->free_pool) ext->kernel->free_pool(entries_buf);
        return st;
    }

    ext->partition_count = 0;
    uint8_t zero_guid[16];
    memset(zero_guid, 0, 16);

    for (uint32_t i = 0; i < total_entries && ext->partition_count < NDISK_MAX_PARTS; i++) {
        GPT_PARTITION_ENTRY *entry = (GPT_PARTITION_ENTRY *)((uint8_t *)entries_buf + i * hdr->partition_entry_size);
        if (memcmp(entry->type_guid, zero_guid, 16) == 0) continue;

        NDISK_PARTITION *part = &ext->partitions[ext->partition_count];
        memset(part, 0, sizeof(*part));
        part->type = 0x07;
        part->active = (i == 0) ? 1 : 0;
        part->start_lba = entry->start_lba;
        part->end_lba = entry->end_lba;
        part->sector_count = entry->end_lba - entry->start_lba + 1;
        part->attributes = (uint32_t)entry->attributes;

        char name_utf16[72];
        memset(name_utf16, 0, 72);
        uint32_t name_len = 36;
        if (name_len > 35) name_len = 35;
        for (uint32_t j = 0; j < name_len; j++) {
            uint16_t ch = entry->name[j];
            if (ch == 0) break;
            name_utf16[j] = (ch < 128) ? (char)ch : '?';
        }
        name_utf16[name_len] = 0;
        nb_strncpy(part->name, name_utf16, 72);

        ext->partition_count++;
    }

    if (ext->kernel && ext->kernel->free_pool) ext->kernel->free_pool(entries_buf);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ndisk_scan_partitions(NDISK_DEVICE_EXT *ext) {
    nb_lock_acquire(&ext->lock);

    ext->sector_size = NDISK_SECTOR_SIZE;
    ext->total_sectors = 2048 * 1024 * 2;
    ext->capacity_bytes = ext->total_sectors * ext->sector_size;
    ext->write_protect = 0;

    if (ext->kernel && ext->kernel->sector_size)
        ext->sector_size = ext->kernel->sector_size;

    NB_STATUS st = ndisk_parse_gpt(ext);
    if (st != NB_STATUS_SUCCESS)
        st = ndisk_parse_mbr(ext);

    nb_lock_release(&ext->lock);

    NB_LOG_INFO(ext->kernel, "ndisk", "scan",
                "Disk partition scan complete");
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ndisk_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS ndisk_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS ndisk_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}
static NB_STATUS ndisk_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS ndisk_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NDISK_DEVICE_EXT *ext = (NDISK_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NDISK_IOCTL_QUERY: {
        if (!req->buffer || req->buffer_length < sizeof(uint32_t))
            return NB_STATUS_BUFFER_TOO_SMALL;
        *(uint32_t *)req->buffer = ext->initialized ? 1 : 0;
        req->bytes_transferred = sizeof(uint32_t);
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_START: {
        ext->initialized = 1;
        NB_LOG_INFO(ext->kernel, "ndisk", "start", "Disk driver started");
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_STOP: {
        ext->initialized = 0;
        NB_LOG_INFO(ext->kernel, "ndisk", "stop", "Disk driver stopped");
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_GET_GEOMETRY: {
        if (!req->buffer || req->buffer_length < sizeof(NDISK_GEOMETRY))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NDISK_GEOMETRY *geo = (NDISK_GEOMETRY *)req->buffer;
        geo->total_sectors = ext->total_sectors;
        geo->sector_size = ext->sector_size;
        geo->heads = 16;
        geo->sectors_per_track = 63;
        geo->cylinders = (uint32_t)(ext->total_sectors / (geo->heads * geo->sectors_per_track));
        geo->capacity_bytes = ext->capacity_bytes;
        geo->removable = 0;
        geo->write_protect = ext->write_protect;
        req->bytes_transferred = sizeof(NDISK_GEOMETRY);
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_READ_SECTORS: {
        if (!req->buffer || req->buffer_length < sizeof(NDISK_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NDISK_SECTOR_IO *io = (NDISK_SECTOR_IO *)req->buffer;
        NB_STATUS st = ndisk_read_sectors_from_kernel(ext, io->lba, io->count, io->buffer);
        if (st == NB_STATUS_SUCCESS) ext->read_sectors_total += io->count;
        else ext->errors++;
        return st;
    }
    case NDISK_IOCTL_WRITE_SECTORS: {
        if (!req->buffer || req->buffer_length < sizeof(NDISK_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        if (ext->write_protect) return NB_STATUS_ACCESS_DENIED;
        NDISK_SECTOR_IO *io = (NDISK_SECTOR_IO *)req->buffer;
        NB_STATUS st = ndisk_write_sectors_to_kernel(ext, io->lba, io->count, io->buffer);
        if (st == NB_STATUS_SUCCESS) ext->write_sectors_total += io->count;
        else ext->errors++;
        return st;
    }
    case NDISK_IOCTL_SCAN_PARTITIONS: {
        return ndisk_scan_partitions(ext);
    }
    case NDISK_IOCTL_GET_PARTITION: {
        if (!req->buffer || req->buffer_length < sizeof(NDISK_PARTITION_TABLE))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NDISK_PARTITION_TABLE *pt = (NDISK_PARTITION_TABLE *)req->buffer;
        pt->disk_number = ext->disk_number;
        pt->entry_count = ext->partition_count;
        pt->is_gpt = ext->is_gpt;
        memcpy(pt->signature, ext->disk_id, 16);
        for (uint32_t i = 0; i < ext->partition_count && i < NDISK_MAX_PARTS; i++) {
            pt->entries[i].entry_index = i;
            pt->entries[i].type = ext->partitions[i].type;
            pt->entries[i].active = ext->partitions[i].active;
            pt->entries[i].start_lba = ext->partitions[i].start_lba;
            pt->entries[i].end_lba = ext->partitions[i].end_lba;
            pt->entries[i].sector_count = ext->partitions[i].sector_count;
            pt->entries[i].attributes = ext->partitions[i].attributes;
            nb_strncpy(pt->entries[i].name, ext->partitions[i].name, 72);
        }
        req->bytes_transferred = sizeof(NDISK_PARTITION_TABLE);
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_FLUSH: {
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_GET_DISK_ID: {
        if (!req->buffer || req->buffer_length < 16)
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(req->buffer, ext->disk_id, 16);
        req->bytes_transferred = 16;
        return NB_STATUS_SUCCESS;
    }
    case NDISK_IOCTL_VERIFY_SECTORS: {
        if (!req->buffer || req->buffer_length < sizeof(NDISK_SECTOR_IO))
            return NB_STATUS_BUFFER_TOO_SMALL;
        return NB_STATUS_SUCCESS;
    }
    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS ndisk_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NDISK_DEVICE_EXT *ext = (NDISK_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;

    uint64_t lba = req->offset / ext->sector_size;
    uint32_t count = req->buffer_length / ext->sector_size;
    NB_STATUS st = ndisk_read_sectors_from_kernel(ext, lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS) req->bytes_transferred = req->buffer_length;
    return st;
}

static NB_STATUS ndisk_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NDISK_DEVICE_EXT *ext = (NDISK_DEVICE_EXT *)dev->device_extension;
    if (!ext || !req) return NB_STATUS_INVALID_PARAMETER;
    if (!req->buffer || req->buffer_length == 0) return NB_STATUS_INVALID_PARAMETER;
    if (ext->write_protect) return NB_STATUS_ACCESS_DENIED;

    uint64_t lba = req->offset / ext->sector_size;
    uint32_t count = req->buffer_length / ext->sector_size;
    NB_STATUS st = ndisk_write_sectors_to_kernel(ext, lba, count, req->buffer);
    if (st == NB_STATUS_SUCCESS) req->bytes_transferred = req->buffer_length;
    return st;
}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    if (!driver || !kernel) return NB_STATUS_INVALID_PARAMETER;
    driver->kernel = kernel;

    NB_DISPATCH_TABLE dt;
    memset(&dt, 0, sizeof(dt));
    dt.create = ndisk_drv_create;
    dt.close = ndisk_drv_close;
    dt.pnp = ndisk_drv_pnp;
    dt.power = ndisk_drv_power;
    dt.device_control = ndisk_drv_devctl;
    dt.read = ndisk_drv_read;
    dt.write = ndisk_drv_write;

    NB_STATUS st = nb_driver_register(driver, &dt);
    if (st != NB_STATUS_SUCCESS) return st;

    NB_DEVICE_OBJECT *dev = NULL;
    st = nb_device_create(driver, &dev, "ndisk0", sizeof(NDISK_DEVICE_EXT));
    if (st != NB_STATUS_SUCCESS) return st;

    NDISK_DEVICE_EXT *ext = (NDISK_DEVICE_EXT *)dev->device_extension;
    memset(ext, 0, sizeof(*ext));
    ext->kernel = kernel;
    ext->device = dev;
    nb_lock_init(&ext->lock);

    ndisk_scan_partitions(ext);

    NB_LOG_INFO(kernel, "ndisk", "entry", "Disk driver initialized");
    return NB_STATUS_SUCCESS;
}
