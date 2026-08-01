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
     * Reserved for future use.
     */
    uint8_t reserved[256];

} NKRN_BOOT_CONTEXT;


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
