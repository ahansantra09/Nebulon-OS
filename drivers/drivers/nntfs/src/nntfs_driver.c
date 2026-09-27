#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#include <nbdrv.h>
#include <stdint.h>
#include <string.h>
#include "nntfs/nntfs.h"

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

static NB_STATUS nntfs_read_sectors(NNTFS_DEVICE *dev, int64_t lba, uint32_t count, void *buffer);
static uint32_t nntfs_cluster_to_lba(NNTFS_DEVICE *dev, int64_t lcn);
static NB_STATUS nntfs_read_mft_record(NNTFS_DEVICE *dev, int64_t mft_ref, NTFS_MFT_RECORD *record);
static NTFS_ATTRIBUTE *nntfs_find_attribute(NTFS_MFT_RECORD *record, uint32_t type);
static NB_STATUS nntfs_parse_data_runs(NTFS_ATTRIBUTE *attr, uint32_t *clusters, uint32_t *count);
static NB_STATUS nntfs_find_file(NNTFS_DEVICE *dev, int64_t dir_mft, const char *name, NNTFS_FILE_HANDLE *out_handle);
static NB_STATUS nntfs_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nntfs_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nntfs_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nntfs_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nntfs_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nntfs_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nntfs_read_sectors(NNTFS_DEVICE *dev, int64_t lba, uint32_t count, void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint32_t bytes = count * dev->bpb->bytes_per_sector;

    status = nb_request_create(&req, NB_IRP_MJ_READ, buffer, bytes);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = (uint64_t)lba * dev->bpb->bytes_per_sector;
    return nb_request_complete(req, NB_STATUS_SUCCESS, bytes);
}

static uint32_t nntfs_cluster_to_lba(NNTFS_DEVICE *dev, int64_t lcn) {
    return (uint32_t)(lcn * dev->bpb->sectors_per_cluster);
}

static NB_STATUS nntfs_read_mft_record(NNTFS_DEVICE *dev, int64_t mft_ref, NTFS_MFT_RECORD *record) {
    int64_t record_size = NTFS_MFT_RECORD_SIZE;
    int64_t lcn = dev->bpb->mft_lcn + (mft_ref * record_size) / dev->bytes_per_cluster;
    uint32_t lba = nntfs_cluster_to_lba(dev, lcn);
    uint32_t sectors = (uint32_t)(record_size / dev->bpb->bytes_per_sector);

    return nntfs_read_sectors(dev, lba, sectors, record);
}

static NTFS_ATTRIBUTE *nntfs_find_attribute(NTFS_MFT_RECORD *record, uint32_t type) {
    uint16_t offset = record->attributes_offset;

    while (offset < record->bytes_used) {
        NTFS_ATTRIBUTE *attr = (NTFS_ATTRIBUTE *)(void *)((uint8_t *)record + offset);
        if (attr->type == 0xFFFFFFFF) break;
        if (attr->type == type) return attr;
        offset += attr->length;
    }

    return NULL;
}

static NB_STATUS nntfs_parse_data_runs(NTFS_ATTRIBUTE *attr, uint32_t *clusters, uint32_t *count) {
    uint8_t *run_start = (uint8_t *)attr + attr->nr.data_runs_offset;
    uint8_t *pos = run_start;
    int64_t current_lcn = 0;
    uint32_t idx = 0;
    uint32_t max_clusters = *count;

    *count = 0;

    while (*pos != 0 && idx < max_clusters) {
        uint8_t header = *pos++;
        uint8_t run_len_size = header & 0x0F;
        uint8_t run_off_size = (header >> 4) & 0x0F;

        if (run_len_size == 0) break;

        uint64_t run_len = 0;
        for (int i = 0; i < run_len_size; i++)
            run_len |= ((uint64_t)*pos++) << (i * 8);

        int64_t run_off = 0;
        if (run_off_size > 0) {
            for (int i = 0; i < run_off_size; i++)
                run_off |= ((int64_t)*pos++) << (i * 8);
            if (run_off & ((int64_t)((uint64_t)1 << (run_off_size * 8 - 1))))
                run_off |= (int64_t)((uint64_t)~(uint64_t)0 << (run_off_size * 8));
            current_lcn += run_off;
        }

        for (uint64_t i = 0; i < run_len && idx < max_clusters; i++) {
            clusters[idx++] = (uint32_t)current_lcn;
        }

        current_lcn += (int64_t)run_len;
    }

    *count = idx;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nntfs_find_file(NNTFS_DEVICE *dev, int64_t dir_mft, const char *name, NNTFS_FILE_HANDLE *out_handle) {
    NTFS_MFT_RECORD record;
    NB_STATUS s;

    s = nntfs_read_mft_record(dev, dir_mft, &record);
    if (s != NB_STATUS_SUCCESS) return s;

    NTFS_ATTRIBUTE *index_root = nntfs_find_attribute(&record, NTFS_ATTR_INDEX_ROOT);
    if (!index_root) return NB_STATUS_ERROR;

    uint8_t *data = (uint8_t *)&index_root->resident + index_root->resident.value_offset;
    uint32_t data_len = index_root->resident.value_length;

    uint32_t pos = 0;
    while (pos + 16 <= data_len) {
        uint32_t entry_len = *(uint32_t *)(data + pos + 8);
        if (entry_len == 0) break;

        int64_t file_ref = *(int64_t *)(data + pos);
        uint16_t name_offset = *(uint16_t *)(data + pos + 16);
        uint8_t name_len = *(uint8_t *)(data + pos + 18);
        uint8_t fn_ns = *(uint8_t *)(data + pos + 19);
        (void)fn_ns;

        if (name_len > 0 && (file_ref & 0xFFFFFFFFFFFF) != 5) {
            char fname[256];
            uint16_t *wname = (uint16_t *)(data + pos + name_offset);
            int j = 0;
            for (int i = 0; i < name_len && i < 255; i++) {
                if (wname[i] < 128)
                    fname[j++] = (char)wname[i];
            }
            fname[j] = '\0';

            if (strcmp(fname, name) == 0) {
                int64_t target_mft = file_ref & 0xFFFFFFFFFFFF;
                NTFS_MFT_RECORD target_record;
                s = nntfs_read_mft_record(dev, target_mft, &target_record);
                if (s != NB_STATUS_SUCCESS) return s;

                NTFS_ATTRIBUTE *data_attr = nntfs_find_attribute(&target_record, NTFS_ATTR_DATA);

                out_handle->mft_ref = target_mft;
                out_handle->file_pos = 0;

                if (data_attr && !data_attr->non_resident) {
                    out_handle->data_size = data_attr->resident.value_length;
                    out_handle->data_run_count = 0;
                } else if (data_attr) {
                    out_handle->data_size = data_attr->nr.data_size;
                    uint32_t count = 256;
                    nntfs_parse_data_runs(data_attr, out_handle->data_run_clusters, &count);
                    out_handle->data_run_count = count;
                } else {
                    out_handle->data_size = 0;
                    out_handle->data_run_count = 0;
                }

                (void)name_offset;
                return NB_STATUS_SUCCESS;
            }
        }

        pos += entry_len;
    }

    return NB_STATUS_ERROR;
}

static NB_STATUS nntfs_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NNTFS_DEVICE *dev = (NNTFS_DEVICE *)device->device_extension;
    const char *path = (const char *)request->buffer;

    nb_lock_acquire(&dev->lock);

    if (strcmp(path, "/") == 0) {
        NNTFS_FILE_HANDLE *handle = dev->kernel->alloc_zero_pool(sizeof(NNTFS_FILE_HANDLE));
        if (!handle) {
            nb_lock_release(&dev->lock);
            return NB_STATUS_INSUFFICIENT_RESOURCES;
        }
        handle->mft_ref = 5;
        if (dev->current_handle)
            dev->kernel->free_pool(dev->current_handle);
        dev->current_handle = handle;
        nb_lock_release(&dev->lock);
        return NB_STATUS_SUCCESS;
    }

    char path_buf[NTFS_MAX_PATH];
    strncpy(path_buf, path, NTFS_MAX_PATH - 1);
    path_buf[NTFS_MAX_PATH - 1] = '\0';

    char *saveptr;
    char *token = fs_strtok(path_buf + 1, "/", &saveptr);
    int64_t current_mft = 5;

    while (token) {
        NNTFS_FILE_HANDLE tmp = {0};
        NB_STATUS s = nntfs_find_file(dev, current_mft, token, &tmp);
        if (s != NB_STATUS_SUCCESS) {
            nb_lock_release(&dev->lock);
            return s;
        }

        char *next = fs_strtok(NULL, "/", &saveptr);
        if (!next) {
            NNTFS_FILE_HANDLE *handle = dev->kernel->alloc_pool(sizeof(NNTFS_FILE_HANDLE));
            if (!handle) {
                nb_lock_release(&dev->lock);
                return NB_STATUS_INSUFFICIENT_RESOURCES;
            }
            memcpy(handle, &tmp, sizeof(NNTFS_FILE_HANDLE));
            if (dev->current_handle)
                dev->kernel->free_pool(dev->current_handle);
            dev->current_handle = handle;
            nb_lock_release(&dev->lock);
            return NB_STATUS_SUCCESS;
        }

        current_mft = tmp.mft_ref;
        token = next;
    }

    nb_lock_release(&dev->lock);
    return NB_STATUS_ERROR;
}

static NB_STATUS nntfs_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    (void)request;
    NNTFS_DEVICE *dev = (NNTFS_DEVICE *)device->device_extension;
    NNTFS_FILE_HANDLE *handle = (NNTFS_FILE_HANDLE *)dev->current_handle;

    if (handle) {
        nb_lock_acquire(&dev->lock);
        dev->kernel->free_pool(handle);
        dev->current_handle = NULL;
        nb_lock_release(&dev->lock);
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nntfs_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NNTFS_DEVICE *dev = (NNTFS_DEVICE *)device->device_extension;
    NNTFS_FILE_HANDLE *handle = (NNTFS_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    if (handle->file_pos >= (uint64_t)handle->data_size) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_END_OF_FILE;
    }

    uint64_t bytes_to_read = request->buffer_length;
    if (handle->file_pos + bytes_to_read > (uint64_t)handle->data_size)
        bytes_to_read = handle->data_size - handle->file_pos;

    if (handle->data_run_count == 0) {
        NTFS_MFT_RECORD record;
        NB_STATUS s = nntfs_read_mft_record(dev, handle->mft_ref, &record);
        if (s != NB_STATUS_SUCCESS) {
            nb_lock_release(&dev->lock);
            return s;
        }

        NTFS_ATTRIBUTE *data_attr = nntfs_find_attribute(&record, NTFS_ATTR_DATA);
        if (data_attr && !data_attr->non_resident) {
            uint8_t *data = (uint8_t *)&data_attr->resident + data_attr->resident.value_offset;
            uint64_t to_copy = data_attr->resident.value_length - handle->file_pos;
            if (to_copy > bytes_to_read) to_copy = bytes_to_read;
            memcpy(request->buffer, data + handle->file_pos, to_copy);
            handle->file_pos += to_copy;
            request->bytes_transferred = to_copy;
            nb_lock_release(&dev->lock);
            return NB_STATUS_SUCCESS;
        }
    }

    uint32_t cluster_size = dev->bytes_per_cluster;
    uint8_t *buf = dev->kernel->alloc_pool(bytes_to_read);
    if (!buf) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    uint64_t start_cluster = handle->file_pos / cluster_size;
    uint32_t offset_in_cluster = (uint32_t)(handle->file_pos % cluster_size);
    uint64_t clusters_needed = (bytes_to_read + offset_in_cluster + cluster_size - 1) / cluster_size;

    uint64_t bytes_read = 0;
    for (uint64_t i = 0; i < clusters_needed && start_cluster + i < handle->data_run_count; i++) {
        uint32_t lcn = handle->data_run_clusters[start_cluster + i];
        uint32_t lba = nntfs_cluster_to_lba(dev, lcn);
        uint8_t cluster_buf[4096];

        NB_STATUS s = nntfs_read_sectors(dev, lba, dev->bpb->sectors_per_cluster, cluster_buf);
        if (s != NB_STATUS_SUCCESS) break;

        uint64_t to_copy = cluster_size - offset_in_cluster;
        if (to_copy > bytes_to_read - bytes_read) to_copy = bytes_to_read - bytes_read;

        memcpy(buf + bytes_read, cluster_buf + offset_in_cluster, to_copy);
        bytes_read += to_copy;
        offset_in_cluster = 0;
    }

    memcpy(request->buffer, buf, bytes_read);
    dev->kernel->free_pool(buf);

    handle->file_pos += bytes_read;
    request->bytes_transferred = bytes_read;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nntfs_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    (void)device;
    (void)request;
    return NB_STATUS_NOT_SUPPORTED;
}

static NB_STATUS nntfs_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NNTFS_DEVICE *dev = (NNTFS_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    switch (request->minor_function) {
        case 0x00: {
            struct {
                int64_t total_sectors;
                uint32_t bytes_per_sector;
                uint32_t sectors_per_cluster;
                uint32_t mft_lcn;
            } *info = (void *)request->buffer;
            info->total_sectors = dev->bpb->total_sectors;
            info->bytes_per_sector = dev->bpb->bytes_per_sector;
            info->sectors_per_cluster = dev->bpb->sectors_per_cluster;
            info->mft_lcn = (uint32_t)dev->bpb->mft_lcn;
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

static NB_STATUS nntfs_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    switch (request->major_function) {
        case NB_IRP_MJ_CREATE:          return nntfs_create(device, request);
        case NB_IRP_MJ_CLOSE:           return nntfs_close(device, request);
        case NB_IRP_MJ_READ:            return nntfs_read(device, request);
        case NB_IRP_MJ_WRITE:           return nntfs_write(device, request);
        case NB_IRP_MJ_DEVICE_CONTROL:  return nntfs_device_control(device, request);
        default:                        return NB_STATUS_NOT_SUPPORTED;
    }
}

NB_STATUS nntfs_init(NB_DRIVER_OBJECT *driver) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    status = nb_device_create(driver, &device, "nntfs", sizeof(NNTFS_DEVICE));
    if (status != NB_STATUS_SUCCESS)
        return status;

    NNTFS_DEVICE *dev = (NNTFS_DEVICE *)device->device_extension;
    nb_lock_init(&dev->lock);

    NB_DISPATCH_TABLE dispatch = {0};
    dispatch.create = nntfs_dispatch;
    dispatch.close = nntfs_dispatch;
    dispatch.read = nntfs_dispatch;
    dispatch.write = nntfs_dispatch;
    dispatch.device_control = nntfs_dispatch;

    status = nb_driver_register(driver, &dispatch);
    if (status != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(driver->kernel, "nntfs", "init", "Failed to register driver");
        return status;
    }

    NB_LOG_INFO(driver->kernel, "nntfs", "init", "NTFS read-only driver loaded");
    return NB_STATUS_SUCCESS;
}
