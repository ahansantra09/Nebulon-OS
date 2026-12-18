#include <nbdrv.h>
#include <stdint.h>
#include <string.h>
#include "nfat32/nfat32.h"

static char *fs_strtok(char *str, const char *delim, char **saveptr) {
    if (str) *saveptr = str;
    if (!*saveptr) return NULL;
    char *start = *saveptr;
    while (**saveptr) {
        const char *d = delim;
        while (*d) {
            if (**saveptr == *d) {
                **saveptr = '\0';
                (*saveptr)++;
                if (*saveptr != start + 1) return start;
                start = *saveptr;
                d = delim;
                continue;
            }
            d++;
        }
        (*saveptr)++;
    }
    *saveptr = NULL;
    return start;
}

static NB_STATUS nfat32_read_sectors(NFAT32_DEVICE *dev, uint32_t lba, uint32_t count, void *buffer);
static NB_STATUS nfat32_write_sectors(NFAT32_DEVICE *dev, uint32_t lba, uint32_t count, const void *buffer);
static uint32_t nfat32_cluster_to_lba(NFAT32_DEVICE *dev, uint32_t cluster);
static uint32_t nfat32_get_fat_entry(NFAT32_DEVICE *dev, uint32_t cluster);
static NB_STATUS nfat32_set_fat_entry(NFAT32_DEVICE *dev, uint32_t cluster, uint32_t value);
static uint32_t nfat32_alloc_cluster(NFAT32_DEVICE *dev);
static void __attribute__((unused)) nfat32_free_cluster_chain(NFAT32_DEVICE *dev, uint32_t cluster);
static uint32_t nfat32_follow_chain(NFAT32_DEVICE *dev, uint32_t cluster, uint32_t steps);
static void __attribute__((unused)) nfat32_83_to_name(const uint8_t *name83, char *out);
static void nfat32_name_to_83(const char *name, uint8_t *out);
static FAT32_DIR_ENTRY *nfat32_find_in_dir(NFAT32_DEVICE *dev, uint32_t dir_cluster, const char *name);
static NB_STATUS nfat32_read_cluster(NFAT32_DEVICE *dev, uint32_t cluster, void *buffer);
static NB_STATUS nfat32_write_cluster(NFAT32_DEVICE *dev, uint32_t cluster, const void *buffer);
static NB_STATUS nfat32_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nfat32_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nfat32_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nfat32_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nfat32_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nfat32_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nfat32_read_sectors(NFAT32_DEVICE *dev, uint32_t lba, uint32_t count, void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint32_t bytes = count * dev->bpb->bytes_per_sector;

    status = nb_request_create(&req, NB_IRP_MJ_READ, buffer, bytes);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = (uint64_t)lba * dev->bpb->bytes_per_sector;
    return nb_request_complete(req, NB_STATUS_SUCCESS, bytes);
}

static NB_STATUS nfat32_write_sectors(NFAT32_DEVICE *dev, uint32_t lba, uint32_t count, const void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint32_t bytes = count * dev->bpb->bytes_per_sector;

    status = nb_request_create(&req, NB_IRP_MJ_WRITE, (void *)buffer, bytes);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = (uint64_t)lba * dev->bpb->bytes_per_sector;
    return nb_request_complete(req, NB_STATUS_SUCCESS, bytes);
}

static uint32_t nfat32_cluster_to_lba(NFAT32_DEVICE *dev, uint32_t cluster) {
    return dev->data_start_lba + (uint64_t)(cluster - 2) * dev->bpb->sectors_per_cluster;
}

static uint32_t nfat32_get_fat_entry(NFAT32_DEVICE *dev, uint32_t cluster) {
    uint32_t fat_lba = dev->fat_start_lba + (cluster * 4) / dev->bpb->bytes_per_sector;
    uint32_t fat_offset = (cluster * 4) % dev->bpb->bytes_per_sector;

    if (dev->fat_cached_lba != fat_lba) {
        nfat32_read_sectors(dev, fat_lba, 1, dev->fat_cache);
        dev->fat_cached_lba = fat_lba;
    }

    uint32_t *entries = (uint32_t *)dev->fat_cache;
    return entries[fat_offset / 4] & 0x0FFFFFFF;
}

static NB_STATUS nfat32_set_fat_entry(NFAT32_DEVICE *dev, uint32_t cluster, uint32_t value) {
    uint32_t fat_lba = dev->fat_start_lba + (cluster * 4) / dev->bpb->bytes_per_sector;
    uint32_t fat_offset = (cluster * 4) % dev->bpb->bytes_per_sector;

    if (dev->fat_cached_lba != fat_lba) {
        nfat32_read_sectors(dev, fat_lba, 1, dev->fat_cache);
    }

    uint32_t *entries = (uint32_t *)dev->fat_cache;
    entries[fat_offset / 4] = (entries[fat_offset / 4] & 0xF0000000) | (value & 0x0FFFFFFF);
    dev->fat_cached_lba = fat_lba;

    return nfat32_write_sectors(dev, fat_lba, 1, dev->fat_cache);
}

static uint32_t nfat32_alloc_cluster(NFAT32_DEVICE *dev) {
    for (uint32_t c = 2; c < dev->bpb->total_sectors_32 / dev->bpb->sectors_per_cluster; c++) {
        if (nfat32_get_fat_entry(dev, c) == FAT32_FREE_CLUSTER) {
            nfat32_set_fat_entry(dev, c, FAT32_EOC);
            return c;
        }
    }
    return 0;
}

static void __attribute__((unused)) nfat32_free_cluster_chain(NFAT32_DEVICE *dev, uint32_t cluster) {
    while (cluster >= 2 && cluster < FAT32_EOC) {
        uint32_t next = nfat32_get_fat_entry(dev, cluster);
        nfat32_set_fat_entry(dev, cluster, FAT32_FREE_CLUSTER);
        if (next >= FAT32_EOC) break;
        cluster = next;
    }
}

static uint32_t nfat32_follow_chain(NFAT32_DEVICE *dev, uint32_t cluster, uint32_t steps) {
    for (uint32_t i = 0; i < steps; i++) {
        uint32_t next = nfat32_get_fat_entry(dev, cluster);
        if (next >= FAT32_EOC) return cluster;
        cluster = next;
    }
    return cluster;
}

static void __attribute__((unused)) nfat32_83_to_name(const uint8_t *name83, char *out) {
    int i, j = 0;
    for (i = 0; i < 8 && name83[i] != ' '; i++)
        out[j++] = name83[i];
    if (name83[8] != ' ') {
        out[j++] = '.';
        for (i = 8; i < 11 && name83[i] != ' '; i++)
            out[j++] = name83[i];
    }
    out[j] = '\0';
}

static void nfat32_name_to_83(const char *name, uint8_t *out) {
    memset(out, ' ', 11);
    int i = 0, pos = 0;
    while (name[i] && name[i] != '.' && pos < 8)
        out[pos++] = (name[i] >= 'a' && name[i] <= 'z') ? name[i] - 32 : name[i++];
    if (name[i] == '.') {
        i++;
        pos = 8;
        while (name[i] && pos < 11)
            out[pos++] = (name[i] >= 'a' && name[i] <= 'z') ? name[i] - 32 : name[i++];
    }
}

static FAT32_DIR_ENTRY *nfat32_find_in_dir(NFAT32_DEVICE *dev, uint32_t dir_cluster, const char *name) {
    uint32_t cluster_size = dev->bpb->sectors_per_cluster * dev->bpb->bytes_per_sector;
    uint8_t *cluster_buf = dev->kernel->alloc_pool(cluster_size);
    if (!cluster_buf) return NULL;

    uint8_t name83[11];
    nfat32_name_to_83(name, name83);

    uint32_t cluster = dir_cluster;
    while (cluster >= 2 && cluster < FAT32_EOC) {
        uint32_t lba = nfat32_cluster_to_lba(dev, cluster);
        nfat32_read_sectors(dev, lba, dev->bpb->sectors_per_cluster, cluster_buf);

        uint32_t entries_per_cluster = cluster_size / sizeof(FAT32_DIR_ENTRY);
        for (uint32_t i = 0; i < entries_per_cluster; i++) {
            FAT32_DIR_ENTRY *entry = (FAT32_DIR_ENTRY *)(cluster_buf + i * sizeof(FAT32_DIR_ENTRY));
            if (entry->name[0] == 0x00) {
                dev->kernel->free_pool(cluster_buf);
                return NULL;
            }
            if (entry->name[0] == 0xE5) continue;
            if (entry->attr == FAT32_ATTR_LONG_NAME) continue;
            if (memcmp(entry->name, name83, 11) == 0) {
                FAT32_DIR_ENTRY *result = dev->kernel->alloc_pool(sizeof(FAT32_DIR_ENTRY));
                if (result) memcpy(result, entry, sizeof(FAT32_DIR_ENTRY));
                dev->kernel->free_pool(cluster_buf);
                return result;
            }
        }

        uint32_t next = nfat32_get_fat_entry(dev, cluster);
        if (next >= FAT32_EOC) break;
        cluster = next;
    }

    dev->kernel->free_pool(cluster_buf);
    return NULL;
}

static NB_STATUS nfat32_read_cluster(NFAT32_DEVICE *dev, uint32_t cluster, void *buffer) {
    uint32_t lba = nfat32_cluster_to_lba(dev, cluster);
    return nfat32_read_sectors(dev, lba, dev->bpb->sectors_per_cluster, buffer);
}

static NB_STATUS nfat32_write_cluster(NFAT32_DEVICE *dev, uint32_t cluster, const void *buffer) {
    uint32_t lba = nfat32_cluster_to_lba(dev, cluster);
    return nfat32_write_sectors(dev, lba, dev->bpb->sectors_per_cluster, buffer);
}

static NB_STATUS nfat32_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;
    const char *path = (const char *)request->buffer;

    nb_lock_acquire(&dev->lock);

    if (strcmp(path, "/") == 0) {
        NFAT32_FILE_HANDLE *handle = dev->kernel->alloc_zero_pool(sizeof(NFAT32_FILE_HANDLE));
        if (!handle) {
            nb_lock_release(&dev->lock);
            return NB_STATUS_INSUFFICIENT_RESOURCES;
        }
        handle->first_cluster = dev->bpb->root_cluster;
        handle->current_cluster = dev->bpb->root_cluster;
        handle->is_directory = 1;
        if (dev->current_handle)
            dev->kernel->free_pool(dev->current_handle);
        dev->current_handle = handle;
        nb_lock_release(&dev->lock);
        return NB_STATUS_SUCCESS;
    }

    char path_buf[FAT32_MAX_PATH];
    strncpy(path_buf, path, FAT32_MAX_PATH - 1);
    path_buf[FAT32_MAX_PATH - 1] = '\0';

    char *saveptr;
    char *token = fs_strtok(path_buf + 1, "/", &saveptr);
    uint32_t current_cluster = dev->bpb->root_cluster;

    while (token) {
        FAT32_DIR_ENTRY *entry = nfat32_find_in_dir(dev, current_cluster, token);
        if (!entry) {
            nb_lock_release(&dev->lock);
            return NB_STATUS_ERROR;
        }
        current_cluster = ((uint32_t)entry->first_cluster_high << 16) | entry->first_cluster_low;
        char *next = fs_strtok(NULL, "/", &saveptr);
        if (!next) {
            NFAT32_FILE_HANDLE *handle = dev->kernel->alloc_zero_pool(sizeof(NFAT32_FILE_HANDLE));
            if (!handle) {
                dev->kernel->free_pool(entry);
                nb_lock_release(&dev->lock);
                return NB_STATUS_INSUFFICIENT_RESOURCES;
            }
            handle->first_cluster = current_cluster;
            handle->current_cluster = current_cluster;
            handle->file_size = entry->file_size;
            handle->is_directory = (entry->attr & FAT32_ATTR_DIRECTORY) ? 1 : 0;
            dev->kernel->free_pool(entry);
            if (dev->current_handle)
                dev->kernel->free_pool(dev->current_handle);
            dev->current_handle = handle;
            nb_lock_release(&dev->lock);
            return NB_STATUS_SUCCESS;
        }
        dev->kernel->free_pool(entry);
        token = next;
    }

    nb_lock_release(&dev->lock);
    return NB_STATUS_ERROR;
}

static NB_STATUS nfat32_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    (void)request;
    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;
    NFAT32_FILE_HANDLE *handle = (NFAT32_FILE_HANDLE *)dev->current_handle;

    if (handle) {
        nb_lock_acquire(&dev->lock);
        dev->kernel->free_pool(handle);
        dev->current_handle = NULL;
        nb_lock_release(&dev->lock);
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nfat32_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;
    NFAT32_FILE_HANDLE *handle = (NFAT32_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    if (handle->file_pos >= handle->file_size) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_END_OF_FILE;
    }

    uint64_t bytes_to_read = request->buffer_length;
    if (handle->file_pos + bytes_to_read > handle->file_size)
        bytes_to_read = handle->file_size - handle->file_pos;

    uint32_t cluster_size = dev->bpb->sectors_per_cluster * dev->bpb->bytes_per_sector;
    uint8_t *cluster_buf = dev->kernel->alloc_pool(cluster_size);
    if (!cluster_buf) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    uint8_t *dst = (uint8_t *)request->buffer;
    uint64_t remaining = bytes_to_read;

    while (remaining > 0) {
        uint64_t cluster_offset = handle->file_pos / cluster_size;
        uint32_t offset_in_cluster = (uint32_t)(handle->file_pos % cluster_size);

        uint32_t target = nfat32_follow_chain(dev, handle->first_cluster, (uint32_t)cluster_offset);

        uint32_t lba = nfat32_cluster_to_lba(dev, target);
        nfat32_read_sectors(dev, lba, dev->bpb->sectors_per_cluster, cluster_buf);

        uint64_t to_copy = cluster_size - offset_in_cluster;
        if (to_copy > remaining) to_copy = remaining;

        memcpy(dst, cluster_buf + offset_in_cluster, to_copy);
        dst += to_copy;
        handle->file_pos += to_copy;
        remaining -= to_copy;
    }

    dev->kernel->free_pool(cluster_buf);
    request->bytes_transferred = bytes_to_read - remaining;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nfat32_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;
    NFAT32_FILE_HANDLE *handle = (NFAT32_FILE_HANDLE *)dev->current_handle;

    if (!handle || handle->is_directory) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    uint64_t bytes_to_write = request->buffer_length;
    const uint8_t *src = (const uint8_t *)request->buffer;
    uint64_t remaining = bytes_to_write;

    uint32_t cluster_size = dev->bpb->sectors_per_cluster * dev->bpb->bytes_per_sector;
    uint8_t *cluster_buf = dev->kernel->alloc_pool(cluster_size);
    if (!cluster_buf) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    while (remaining > 0) {
        uint64_t cluster_offset = handle->file_pos / cluster_size;
        uint32_t offset_in_cluster = (uint32_t)(handle->file_pos % cluster_size);

        uint32_t target = handle->first_cluster;
        if (target == 0) {
            target = nfat32_alloc_cluster(dev);
            if (target == 0) break;
            handle->first_cluster = target;
            handle->current_cluster = target;
        } else {
            target = nfat32_follow_chain(dev, handle->first_cluster, (uint32_t)cluster_offset);
        }

        nfat32_read_cluster(dev, target, cluster_buf);

        uint64_t to_copy = cluster_size - offset_in_cluster;
        if (to_copy > remaining) to_copy = remaining;

        memcpy(cluster_buf + offset_in_cluster, src, to_copy);
        nfat32_write_cluster(dev, target, cluster_buf);

        src += to_copy;
        handle->file_pos += to_copy;
        remaining -= to_copy;

        if (remaining > 0) {
            uint32_t next = nfat32_get_fat_entry(dev, target);
            if (next >= FAT32_EOC) {
                next = nfat32_alloc_cluster(dev);
                if (next == 0) break;
                nfat32_set_fat_entry(dev, target, next);
            }
        }
    }

    dev->kernel->free_pool(cluster_buf);

    if (handle->file_pos > handle->file_size)
        handle->file_size = (uint32_t)handle->file_pos;

    request->bytes_transferred = bytes_to_write - remaining;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nfat32_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    switch (request->minor_function) {
        case 0x00: {
            struct {
                uint32_t total_sectors;
                uint32_t free_sectors;
                uint32_t bytes_per_sector;
                uint32_t sectors_per_cluster;
                char volume_label[11];
            } *info = (void *)request->buffer;
            info->total_sectors = dev->bpb->total_sectors_32;
            info->bytes_per_sector = dev->bpb->bytes_per_sector;
            info->sectors_per_cluster = dev->bpb->sectors_per_cluster;
            info->free_sectors = 0;
            memcpy(info->volume_label, dev->bpb->volume_label, 11);
            request->bytes_transferred = sizeof(*info);
            break;
        }
        default:
            nb_lock_release(&dev->lock);
            return NB_STATUS_NOT_SUPPORTED;
    }

    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nfat32_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    switch (request->major_function) {
        case NB_IRP_MJ_CREATE:          return nfat32_create(device, request);
        case NB_IRP_MJ_CLOSE:           return nfat32_close(device, request);
        case NB_IRP_MJ_READ:            return nfat32_read(device, request);
        case NB_IRP_MJ_WRITE:           return nfat32_write(device, request);
        case NB_IRP_MJ_DEVICE_CONTROL:  return nfat32_device_control(device, request);
        default:                        return NB_STATUS_NOT_SUPPORTED;
    }
}

NB_STATUS nfat32_init(NB_DRIVER_OBJECT *driver) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    status = nb_device_create(driver, &device, "nfat32", sizeof(NFAT32_DEVICE));
    if (status != NB_STATUS_SUCCESS)
        return status;

    NFAT32_DEVICE *dev = (NFAT32_DEVICE *)device->device_extension;
    nb_lock_init(&dev->lock);

    NB_DISPATCH_TABLE dispatch = {0};
    dispatch.create = nfat32_dispatch;
    dispatch.close = nfat32_dispatch;
    dispatch.read = nfat32_dispatch;
    dispatch.write = nfat32_dispatch;
    dispatch.device_control = nfat32_dispatch;

    status = nb_driver_register(driver, &dispatch);
    if (status != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(driver->kernel, "nfat32", "init", "Failed to register driver");
        return status;
    }

    NB_LOG_INFO(driver->kernel, "nfat32", "init", "FAT32 driver loaded");
    return NB_STATUS_SUCCESS;
}
