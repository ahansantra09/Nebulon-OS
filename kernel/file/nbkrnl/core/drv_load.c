#include "drv_load.h"
#include "kprint.h"
#include "kpool.h"
#include <stddef.h>
#include <stdint.h>

loaded_drv_t g_loaded_drivers[MAX_LOADED_DRIVERS];
uint32_t     g_loaded_driver_count = 0;

static inline int nbdrv_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline void nbdrv_strncpy(char *dst, const char *src, uint32_t max)
{
    uint32_t i;
    for (i = 0; i < max - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

int drv_load_parse_header(const void *data, uint32_t size)
{
    if (size < 128) return -1;
    const uint8_t *base = (const uint8_t *)data;
    uint32_t magic = *(const uint32_t *)base;
    if (magic != 0x5644424E) {
        kprint_str("[DRV] bad magic ");
        kprint_hex32(magic);
        kprint_str("\r\n");
        return -1;
    }
    return 0;
}

void drv_load_from_memory(const char *name, void *data, uint32_t size)
{
    if (g_loaded_driver_count >= MAX_LOADED_DRIVERS) {
        kprint_str("[DRV] driver table full\r\n");
        return;
    }
    for (uint32_t i = 0; i < g_loaded_driver_count; i++) {
        if (nbdrv_strcmp(g_loaded_drivers[i].name, name) == 0) {
            kprint_str("[DRV] already loaded: ");
            kprint_str(name);
            kprint_str("\r\n");
            return;
        }
    }
    if (drv_load_parse_header(data, size) != 0) {
        kprint_str("[DRV] invalid: ");
        kprint_str(name);
        kprint_str("\r\n");
        return;
    }

    const uint8_t *base = (const uint8_t *)data;
    const uint32_t *hdr32 = (const uint32_t *)base;

    uint16_t num_sections = (uint16_t)hdr32[3];
    uint32_t entry_rva    = hdr32[24];
    uint32_t sec_tbl_off  = hdr32[12];
    uint32_t reloc_off    = hdr32[22];
    uint32_t reloc_size   = hdr32[23];

    uint32_t max_rva = 0;
    for (uint16_t i = 0; i < num_sections; i++) {
        const uint8_t *secent = base + sec_tbl_off + i * 64;
        uint32_t va    = *(const uint32_t *)(secent + 12);
        uint32_t vsz   = *(const uint32_t *)(secent + 8);
        uint32_t end   = va + vsz;
        if (end > max_rva) max_rva = end;
    }
    if (max_rva == 0) max_rva = 0x1000;

    uint32_t alloc_size = max_rva + 0x1000;
    void *image = kpool_zalloc(alloc_size);
    if (!image) {
        kprint_str("[DRV] alloc fail: ");
        kprint_str(name);
        kprint_str("\r\n");
        return;
    }

    for (uint16_t i = 0; i < num_sections; i++) {
        const uint8_t *secent = base + sec_tbl_off + i * 64;
        uint32_t va      = *(const uint32_t *)(secent + 12);
        uint32_t rawsz   = *(const uint32_t *)(secent + 16);
        uint32_t rawoff  = *(const uint32_t *)(secent + 20);
        uint32_t vsz     = *(const uint32_t *)(secent + 8);
        if (rawoff + rawsz <= size && va + vsz <= alloc_size) {
            uint8_t *dst = (uint8_t *)image + va;
            const uint8_t *src = base + rawoff;
            for (uint32_t j = 0; j < rawsz; j++)
                dst[j] = src[j];
        }
    }

    if (reloc_off && reloc_size) {
        uint32_t delta = (uint32_t)((uint64_t)image);
        const uint8_t *rdata = base + reloc_off;
        uint32_t rcount = reloc_size / 8;
        for (uint32_t i = 0; i < rcount; i++) {
            uint32_t rva  = *(const uint32_t *)(rdata + i * 8);
            uint16_t rtype = *(const uint16_t *)(rdata + i * 8 + 4);
            if (rtype == 0 || rva + 4 <= alloc_size) {
                uint32_t *fixup = (uint32_t *)((uint8_t *)image + rva);
                *fixup += delta;
            }
        }
    }

    drv_entry_fn entry = NULL;
    if (entry_rva && entry_rva < alloc_size) {
        entry = (drv_entry_fn)((uint8_t *)image + entry_rva);
    }

    loaded_drv_t *drv = &g_loaded_drivers[g_loaded_driver_count];
    nbdrv_strncpy(drv->name, name, MAX_DRIVER_NAME);
    drv->base  = image;
    drv->size  = size;
    drv->entry = entry;
    drv->loaded = 1;
    drv->started = 0;
    g_loaded_driver_count++;

    kprint_str("[DRV] loaded: ");
    kprint_str(name);
    kprint_str(" base=");
    kprint_hex64((uint64_t)image);
    kprint_str("\r\n");
}

void drv_load_from_blobs(drv_blob_t *blobs, uint32_t count)
{
    kprint_str("[DRV] loading ");
    kprint_uint64(count);
    kprint_str(" boot drivers\r\n");

    for (uint32_t i = 0; i < count; i++) {
        if (blobs[i].address && blobs[i].size > 0) {
            drv_load_from_memory(
                blobs[i].name,
                (void *)(uintptr_t)blobs[i].address,
                (uint32_t)blobs[i].size
            );
        }
    }
}
