#ifndef NEBULON_NKRN_CONTEXT_H
#define NEBULON_NKRN_CONTEXT_H

/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * Boot Context
 *
 * File:
 * nkrn_context.h
 *
 * Passed to every NKRN module.
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

#include <stdint.h>

#pragma pack(push, 1)

/*
 * ------------------------------------------------------------
 * Boot Context
 * ------------------------------------------------------------
 *
 * This is the only parameter passed to
 * nkrn_main().
 *
 */

typedef struct
{

    /*
     * Memory map provided by firmware.
     */
    void *memory_map;

    /*
     * Number of memory map entries.
     */
    uint64_t memory_map_entries;

    /*
     * Address of the RSDP (ACPI).
     */
    uint64_t rsdp_address;

    /*
     * Address of the framebuffer.
     */
    uint64_t framebuffer_address;

    /*
     * Framebuffer width.
     */
    uint32_t framebuffer_width;

    /*
     * Framebuffer height.
     */
    uint32_t framebuffer_height;

    /*
     * Framebuffer pixels per scan line.
     */
    uint32_t framebuffer_pitch;

    /*
     * Framebuffer pixel format.
     */
    uint32_t framebuffer_format;

    /*
     * Address of the kernel binary in memory.
     */
    uint64_t kernel_address;

    /*
     * Size of the kernel binary.
     */
    uint64_t kernel_size;

    /*
     * Address of the Initial RAM Disk.
     */
    uint64_t initrd_address;

    /*
     * Size of the Initial RAM Disk.
     */
    uint64_t initrd_size;

    /*
     * Boot drive number.
     */
    uint32_t boot_drive;

    /*
     * Physical address of loaded nxfs.nbdrv buffer.
     * Set by NBM, consumed by kernel to initialize the
     * NXFS filesystem driver before any file I/O.
     */
    uint64_t nxfs_nbdrv_address;

    /*
     * Size of the nxfs.nbdrv buffer in bytes.
     */
    uint64_t nxfs_nbdrv_size;

    /*
     * Physical address of driver list (array of NKRN_DRIVER_ENTRY).
     * Set by NBM.
     */
    uint64_t driver_list_address;

    /*
     * Number of entries in the driver list.
     */
    uint64_t driver_list_count;

    /*
     * Reserved for future use.
     */
    uint8_t reserved[224];

} NKRN_BOOT_CONTEXT;

#pragma pack(pop)


/*
 * ------------------------------------------------------------
 * NKRN Entry Point
 * ------------------------------------------------------------
 *
 * Every executable NKRN exports exactly one
 * entry point with this prototype.
 *
 */

typedef
void
(*NKRN_ENTRY_POINT)
(
    NKRN_BOOT_CONTEXT *Context
);

#endif
