/*
 * ============================================================
 * NRM (Nebulon Relocatable Module) Format - Type Definitions
 *
 * NRM is the relocatable module format for Nebulon OS.
 * Analogy: NKRN is to EXE as NRM is to DLL.
 *
 * NRM modules are position-independent shared libraries that
 * export symbols and import symbols from other modules. They
 * can be loaded at any address and relocated.
 *
 * Specification: NRM v1.0
 * ============================================================
 */

#ifndef NRM_TYPES_H
#define NRM_TYPES_H

#include <stdint.h>
#include <stddef.h>

/*
 * Magic number: "NRM0" in little-endian
 */
#define NRM_MAGIC                       0x304D524E

/*
 * Format version
 */
#define NRM_VERSION_MAJOR               1
#define NRM_VERSION_MINOR               0

/*
 * Limits
 */
#define NRM_MAX_SECTIONS                64
#define NRM_MAX_RELOCATIONS             65535
#define NRM_MAX_EXPORTS                 65535
#define NRM_MAX_IMPORTS                 65535
#define NRM_MAX_DEPENDENCIES            32
#define NRM_NAME_LENGTH                 64
#define NRM_UUID_LENGTH                 16

/*
 * Architecture identifiers
 */
typedef enum {
    NRM_ARCH_UNKNOWN    = 0,
    NRM_ARCH_X86_64     = 1,
    NRM_ARCH_AARCH64    = 2,
    NRM_ARCH_RISCV64    = 3
} NRM_ARCHITECTURE;

/*
 * Module type identifiers
 *
 * NRM_MODULE_LIBRARY   - General-purpose shared library (primary use case)
 * NRM_MODULE_DRIVER    - Device driver module (loaded on demand)
 * NRM_MODULE_SERVICE   - System service (always resident)
 * NRM_MODULE_PLUGIN    - Plugin module (loaded at runtime)
 */
typedef enum {
    NRM_MODULE_LIBRARY      = 1,
    NRM_MODULE_DRIVER       = 2,
    NRM_MODULE_SERVICE      = 3,
    NRM_MODULE_PLUGIN       = 4
} NRM_MODULE_TYPE;

/*
 * Section type identifiers
 */
typedef enum {
    NRM_SECTION_NULL           = 0,
    NRM_SECTION_TEXT           = 1,
    NRM_SECTION_RODATA        = 2,
    NRM_SECTION_DATA           = 3,
    NRM_SECTION_BSS            = 4,
    NRM_SECTION_RELOCATION     = 5,
    NRM_SECTION_IMPORT         = 6,
    NRM_SECTION_EXPORT         = 7,
    NRM_SECTION_METADATA       = 8,
    NRM_SECTION_SIGNATURE      = 9,
    NRM_SECTION_TLS            = 10,
    NRM_SECTION_CONSTRUCTOR    = 11,
    NRM_SECTION_DESTRUCTOR     = 12
} NRM_SECTION_TYPE;

/*
 * Section flags (bitmask)
 */
typedef enum {
    NRM_SECTION_READ       = 0x01,
    NRM_SECTION_WRITE      = 0x02,
    NRM_SECTION_EXECUTE    = 0x04,
    NRM_SECTION_ALLOCATE   = 0x08,
    NRM_SECTION_DISCARD    = 0x10,
    NRM_SECTION_SHARED     = 0x20,
    NRM_SECTION_TLS_FLAG   = 0x40
} NRM_SECTION_FLAGS;

/*
 * Module flags (bitmask)
 */
typedef enum {
    NRM_FLAG_RELOCATABLE   = 0x01,
    NRM_FLAG_SIGNED        = 0x02,
    NRM_FLAG_DEBUG         = 0x04,
    NRM_FLAG_COMPRESSED    = 0x08,
    NRM_FLAG_STRIPPED      = 0x10,
    NRM_FLAG_PINNED        = 0x20   /* Cannot be unloaded */
} NRM_MODULE_FLAGS;

/*
 * Relocation type identifiers
 */
typedef enum {
    NRM_RELOC_NONE            = 0,
    NRM_RELOC_ABSOLUTE64      = 1,
    NRM_RELOC_RELATIVE64      = 2,
    NRM_RELOC_RELATIVE32      = 3,
    NRM_RELOC_POINTER         = 4,
    NRM_RELOC_GOT_ENTRY       = 5,
    NRM_RELOC_PLT_ENTRY       = 6,
    NRM_RELOC_COPY            = 7
} NRM_RELOCATION_TYPE;

/*
 * UUID structure (128-bit module identifier)
 */
typedef struct {
    uint8_t data[NRM_UUID_LENGTH];
} NRM_UUID;

/*
 * Relocation entry (24 bytes)
 *
 * Describes a single address patch to apply when loading
 * the module at a non-preferred base address.
 */
typedef struct {
    uint64_t    offset;         /* Offset within the image to patch */
    uint64_t    addend;         /* Addend value for the relocation */
    uint32_t    type;           /* NRM_RELOCATION_TYPE */
    uint32_t    section;        /* Target section index */
} NRM_RELOCATION;

/*
 * Section descriptor (120 bytes)
 *
 * Describes one section of the module: its type, permissions,
 * file layout, and memory layout.
 */
typedef struct {
    char        name[NRM_NAME_LENGTH];  /* Section name */
    uint32_t    type;                    /* NRM_SECTION_TYPE */
    uint32_t    flags;                   /* NRM_SECTION_FLAGS bitmask */
    uint64_t    file_offset;             /* Offset within the NRM file */
    uint64_t    virtual_address;         /* Virtual address (relative to base) */
    uint64_t    file_size;               /* Size on disk */
    uint64_t    memory_size;             /* Size in memory (>= file_size for BSS) */
    uint64_t    alignment;               /* Alignment requirement */
} NRM_SECTION;

#endif /* NRM_TYPES_H */
