#include <nbdrv.h>
#include <stdint.h>
#include <string.h>
#include "nxfs/nxfs.h"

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

static NB_STATUS nxfs_read_block(NXFS_DEVICE *dev, uint64_t block_num, void *buffer);
static NB_STATUS nxfs_write_block(NXFS_DEVICE *dev, uint64_t block_num, const void *buffer);
static uint32_t nxfs_get_block(NXFS_DEVICE *dev, NXFS_INODE *inode, uint64_t file_block);
static NXFS_INODE *nxfs_find_in_dir(NXFS_DEVICE *dev, NXFS_INODE *dir_inode, const char *name);
static NB_STATUS nxfs_open_path(NXFS_DEVICE *dev, const char *path, NXFS_INODE *out_inode);
static NB_STATUS nxfs_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nxfs_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nxfs_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nxfs_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nxfs_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request);
static NB_STATUS nxfs_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request);

static NB_STATUS nxfs_read_block(NXFS_DEVICE *dev, uint64_t block_num, void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint64_t offset = block_num * dev->sb->block_size;

    status = nb_request_create(&req, NB_IRP_MJ_READ, buffer, dev->sb->block_size);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = offset;
    return nb_request_complete(req, NB_STATUS_SUCCESS, dev->sb->block_size);
}

static NB_STATUS nxfs_write_block(NXFS_DEVICE *dev, uint64_t block_num, const void *buffer) {
    NB_REQUEST *req;
    NB_STATUS status;
    uint64_t offset = block_num * dev->sb->block_size;

    status = nb_request_create(&req, NB_IRP_MJ_WRITE, (void *)buffer, dev->sb->block_size);
    if (status != NB_STATUS_SUCCESS)
        return status;

    req->offset = offset;
    return nb_request_complete(req, NB_STATUS_SUCCESS, dev->sb->block_size);
}

static uint32_t nxfs_get_block(NXFS_DEVICE *dev, NXFS_INODE *inode, uint64_t file_block) {
    uint32_t bpi = dev->sb->block_size / sizeof(uint32_t);

    if (file_block < NXFS_DIRECT_BLOCKS)
        return inode->block_pointers[file_block];

    file_block -= NXFS_DIRECT_BLOCKS;

    if (file_block < bpi) {
        uint32_t indirect_buf[NXFS_BLOCK_SIZE / sizeof(uint32_t)];
        if (inode->block_pointers[NXFS_DIRECT_BLOCKS] == 0) return 0;
        nxfs_read_block(dev, inode->block_pointers[NXFS_DIRECT_BLOCKS], indirect_buf);
        return indirect_buf[file_block];
    }

    file_block -= bpi;

    if (file_block < (uint64_t)bpi * bpi) {
        uint32_t double_buf[NXFS_BLOCK_SIZE / sizeof(uint32_t)];
        uint32_t single_buf[NXFS_BLOCK_SIZE / sizeof(uint32_t)];
        if (inode->block_pointers[NXFS_DIRECT_BLOCKS + 1] == 0) return 0;
        nxfs_read_block(dev, inode->block_pointers[NXFS_DIRECT_BLOCKS + 1], double_buf);
        uint32_t idx1 = file_block / bpi;
        uint32_t idx2 = file_block % bpi;
        if (double_buf[idx1] == 0) return 0;
        nxfs_read_block(dev, double_buf[idx1], single_buf);
        return single_buf[idx2];
    }

    return 0;
}

static NXFS_INODE *nxfs_find_in_dir(NXFS_DEVICE *dev, NXFS_INODE *dir_inode, const char *name) {
    uint8_t block_buf[NXFS_BLOCK_SIZE];
    uint64_t dir_size = dir_inode->size;
    uint64_t offset = 0;

    while (offset < dir_size) {
        uint64_t file_block = offset / NXFS_BLOCK_SIZE;
        uint32_t block = nxfs_get_block(dev, dir_inode, file_block);
        if (block == 0) break;

        nxfs_read_block(dev, block, block_buf);

        uint64_t pos_in_block = offset % NXFS_BLOCK_SIZE;
        while (pos_in_block < NXFS_BLOCK_SIZE) {
            NXFS_DIR_ENTRY *entry = (NXFS_DIR_ENTRY *)(block_buf + pos_in_block);
            if (entry->rec_len == 0) break;
            if (entry->inode != 0 &&
                entry->name_len == (uint8_t)strlen(name) &&
                memcmp(entry->name, name, entry->name_len) == 0) {
                NXFS_INODE *result = (NXFS_INODE *)dev->kernel->alloc_pool(sizeof(NXFS_INODE));
                if (result) {
                    uint64_t inode_num = entry->inode - 1;
                    uint64_t inode_block = inode_num / NXFS_INODES_PER_BLOCK;
                    uint64_t inode_off = inode_num % NXFS_INODES_PER_BLOCK;
                    uint8_t inode_buf[NXFS_BLOCK_SIZE];
                    nxfs_read_block(dev, 2 + inode_block, inode_buf);
                    memcpy(result, inode_buf + inode_off * NXFS_INODE_SIZE, sizeof(NXFS_INODE));
                }
                return result;
            }
            offset += entry->rec_len;
            pos_in_block += entry->rec_len;
        }
        offset = (file_block + 1) * NXFS_BLOCK_SIZE;
    }
    return NULL;
}

static NB_STATUS nxfs_open_path(NXFS_DEVICE *dev, const char *path, NXFS_INODE *out_inode) {
    if (strcmp(path, "/") == 0) {
        memcpy(out_inode, dev->root_inode, sizeof(NXFS_INODE));
        return NB_STATUS_SUCCESS;
    }

    char path_buf[NXFS_MAX_PATH];
    strncpy(path_buf, path, NXFS_MAX_PATH - 1);
    path_buf[NXFS_MAX_PATH - 1] = '\0';

    NXFS_INODE *current = (NXFS_INODE *)dev->kernel->alloc_pool(sizeof(NXFS_INODE));
    if (!current) return NB_STATUS_INSUFFICIENT_RESOURCES;
    memcpy(current, dev->root_inode, sizeof(NXFS_INODE));

    char *saveptr;
    char *token = fs_strtok(path_buf + 1, "/", &saveptr);
    while (token) {
        NXFS_INODE *found = nxfs_find_in_dir(dev, current, token);
        dev->kernel->free_pool(current);
        if (!found) return NB_STATUS_ERROR;
        current = found;
        token = fs_strtok(NULL, "/", &saveptr);
    }

    memcpy(out_inode, current, sizeof(NXFS_INODE));
    dev->kernel->free_pool(current);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_create(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;
    const char *path = (const char *)request->buffer;

    nb_lock_acquire(&dev->lock);

    NXFS_INODE inode;
    NB_STATUS status = nxfs_open_path(dev, path, &inode);
    if (status != NB_STATUS_SUCCESS) {
        nb_lock_release(&dev->lock);
        return status;
    }

    NXFS_FILE_HANDLE *handle = (NXFS_FILE_HANDLE *)dev->kernel->alloc_zero_pool(sizeof(NXFS_FILE_HANDLE));
    if (!handle) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }

    handle->inode = inode;
    handle->file_pos = 0;

    if (dev->current_handle)
        dev->kernel->free_pool(dev->current_handle);
    dev->current_handle = handle;

    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_close(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    (void)request;
    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;
    NXFS_FILE_HANDLE *handle = (NXFS_FILE_HANDLE *)dev->current_handle;

    if (handle) {
        nb_lock_acquire(&dev->lock);
        dev->kernel->free_pool(handle);
        dev->current_handle = NULL;
        nb_lock_release(&dev->lock);
    }

    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_read(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;
    NXFS_FILE_HANDLE *handle = (NXFS_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    uint64_t file_size = handle->inode.size;
    if (handle->file_pos >= file_size) {
        nb_lock_release(&dev->lock);
        return NB_STATUS_END_OF_FILE;
    }

    uint64_t bytes_to_read = request->buffer_length;
    if (handle->file_pos + bytes_to_read > file_size)
        bytes_to_read = file_size - handle->file_pos;

    uint8_t *dst = (uint8_t *)request->buffer;
    uint64_t remaining = bytes_to_read;

    while (remaining > 0) {
        uint64_t file_block = handle->file_pos / NXFS_BLOCK_SIZE;
        uint32_t block_offset = (uint32_t)(handle->file_pos % NXFS_BLOCK_SIZE);
        uint32_t block = nxfs_get_block(dev, &handle->inode, file_block);
        if (block == 0) break;

        uint8_t block_buf[NXFS_BLOCK_SIZE];
        nxfs_read_block(dev, block, block_buf);

        uint64_t to_copy = NXFS_BLOCK_SIZE - block_offset;
        if (to_copy > remaining) to_copy = remaining;

        memcpy(dst, block_buf + block_offset, to_copy);
        dst += to_copy;
        handle->file_pos += to_copy;
        remaining -= to_copy;
    }

    request->bytes_transferred = bytes_to_read - remaining;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_write(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;
    NXFS_FILE_HANDLE *handle = (NXFS_FILE_HANDLE *)dev->current_handle;

    if (!handle) return NB_STATUS_ERROR;
    if (!(handle->inode.mode & NXFS_S_IFREG)) return NB_STATUS_ERROR;

    nb_lock_acquire(&dev->lock);

    uint64_t bytes_to_write = request->buffer_length;
    const uint8_t *src = (const uint8_t *)request->buffer;
    uint64_t remaining = bytes_to_write;

    while (remaining > 0) {
        uint64_t file_block = handle->file_pos / NXFS_BLOCK_SIZE;
        uint32_t block_offset = (uint32_t)(handle->file_pos % NXFS_BLOCK_SIZE);
        uint32_t block = nxfs_get_block(dev, &handle->inode, file_block);

        if (block == 0) {
            if (dev->sb->free_blocks == 0) break;
            block = (uint32_t)--dev->sb->free_blocks;
            if (file_block < NXFS_DIRECT_BLOCKS)
                handle->inode.block_pointers[file_block] = block;
        }

        uint8_t block_buf[NXFS_BLOCK_SIZE];
        if (block_offset > 0 || remaining < NXFS_BLOCK_SIZE)
            nxfs_read_block(dev, block, block_buf);

        uint64_t to_copy = NXFS_BLOCK_SIZE - block_offset;
        if (to_copy > remaining) to_copy = remaining;

        memcpy(block_buf + block_offset, src, to_copy);
        nxfs_write_block(dev, block, block_buf);

        src += to_copy;
        handle->file_pos += to_copy;
        remaining -= to_copy;
    }

    uint64_t bytes_written = bytes_to_write - remaining;
    if (handle->file_pos > handle->inode.size)
        handle->inode.size = handle->file_pos;

    request->bytes_transferred = bytes_written;
    nb_lock_release(&dev->lock);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nxfs_device_control(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;

    nb_lock_acquire(&dev->lock);

    switch (request->minor_function) {
        case 0x00: {
            struct {
                uint64_t total_blocks;
                uint64_t free_blocks;
                uint64_t block_size;
                uint64_t inode_count;
                char volume_name[16];
            } *info = (void *)request->buffer;
            info->total_blocks = dev->sb->total_blocks;
            info->free_blocks = dev->sb->free_blocks;
            info->block_size = dev->sb->block_size;
            info->inode_count = dev->sb->inode_count;
            memcpy(info->volume_name, dev->sb->volume_name, 16);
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

static NB_STATUS nxfs_dispatch(NB_DEVICE_OBJECT *device, NB_REQUEST *request) {
    switch (request->major_function) {
        case NB_IRP_MJ_CREATE:          return nxfs_create(device, request);
        case NB_IRP_MJ_CLOSE:           return nxfs_close(device, request);
        case NB_IRP_MJ_READ:            return nxfs_read(device, request);
        case NB_IRP_MJ_WRITE:           return nxfs_write(device, request);
        case NB_IRP_MJ_DEVICE_CONTROL:  return nxfs_device_control(device, request);
        default:                        return NB_STATUS_NOT_SUPPORTED;
    }
}

NB_STATUS nxfs_init(NB_DRIVER_OBJECT *driver) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    status = nb_device_create(driver, &device, "nxfs", sizeof(NXFS_DEVICE));
    if (status != NB_STATUS_SUCCESS)
        return status;

    NXFS_DEVICE *dev = (NXFS_DEVICE *)device->device_extension;
    nb_lock_init(&dev->lock);

    NB_DISPATCH_TABLE dispatch = {0};
    dispatch.create = nxfs_dispatch;
    dispatch.close = nxfs_dispatch;
    dispatch.read = nxfs_dispatch;
    dispatch.write = nxfs_dispatch;
    dispatch.device_control = nxfs_dispatch;

    status = nb_driver_register(driver, &dispatch);
    if (status != NB_STATUS_SUCCESS) {
        NB_LOG_ERROR(driver->kernel, "nxfs", "init", "Failed to register driver");
        return status;
    }

    NB_LOG_INFO(driver->kernel, "nxfs", "init", "Nebulon XFS driver loaded");
    return NB_STATUS_SUCCESS;
}
