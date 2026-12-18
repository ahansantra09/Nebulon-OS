#ifndef DRV_LOAD_H
#define DRV_LOAD_H

#include <stdint.h>

#define MAX_BOOT_DRIVERS   32
#define MAX_LOADED_DRIVERS 64
#define MAX_DRIVER_NAME    64

typedef void (*drv_entry_fn)(void *driver_obj, void *kernel_iface);

typedef struct {
    char     name[MAX_DRIVER_NAME];
    uint64_t address;
    uint64_t size;
} drv_blob_t;

typedef struct {
    char         name[MAX_DRIVER_NAME];
    void        *base;
    uint32_t     size;
    drv_entry_fn entry;
    int          loaded;
    int          started;
} loaded_drv_t;

int  drv_load_parse_header(const void *data, uint32_t size);
void drv_load_from_blobs(drv_blob_t *blobs, uint32_t count);
void drv_load_from_memory(const char *name, void *data, uint32_t size);

extern loaded_drv_t g_loaded_drivers[MAX_LOADED_DRIVERS];
extern uint32_t     g_loaded_driver_count;

#endif
