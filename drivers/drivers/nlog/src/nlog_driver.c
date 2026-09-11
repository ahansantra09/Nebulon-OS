/**
 * nlog_driver.c - NLOG Logging Driver Entry Point & IRP Handlers
 *
 * This is the main entry point for the NLOG logging driver.
 * It provides structured logging services for all nbdrv drivers,
 * capturing log messages and routing them to configured outputs.
 */

#include "nlog/nlog.h"
#include <stdlib.h>
#include <string.h>


/* ================================================================
 *  Forward declarations
 * ================================================================ */

static NB_STATUS nlog_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);
static NB_STATUS nlog_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req);


/* ================================================================
 *  Dispatch table
 * ================================================================ */

static NB_DISPATCH_TABLE nlog_dispatch = {
    .create                 = nlog_drv_create,
    .close                  = nlog_drv_close,
    .read                   = nlog_drv_read,
    .write                  = nlog_drv_write,
    .device_control         = nlog_drv_devctl,
    .internal_device_control = NULL,
    .pnp                    = nlog_drv_pnp,
    .power                  = nlog_drv_power,
};


/* ================================================================
 *  Internal helpers
 * ================================================================ */

static NLOG_DRIVER_EXT *nlog_get_ext(NB_DRIVER_OBJECT *drv) {
    return (NLOG_DRIVER_EXT *)drv->driver_extension;
}

static void nlog_ring_init(NLOG_RING *ring, uint32_t capacity) {
    ring->entries = (NLOG_ENTRY *)calloc(capacity, sizeof(NLOG_ENTRY));
    ring->capacity = ring->entries ? capacity : 0;
    ring->head = 0;
    ring->tail = 0;
    ring->count = 0;
    ring->next_sequence = 1;
    nb_lock_init(&ring->lock);
}

static void nlog_ring_push(NLOG_RING *ring, const NLOG_ENTRY *entry) {
    if (!ring || !ring->entries || ring->capacity == 0) return;

    nb_lock_acquire(&ring->lock);

    NLOG_ENTRY *dest = &ring->entries[ring->tail];
    memcpy(dest, entry, sizeof(NLOG_ENTRY));
    dest->sequence = ring->next_sequence++;

    ring->tail = (ring->tail + 1) % ring->capacity;
    if (ring->count < ring->capacity)
        ring->count++;
    else
        ring->head = (ring->head + 1) % ring->capacity;

    nb_lock_release(&ring->lock);
}

__attribute__((unused))
static uint64_t nlog_get_timestamp_us(NB_KERNEL_IFACE *kernel) {
    if (kernel && kernel->get_time_us)
        return kernel->get_time_us();
    return 0;
}


/* ================================================================
 *  IRP Handlers
 * ================================================================ */

static NB_STATUS nlog_drv_create(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nlog_drv_close(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nlog_drv_read(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NLOG_DRIVER_EXT *ext = nlog_get_ext(dev->driver);
    if (!ext || !req->buffer)
        return NB_STATUS_INVALID_PARAMETER;

    NLOG_DEVICE_EXT *dext = (NLOG_DEVICE_EXT *)dev->device_extension;
    NLOG_RING *ring = dext ? dext->ring : &ext->ring;

    nb_lock_acquire(&ring->lock);
    uint32_t to_copy = ring->count;
    if (to_copy * sizeof(NLOG_ENTRY) > req->buffer_length)
        to_copy = req->buffer_length / sizeof(NLOG_ENTRY);

    uint8_t *dst = (uint8_t *)req->buffer;
    for (uint32_t i = 0; i < to_copy; i++) {
        uint32_t idx = (ring->head + i) % ring->capacity;
        memcpy(dst + i * sizeof(NLOG_ENTRY),
               &ring->entries[idx], sizeof(NLOG_ENTRY));
    }
    nb_lock_release(&ring->lock);

    req->bytes_transferred = to_copy * sizeof(NLOG_ENTRY);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nlog_drv_write(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    if (!req->buffer || req->buffer_length < sizeof(NLOG_ENTRY))
        return NB_STATUS_INVALID_PARAMETER;

    NLOG_DRIVER_EXT *ext = nlog_get_ext(dev->driver);
    if (!ext) return NB_STATUS_INVALID_PARAMETER;

    NLOG_ENTRY *incoming = (NLOG_ENTRY *)req->buffer;

    /* Check level filter */
    if (incoming->level < ext->global_level) {
        req->bytes_transferred = sizeof(NLOG_ENTRY);
        return NB_STATUS_SUCCESS;
    }

    /* Update statistics */
    ext->stats.total_entries++;
    if (incoming->level < 5)
        ext->stats.level_counts[incoming->level]++;

    /* Push to ring buffer */
    nlog_ring_push(&ext->ring, incoming);

    /* Output to target */
    if (ext->output.target_type & NLOG_TARGET_CONSOLE) {
        if (ext->kernel && ext->kernel->log) {
            ext->kernel->log(incoming->level, incoming->component,
                             incoming->source, "logged");
        }
    }

    req->bytes_transferred = sizeof(NLOG_ENTRY);
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nlog_drv_devctl(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    NLOG_DRIVER_EXT *ext = nlog_get_ext(dev->driver);
    if (!ext || !req->buffer)
        return NB_STATUS_INVALID_PARAMETER;

    switch (req->io_control_code) {
    case NLOG_IOCTL_SET_LEVEL: {
        if (req->buffer_length < sizeof(NLOG_LEVEL_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NLOG_LEVEL_INPUT *input = (NLOG_LEVEL_INPUT *)req->buffer;
        ext->global_level = input->level;
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_GET_LEVEL: {
        if (req->buffer_length < sizeof(NLOG_LEVEL_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NLOG_LEVEL_INPUT *output = (NLOG_LEVEL_INPUT *)req->buffer;
        output->level = ext->global_level;
        req->bytes_transferred = sizeof(NLOG_LEVEL_INPUT);
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_SET_MASK: {
        if (req->buffer_length < sizeof(NLOG_MASK_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NLOG_MASK_INPUT *mask_in = (NLOG_MASK_INPUT *)req->buffer;
        if (mask_in->component_id < NLOG_MAX_COMPONENTS) {
            ext->components[mask_in->component_id].flags = mask_in->mask;
        }
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_GET_MASK: {
        if (req->buffer_length < sizeof(NLOG_MASK_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NLOG_MASK_INPUT *mask_out = (NLOG_MASK_INPUT *)req->buffer;
        if (mask_out->component_id < NLOG_MAX_COMPONENTS) {
            mask_out->mask = ext->components[mask_out->component_id].flags;
        }
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_FLUSH: {
        nb_lock_acquire(&ext->ring.lock);
        ext->ring.head = 0;
        ext->ring.tail = 0;
        ext->ring.count = 0;
        nb_lock_release(&ext->ring.lock);
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_GET_BUFFER: {
        if (req->buffer_length < sizeof(NLOG_BUFFER_OUTPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;

        NLOG_BUFFER_OUTPUT *output = (NLOG_BUFFER_OUTPUT *)req->buffer;
        nb_lock_acquire(&ext->ring.lock);

        uint32_t count = ext->ring.count;
        if (count > NLOG_MAX_ENTRIES)
            count = NLOG_MAX_ENTRIES;

        uint32_t copy_size = count * sizeof(NLOG_ENTRY);
        if (copy_size > sizeof(output->data))
            copy_size = sizeof(output->data);

        uint8_t *dst = output->data;
        for (uint32_t i = 0; i < copy_size / sizeof(NLOG_ENTRY); i++) {
            uint32_t idx = (ext->ring.head + i) % ext->ring.capacity;
            memcpy(dst + i * sizeof(NLOG_ENTRY),
                   &ext->ring.entries[idx], sizeof(NLOG_ENTRY));
        }

        nb_lock_release(&ext->ring.lock);

        output->entry_count = copy_size / sizeof(NLOG_ENTRY);
        output->buffer_size = copy_size;
        req->bytes_transferred = sizeof(NLOG_BUFFER_OUTPUT) - sizeof(output->data) + copy_size;
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_CLEAR_BUFFER: {
        nb_lock_acquire(&ext->ring.lock);
        ext->ring.head = 0;
        ext->ring.tail = 0;
        ext->ring.count = 0;
        nb_lock_release(&ext->ring.lock);
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_ADD_FILTER: {
        if (req->buffer_length < sizeof(NLOG_FILTER_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        if (ext->filter_count >= NLOG_MAX_COMPONENTS)
            return NB_STATUS_INSUFFICIENT_RESOURCES;

        NLOG_FILTER_INPUT *input = (NLOG_FILTER_INPUT *)req->buffer;
        NLOG_FILTER *filt = &ext->filters[ext->filter_count];
        memset(filt->component_name, 0, sizeof(filt->component_name));
        memcpy(filt->component_name, input->component_name,
               sizeof(filt->component_name) - 1);
        filt->min_level = input->min_level;
        filt->max_level = input->max_level;
        filt->flags = input->flags;
        filt->enabled = 1;
        ext->filter_count++;
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_REMOVE_FILTER: {
        if (req->buffer_length < sizeof(NLOG_FILTER_INPUT))
            return NB_STATUS_BUFFER_TOO_SMALL;
        NLOG_FILTER_INPUT *rm_input = (NLOG_FILTER_INPUT *)req->buffer;
        for (uint32_t i = 0; i < ext->filter_count; i++) {
            if (nb_strncmp(ext->filters[i].component_name,
                           rm_input->component_name, 16) == 0) {
                ext->filters[i].enabled = 0;
                if (i < ext->filter_count - 1) {
                    memcpy(&ext->filters[i], &ext->filters[ext->filter_count - 1],
                           sizeof(NLOG_FILTER));
                }
                ext->filter_count--;
                break;
            }
        }
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_SET_OUTPUT: {
        if (req->buffer_length < sizeof(NLOG_OUTPUT_CONFIG))
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(&ext->output, req->buffer, sizeof(NLOG_OUTPUT_CONFIG));
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_GET_STATISTICS: {
        if (req->buffer_length < sizeof(NLOG_STATISTICS))
            return NB_STATUS_BUFFER_TOO_SMALL;
        memcpy(req->buffer, &ext->stats, sizeof(NLOG_STATISTICS));
        ext->stats.current_entries = ext->ring.count;
        ext->stats.buffer_usage = ext->ring.capacity ?
            (ext->ring.count * 10000 / ext->ring.capacity) : 0;
        ext->stats.component_count = ext->component_count;
        req->bytes_transferred = sizeof(NLOG_STATISTICS);
        return NB_STATUS_SUCCESS;
    }

    case NLOG_IOCTL_REGISTER_CALLBACK: {
        return NB_STATUS_SUCCESS;
    }

    default:
        return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS nlog_drv_pnp(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}

static NB_STATUS nlog_drv_power(NB_DEVICE_OBJECT *dev, NB_REQUEST *req) {
    (void)dev; (void)req;
    return NB_STATUS_SUCCESS;
}


/* ================================================================
 *  Driver Entry Point
 *
 *  Called by the kernel loader when the .nbdrv file is loaded.
 *  This is the equivalent of Windows DriverEntry().
 * ================================================================ */

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel) {
    NB_STATUS status;
    NB_DEVICE_OBJECT *device;

    if (!driver || !kernel)
        return NB_STATUS_INVALID_PARAMETER;

    driver->kernel = kernel;

    /* Allocate driver extension */
    NLOG_DRIVER_EXT *ext = (NLOG_DRIVER_EXT *)calloc(1, sizeof(NLOG_DRIVER_EXT));
    if (!ext) return NB_STATUS_INSUFFICIENT_RESOURCES;

    ext->kernel = kernel;
    ext->global_level = NLOG_LEVEL_DEBUG;
    ext->global_flags = NLOG_FLAG_TIMESTAMP | NLOG_FLAG_SEQUENCE;

    /* Initialize ring buffer */
    nlog_ring_init(&ext->ring, NLOG_MAX_ENTRIES);

    /* Initialize default console output */
    ext->output.target_type = NLOG_TARGET_CONSOLE;
    ext->output.flags = 0;

    /* Register default component */
    memset(ext->components[0].name, 0, sizeof(ext->components[0].name));
    memcpy(ext->components[0].name, "nlog", 4);
    ext->components[0].id = 0;
    ext->components[0].level = NLOG_LEVEL_DEBUG;
    ext->components[0].active = 1;
    ext->component_count = 1;

    driver->driver_extension = ext;
    driver->extension_size = sizeof(NLOG_DRIVER_EXT);

    /* Register dispatch table */
    status = nb_driver_register(driver, &nlog_dispatch);
    if (status != NB_STATUS_SUCCESS) {
        free(ext->ring.entries);
        free(ext);
        return status;
    }

    /* Create device */
    status = nb_device_create(driver, &device, "nlog0",
                             sizeof(NLOG_DEVICE_EXT));
    if (status != NB_STATUS_SUCCESS) {
        free(ext->ring.entries);
        free(ext);
        return status;
    }

    /* Link device extension to ring buffer */
    NLOG_DEVICE_EXT *dext = (NLOG_DEVICE_EXT *)device->device_extension;
    dext->driver_ext = ext;
    dext->ring = &ext->ring;
    ext->device = device;

    NB_LOG_INFO(kernel, "nlog", "entry",
                "NLOG driver loaded successfully");
    return NB_STATUS_SUCCESS;
}
