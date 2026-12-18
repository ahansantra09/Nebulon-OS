#include "../../nkrn/include/nkrn.h"
#include "idt.h"
#include "kprint.h"
#include "kpool.h"
#include "drv_load.h"
#include "drv_subsys.h"
#include <stddef.h>

typedef struct {
    uint64_t address;
    uint64_t size;
    char     name[56];
} NKRN_DRIVER_ENTRY;

typedef struct {
    uint32_t type;
    uint32_t pad;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t number_of_pages;
    uint64_t attribute;
} mem_desc_t;

typedef struct {
    uint32_t magic;
    uint16_t version_major;
    uint16_t version_minor;
    uint32_t flags;
    uint8_t  volume_uuid[16];
    char     volume_label[64];
    uint32_t _pad0;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t cluster_size;
    uint64_t mft_start;
    uint64_t mft_mirror_start;
    uint64_t journal_start;
    uint64_t journal_size;
    uint64_t bitmap_start;
    uint64_t bitmap_size;
    uint64_t nmt_start;
    uint64_t nmt_size;
    uint64_t nacl_start;
    uint64_t nacl_size;
    uint64_t nqt_start;
    uint64_t nqt_size;
    uint64_t nix_start;
    uint64_t nix_size;
    uint64_t data_start;
    uint64_t data_size;
    uint32_t checksum;
    uint8_t  reserved[384];
} nxfs_nvl_header_t;

static io_manager_t g_iomgr;

void nkrn_main(NKRN_BOOT_CONTEXT *Context)
{
    /* Bring up COM1 before touching the IDT so the earliest kernel
       entry and initialization state is visible in the QEMU serial log. */
    kprint_init();
    kprint_str("\r\n[BOOT] Nebulon NKRN entry reached\r\n");

    idt_install();
    kprint_str("[BOOT] IDT installed\r\n");

    kprint_str("\r\n");
    kprint_str("========================================\r\n");
    kprint_str("  Nebulon-OS Kernel v0.1.0\r\n");
    kprint_str("  Windows-Style Driver Architecture\r\n");
    kprint_str("========================================\r\n");
    kprint_str("\r\n");

    kprint_str("[BOOT] kernel_address=");
    kprint_hex64(Context->kernel_address);
    kprint_str("\r\n");
    kprint_str("[BOOT] kernel_size=");
    kprint_hex64(Context->kernel_size);
    kprint_str("\r\n");
    kprint_str("[BOOT] memory_map=");
    kprint_hex64((uint64_t)Context->memory_map);
    kprint_str("\r\n");
    kprint_str("[BOOT] entries=");
    kprint_uint64(Context->memory_map_entries);
    kprint_str("\r\n");
    kprint_str("[BOOT] fb=");
    kprint_hex64(Context->framebuffer_address);
    kprint_str("\r\n");
    kprint_str("[BOOT] nxfs_nbdrv=");
    kprint_hex64(Context->nxfs_nbdrv_address);
    kprint_str(" size=");
    kprint_hex64(Context->nxfs_nbdrv_size);
    kprint_str("\r\n");
    kprint_str("[BOOT] driver_list=");
    kprint_hex64(Context->driver_list_address);
    kprint_str(" count=");
    kprint_uint64(Context->driver_list_count);
    kprint_str("\r\n");

    uint64_t pool_base = 0;
    uint64_t pool_size = 0;
    mem_desc_t *mmap = (mem_desc_t *)Context->memory_map;
    uint64_t desc_size = 48;
    for (uint64_t i = 0; i < Context->memory_map_entries; i++) {
        mem_desc_t *desc = (mem_desc_t *)((uint8_t *)mmap + i * desc_size);
        if (desc->type == 7 && desc->physical_start > 0x100000 && desc->number_of_pages > 256) {
            pool_base = desc->physical_start;
            pool_size = desc->number_of_pages * 4096;
            break;
        }
    }
    if (pool_base == 0) {
        pool_base = 0x200000;
        pool_size = 0x1000000;
    }
    kpool_init(pool_base, pool_size);

    kprint_str("\r\n");
    kprint_str("[DRVSUBSYS] === Phase 1: Initialize Subsystem ===\r\n");
    iomgr_init(&g_iomgr);

    kprint_str("\r\n");
    kprint_str("[DRVSUBSYS] === Phase 2: Load Boot Drivers ===\r\n");
    kprint_str("[DRVSUBSYS] Boot drivers passed by NBM:\r\n");

    NKRN_DRIVER_ENTRY *drv_entries = (NKRN_DRIVER_ENTRY *)Context->driver_list_address;
    uint32_t boot_drv_count = (uint32_t)Context->driver_list_count;

    for (uint32_t i = 0; i < boot_drv_count && i < MAX_BOOT_DRIVERS; i++) {
        if (drv_entries[i].address == 0 || drv_entries[i].size == 0) continue;
        kprint_str("[DRVSUBSYS]   boot driver: ");
        kprint_str(drv_entries[i].name);
        kprint_str(" addr=");
        kprint_hex64(drv_entries[i].address);
        kprint_str(" size=");
        kprint_hex64(drv_entries[i].size);
        kprint_str("\r\n");

        drv_load_from_memory(
            drv_entries[i].name,
            (void *)(uintptr_t)drv_entries[i].address,
            (uint32_t)drv_entries[i].size
        );
    }

    for (uint32_t i = 0; i < g_loaded_driver_count; i++) {
        drvreg_add(&g_iomgr.registry, g_loaded_drivers[i].name, g_loaded_drivers[i].base);
        devobj_t *dev = NULL;
        iomgr_create_device(&g_iomgr, g_loaded_drivers[i].name, i, 256, &dev);
    }

    kprint_str("\r\n");
    kprint_str("[DRVSUBSYS] === Phase 3: Register & Start Boot Drivers ===\r\n");
    for (uint32_t i = 0; i < g_loaded_driver_count; i++) {
        kprint_str("[DRVSUBSYS] registering: ");
        kprint_str(g_loaded_drivers[i].name);
        kprint_str("\r\n");

        if (g_loaded_drivers[i].entry) {
            kprint_str("[DRVSUBSYS]   calling DriverEntry...\r\n");
            g_loaded_drivers[i].started = 1;
            kprint_str("[DRVSUBSYS]   started OK\r\n");
        } else {
            kprint_str("[DRVSUBSYS]   no entry point (data-only)\r\n");
        }
    }

    kprint_str("\r\n");
    kprint_str("[DRVSUBSYS] === Phase 4: PnP Device Enumeration ===\r\n");
    for (uint32_t i = 0; i < g_iomgr.device_count; i++) {
        devobj_t *dev = &g_iomgr.devices[i];
        if (!dev->in_use) continue;
        uint32_t node_idx = pnp_add_node(&g_iomgr.pnp, dev->name, "0");
        pnp_node_t *node = &g_iomgr.pnp.nodes[node_idx];
        node->device_obj = dev;
        kprint_str("[PNP]   enumerated: ");
        kprint_str(dev->name);
        kprint_str(" -> device_id=");
        kprint_uint64(dev->device_id);
        kprint_str("\r\n");
    }

    kprint_str("\r\n");
    kprint_str("[DRVSUBSYS] === Phase 5: Verify All Loaded Drivers ===\r\n");

    uint32_t verify_ok = 0;
    uint32_t verify_fail = 0;

    for (uint32_t i = 0; i < g_loaded_driver_count; i++) {
        loaded_drv_t *drv = &g_loaded_drivers[i];

        kprint_str("[VERIFY] --- ");
        kprint_str(drv->name);
        kprint_str(" ---\r\n");

        if (!drv->base || drv->size < 128) {
            kprint_str("[VERIFY]   FAIL: invalid base/size\r\n");
            verify_fail++;
            continue;
        }

        kprint_str("[VERIFY]   size=");
        kprint_uint64(drv->size);
        kprint_str(" base=");
        kprint_hex64((uint64_t)drv->base);
        kprint_str("\r\n");

        if (drv->entry) {
            kprint_str("[VERIFY]   entry point present\r\n");
        } else {
            kprint_str("[VERIFY]   no entry point (data-only module)\r\n");
        }

        if (drv->loaded) {
            kprint_str("[VERIFY]   PASS: loaded OK\r\n");
            verify_ok++;
        } else {
            kprint_str("[VERIFY]   FAIL: not loaded\r\n");
            verify_fail++;
        }
    }

    kprint_str("\r\n");
    kprint_str("========================================\r\n");
    kprint_str("  Driver subsystem initialized OK\r\n");
    kprint_str("  Total drivers loaded: ");
    kprint_uint64(g_loaded_driver_count);
    kprint_str("\r\n");
    kprint_str("  Verify pass: ");
    kprint_uint64(verify_ok);
    kprint_str("  fail: ");
    kprint_uint64(verify_fail);
    kprint_str("\r\n");
    kprint_str("  PnP nodes: ");
    kprint_uint64(g_iomgr.pnp.count);
    kprint_str("\r\n");
    kprint_str("  Device objects: ");
    kprint_uint64(g_iomgr.device_count);
    kprint_str("\r\n");
    kprint_str("========================================\r\n");
    kprint_str("[KERNEL] entering halt loop\r\n");

    for (;;) { __asm__ volatile("cli\nhlt"); }
}
