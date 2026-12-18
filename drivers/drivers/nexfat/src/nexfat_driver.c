#include <nbdrv.h>
#include <stdint.h>
#include <string.h>
#include "nexfat/nexfat.h"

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

static NB_STATUS nexfat_read_sectors(NEXFAT_DEVICE *dev, uint32_t lba, uint32_t count, void *buffer);
static NB_STATUS nexfat_write_sectors(NEXFAT_DEVICE *dev, uint32_t lba, uint32_t count, const void *buffer);
static uint32_t nexfat_cluster_to_lba(NEXFAT_DEVICE *dev, uint32_t cluster);
static uint32_t nexfat_get_fat_entry(NEXFAT_DEVICE *dev, uint32_t cluster);
static NB_STATUS nexfat_set_fat_entry(NEXFAT_DEVICE *dev, uint32_t cluster, uint32_t value);
static uint32_t nexfat_alloc_cluster(NEXFAT_DEVICE *dev);
static uint32_t nexfat_follow_chain(NEXFAT_DEVICE *dev, uint32_t cluster, uint32_t steps);
static uint32_t nexfat_get_cluster_size(NEXFAT_DEVICE *dev);
static NB_STATUS nexfat_read_cluster(NEXFAT_DEVICE *dev, uint32_t cluster, void *buffer);
static NB_STATUS nexfat_write_cluster(NEXFAT_DEVICE *dev, uint32_t cluster, const void *buffer);
static NB_STATUS nexfat_read_dir_entries(NEXFAT_DEVICE *dev, uint32_t cluster, uint8_t *buf, uint32_t buf_size);
static NB_STATUS nexfat_find_in_dir(NEXFAT_DEVICE *dev, uint32_t dir_cluster, const char *name, NEXFAT_FILE_HANDLE *out_handle);
static NB_STATUS nexfat_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nexfat_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nexfat_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nexfat_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nexfat_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nexfat_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nexfat_read_sectors(NEXFAT_DEVICE *dev, uint32_t lba, uint32_t count, void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint32_t bytes = count << dev->boot->bytes_per_sector_shift;

    status = nb_request_create(&req, NB_IRP_MJ_READ, buffer, bytes);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = (uint64_t)lba << dev->boot->bytes_per_sector_shift;
    return nb_request_complete(req, NB_STATUS_SUCCESS, bytes);
}

static NB_STATUS nexfat_write_sectors(NEXFAT_DEVICE *dev, uint32_t lba, uint32_t count, const void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint32_t bytes = count << dev->boot->bytes_per_sector_shift;

    status = nb_request_create(&req, NB_IRP_MJ_WRITE, (void *)buffer, bytes);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = (uint64_t)lba << dev->boot->bytes_per_sector_shift;
    return nb_request_complete(req, NB_STATUS_SUCCESS, bytes);
}

static uint32_t nexfat_cluster_to_lba(NEXFAT_DEVICE *dev, uint32_t cluster) {
    return dev->cluster_heap_lba + ((uint64_t)(cluster - 2) << dev->boot->sectors_per_cluster_shift);
}

static uint32_t nexfat_get_fat_entry(NEXFAT_DEVICE *dev, uint32_t cluster) {
    uint32_t fat_offset = cluster * 4;
    uint32_t fat_lba = dev->boot->fat_offset + (fat_offset >> dev->boot->bytes_per_sector_shift);
    uint32_t offset_in_sector = fat_offset & ((1u << dev->boot->bytes_per_sector_shift) - 1);

    uint8_t sector_buf[512];
    nexfat_read_sectors(dev, fat_lba, 1, sector_buf);
    uint32_t *entry = (uint32_t *)(sector_buf + offset_in_sector);
    return *entry;
}

static NB_STATUS nexfat_set_fat_entry(NEXFAT_DEVICE *dev, uint32_t cluster, uint32_t value) {
    uint32_t fat_offset = cluster * 4;
    uint32_t fat_lba = dev->boot->fat_offset + (fat_offset >> dev->boot->bytes_per_sector_shift);
    uint32_t offset_in_sector = fat_offset & ((1u << dev->boot->bytes_per_sector_shift) - 1);

    uint8_t sector_buf[512];
    nexfat_read_sectors(dev, fat_lba, 1, sector_buf);
    uint32_t *entry = (uint32_t *)(sector_buf + offset_in_sector);
    *entry = value;
    return nexfat_write_sectors(dev, fat_lba, 1, sector_buf);
}

static uint32_t nexfat_alloc_cluster(NEXFAT_DEVICE *dev) {
    for (uint32_t c = 2; c < dev->boot->cluster_count + 2; c++) {
        if (nexfat_get_fat_entry(dev, c) == EXFAT_FREE_CLUSTER) {
            nexfat_set_fat_entry(dev, c, EXFAT_EOC);
            return c;
        }
    }
    return 0;
}

static uint32_t nexfat_follow_chain(NEXFAT_DEVICE *dev, uint32_t cluster, uint32_t steps) {
    for (uint32_t i = 0; i < steps; i++) {
        uint32_t next = nexfat_get_fat_entry(dev, cluster);
        if (next >= EXFAT_EOC) return cluster;
        cluster = next;
    }
    return cluster;
}

static uint32_t nexfat_get_cluster_size(NEXFAT_DEVICE *dev) {
    return (1u << dev->boot->bytes_per_sector_shift) << dev->boot->sectors_per_cluster_shift;
}

static NB_STATUS nexfat_read_cluster(NEXFAT_DEVICE *dev, uint32_t cluster, void *buffer) {
    uint32_t lba = nexfat_cluster_to_lba(dev, cluster);
    uint32_t sectors = 1u << dev->boot->sectors_per_cluster_shift;
    return nexfat_read_sectors(dev, lba, sectors, buffer);
}

static NB_STATUS nexfat_write_cluster(NEXFAT_DEVICE *dev, uint32_t cluster, const void *buffer) {
    uint32_t lba = nexfat_cluster_to_lba(dev, cluster);
    uint32_t sectors = 1u << dev->boot->sectors_per_cluster_shift;
    return nexfat_write_sectors(dev, lba, sectors, buffer);
}

static NB_STATUS nexfat_read_dir_entries(NEXFAT_DEVICE *dev, uint32_t cluster, uint8_t *buf, uint32_t buf_size) {
    uint32_t cluster_size = nexfat_get_cluster_size(dev);
    uint32_t total = 0;
    uint32_t current = cluster;

    while (current >= 2 && current < EXFAT_EOC && total + cluster_size <= buf_size) {
        NB_STATUS s = nexfat_read_cluster(dev, current, buf + total);
        if (s != NB_STATUS_SUCCESS) return s;
        total += cluster_size;
        current = nexfat_get_fat_entry(dev, current);
        if (current >= EXFAT_EOC) break;
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nexfat_find_in_dir(NEXFAT_DEVICE *dev, uint32_t dir_cluster, const char *name, NEXFAT_FILE_HANDLE *out_handle) {
    uint32_t cluster_size = nexfat_get_cluster_size(dev);
    uint8_t *dir_buf = dev->kernel->alloc_pool(cluster_size * 4);
    if (!dir_buf) return NB_STATUS_INSUFFICIENT_RESOURCES;

    NB_STATUS s = nexfat_read_dir_entries(dev, dir_cluster, dir_buf, cluster_size * 4);
    if (s != NB_STATUS_SUCCESS) {
        dev->kernel->free_pool(dir_buf);
        return s;
    }

    uint32_t pos = 0;
    EXFAT_FILE_ENTRY *file_entry = NULL;
    EXFAT_STREAM_ENTRY *stream_entry = NULL;
    char *name_buf = NULL;

    while (pos < cluster_size * 4) {
        uint8_t *entry = dir_buf + pos;
        uint8_t type = entry[0];

        if (type == EXFAT_ENTRY_EOF) break;
        if (type == EXFAT_ENTRY_FILE) {
            file_entry = (EXFAT_FILE_ENTRY *)entry;
            stream_entry = NULL;
            name_buf = NULL;
        } else if (type == EXFAT_ENTRY_STREAM && file_entry) {
            stream_entry = (EXFAT_STREAM_ENTRY *)entry;
            if (stream_entry->name_length > 0) {
                name_buf = dev->kernel->alloc_pool(stream_entry->name_length * 2 + 2);
            }
        } else if (type == EXFAT_ENTRY_FILENAME && stream_entry && name_buf) {
            uint8_t fn_name_len = entry[1];
            uint16_t *fn_name = (uint16_t *)(entry + 2);
            char *utf8 = name_buf;

            for (uint32_t i = 0; i < fn_name_len && i < 15; i++) {
                uint16_t wc = fn_name[i];
                if (wc < 0x80) {
                    *utf8++ = (char)wc;
                } else if (wc < 0x800) {
                    *utf8++ = (char)(0xC0 | (wc >> 6));
                    *utf8++ = (char)(0x80 | (wc & 0x3F));
                } else {
                    *utf8++ = (char)(0xE0 | (wc >> 12));
                    *utf8++ = (char)(0x80 | ((wc >> 6) & 0x3F));
                    *utf8++ = (char)(0x80 | (wc & 0x3F));
                }
            }
            *utf8 = '\0';

            if (strcmp(name_buf, name) == 0) {
                out_handle->first_cluster = stream_entry->first_cluster;
                out_handle->current_cluster = stream_entry->first_cluster;
                out_handle->file_pos = 0;
                out_handle->valid_data_length = stream_entry->valid_data_length;
                out_handle->attributes = file_entry->file_attributes;
                dev->kernel->free_pool(name_buf);
                dev->kernel->free_pool(dir_buf);
                return NB_STATUS_SUCCESS;
            }

            dev->kernel->free_pool(name_buf);
            name_buf = NULL;
            stream_entry = NULL;
            file_entry = NULL;
        } else if (type >= 0x01 && type <= 0x04) {
            file_entry = NULL;
            stream_entry = NULL;
            if (name_buf) {
                dev->kernel->free_pool(name_buf);
                name_buf = NULL;
            }
        }

        pos += 32;
    }

    if (name_buf) dev->kernel->free_pool(name_buf);
    dev->kernel->free_pool(dir_buf);
    return NB_STATUS_ERROR;
}

static NB_STATUS nexfat_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;
    const char *path = (const char *)request->buffer;

    nb_lock_acquire(&dev->lock);

    if (strcmp(path, "/") == 0) {
        NEXFAT_FILE_HANDLE *handle = dev->kernel->alloc_zero_pool(sizeof(NEXFAT_FILE_HANDLE));
        if (!handle) {
            nb_lock_release(&dev->lock);
            return NB_STATUS_INSUFFICIENT_RESOURCES;
        }
        handle->first_cluster = dev->boot->first_cluster;
        handle->current_cluster = dev->boot->first_cluster;
        handle->attributes = EXFAT_ATTR_DIRECTORY;
        if (dev->current_handle)
            dev->kernel->free_pool(dev->current_handle);
        dev->current_handle = handle;
        nb_lock_release(&dev->lock);
        return NB_STATUS_SUCCESS;
    }

    char path_buf[EXFAT_MAX_PATH];
    strncpy(path_buf, path, EXFAT_MAX_PATH - 1);
    path_buf[EXFAT_MAX_PATH - 1] = '\0';

    char *saveptr;
    char *token = fs_strtok(path_buf + 1, "/", &saveptr);
    uint32_t current_cluster = dev->boot->first_cluster;

    while (token) {
        NEXFAT_FILE_HANDLE tmp = {0};
        NB_STATUS s = nexfat_find_in_dir(dev, current_cluster, token, &tmp);
        if (s != NB_STATUS_SUCCESS) {
            nb_lock_release(&dev->lock);
            return s;
        }

        char *next = fs_strtok(NULL, "/", &saveptr);
        if (!next) {
            NEXFAT_FILE_HANDLE *handle = dev->kernel->alloc_pool(sizeof(NEXFAT_FILE_HANDLE));
            if (!handle) {
                nb_lock_release(&dev->lock);
                return NB_STATUS_INSUFFICIENT_RESOURCES;
            }
            memcpy(handle, &tmp, sizeof(NEXFAT_FILE_HANDLE));
            if (dev->current_handle)
                dev->kernel->free_pool(dev->current_handle);
            dev->current_handle = handle;
            nb_lock_release(&dev->lock);
            return NB_STATUS_SUCCESS;
        }

        current_cluster = tmp.first_cluster;
        token = next;
    }

    nb_lock_release(&dev->lock);
    return NB_STATUS_ERROR;
}

static NB_STATUS nexfat_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    (void)request;
    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;
    NEXFAT_FILE_HANDLE *handle = (NEXFAT_FILE_HANDLE *)dev->current_handle;

    if (handle) {
        nb_lock_acquire(&dev->lock);
        dev->kernel->free_pool(handle);
        dev->current_handle = NULL;
        nb_lock_release(&dev->lock);
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nexfat_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;
    NEXFAT_FILE_HANDLE *handle = (NEXFAT_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    uint64_t file_size = handle->valid_data_length;
    if (handle->file_pos >= file_size) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_END_OF_FILE;
    }

    uint64_t bytes_to_read = request->buffer_length;
    if (handle->file_pos + bytes_to_read > file_size)
        bytes_to_read = file_size - handle->file_pos;

    uint32_t cluster_size = nexfat_get_cluster_size(dev);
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

        uint32_t target = nexfat_follow_chain(dev, handle->first_cluster, (uint32_t)cluster_offset);
        nexfat_read_cluster(dev, target, cluster_buf);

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

static NB_STATUS nexfat_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;
    NEXFAT_FILE_HANDLE *handle = (NEXFAT_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    uint64_t bytes_to_write = request->buffer_length;
    const uint8_t *src = (const uint8_t *)request->buffer;
    uint64_t remaining = bytes_to_write;

    uint32_t cluster_size = nexfat_get_cluster_size(dev);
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
            target = nexfat_alloc_cluster(dev);
            if (target == 0) break;
            handle->first_cluster = target;
        } else {
            target = nexfat_follow_chain(dev, handle->first_cluster, (uint32_t)cluster_offset);
        }

        nexfat_read_cluster(dev, target, cluster_buf);

        uint64_t to_copy = cluster_size - offset_in_cluster;
        if (to_copy > remaining) to_copy = remaining;

        memcpy(cluster_buf + offset_in_cluster, src, to_copy);
        nexfat_write_cluster(dev, target, cluster_buf);

        src += to_copy;
        handle->file_pos += to_copy;
        remaining -= to_copy;

        if (remaining > 0) {
            uint32_t next = nexfat_get_fat_entry(dev, target);
            if (next >= EXFAT_EOC) {
                next = nexfat_alloc_cluster(dev);
                if (next == 0) break;
                nexfat_set_fat_entry(dev, target, next);
            }
        }
    }

    dev->kernel->free_pool(cluster_buf);

    if (handle->file_pos > handle->valid_data_length)
        handle->valid_data_length = handle->file_pos;

    request->bytes_transferred = bytes_to_write - remaining;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nexfat_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    switch (request->minor_function) {
        case 0x00: {
            struct {
                uint64_t total_clusters;
                uint64_t free_clusters;
                uint32_t cluster_size;
                uint32_t volume_flags;
            } *info = (void *)request->buffer;
            info->total_clusters = dev->boot->cluster_count;
            info->free_clusters = 0;
            info->cluster_size = nexfat_get_cluster_size(dev);
            info->volume_flags = dev->boot->volume_flags;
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

static NB_STATUS nexfat_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    switch (request->major_function) {
        case NB_IRP_MJ_CREATE:          return nexfat_create(device, request);
        case NB_IRP_MJ_CLOSE:           return nexfat_close(device, request);
        case NB_IRP_MJ_READ:            return nexfat_read(device, request);
        case NB_IRP_MJ_WRITE:           return nexfat_write(device, request);
        case NB_IRP_MJ_DEVICE_CONTROL:  return nexfat_device_control(device, request);
        default:                        return NB_STATUS_NOT_SUPPORTED;
    }
}

NB_STATUS nexfat_init(NB_DRIVER_OBJECT *driver) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    status = nb_device_create(driver, &device, "nexfat", sizeof(NEXFAT_DEVICE));
    if (status != NB_STATUS_SUCCESS)
        return status;

    NEXFAT_DEVICE *dev = (NEXFAT_DEVICE *)device->device_extension;
    nb_lock_init(&dev->lock);

    NB_DISPATCH_TABLE dispatch = {0};
    dispatch.create = nexfat_dispatch;
    dispatch.close = nexfat_dispatch;
    dispatch.read = nexfat_dispatch;
    dispatch.write = nexfat_dispatch;
    dispatch.device_control = nexfat_dispatch;

    status = nb_driver_register(driver, &dispatch);
    if (status != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(driver->kernel, "nexfat", "init", "Failed to register driver");
        return status;
    }

    NB_LOG_INFO(driver->kernel, "nexfat", "init", "exFAT driver loaded");
    return NB_STATUS_SUCCESS;
}
