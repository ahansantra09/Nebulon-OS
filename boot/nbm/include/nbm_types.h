#ifndef NEBULON_NBM_TYPES_H
#define NEBULON_NBM_TYPES_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Core Type Definitions
 *
 * File:
 * nbm_types.h
 *
 * Specification:
 * NBM v2.3.1.2
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>

/*
 * ------------------------------------------------------------
 * Format Constants
 * ------------------------------------------------------------
 */

#define NBM_MAGIC              0x304D424E      /* "NBM0" */

/*
 * On-disk format version.
 *
 * NBM is the Nebulon *Boot* Module format: every .nbm is an image
 * that nebuloader (the bootloader) loads and runs before the kernel
 * exists.  It is never a kernel image -- the kernel is nbkrnl.nkrn,
 * produced by mknkrn, and lives outside this format entirely.
 */
#define NBM_VERSION_MAJOR      2
#define NBM_VERSION_MINOR      3

#define NBM_MAX_SECTIONS       64
#define NBM_MAX_RELOCATIONS    65535

#define NBM_NAME_LENGTH        64

/*
 * ------------------------------------------------------------
 * On-Disk Struct Packing
 * ------------------------------------------------------------
 *
 * All NBM structures are serialized verbatim to disk, so they
 * must be packed (no compiler-inserted padding). This guarantees
 * the exact offsets documented in boot/nbm/spec.md Part 1 regardless of
 * the compiler's default alignment rules.
 */

#pragma pack(push, 1)

/*
 * ------------------------------------------------------------
 * UUID
 * ------------------------------------------------------------
 */

typedef struct
{
    uint8_t data[16];

} NBM_UUID;


/*
 * ------------------------------------------------------------
 * CPU Architecture
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_ARCH_UNKNOWN = 0,

    NBM_ARCH_X86_64  = 1

} NBM_ARCHITECTURE;


/*
 * ------------------------------------------------------------
 * Module Type
 * ------------------------------------------------------------
 */

/*
 * Module classification, stamped by mknbm --module-type.
 *
 * These describe what a boot module DOES for the bootloader, not
 * what it runs on top of.  There is no "kernel" value: the kernel
 * is a separate format (nbkrnl.nkrn) and is never an NBM.
 */
typedef enum
{

    NBM_MODULE_BOOT = 1,

    NBM_MODULE_DRIVER,

    NBM_MODULE_LIBRARY

} NBM_MODULE_TYPE;


/*
 * ------------------------------------------------------------
 * Section Types
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_SECTION_NULL = 0,

    NBM_SECTION_TEXT,

    NBM_SECTION_RODATA,

    NBM_SECTION_DATA,

    NBM_SECTION_BSS,

    NBM_SECTION_RELOCATION,

    NBM_SECTION_IMPORT,

    NBM_SECTION_EXPORT,

    NBM_SECTION_METADATA,

    NBM_SECTION_SIGNATURE

} NBM_SECTION_TYPE;


/*
 * ------------------------------------------------------------
 * Relocation Types
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_RELOC_NONE = 0,

    NBM_RELOC_ABSOLUTE64,

    NBM_RELOC_RELATIVE64,

    NBM_RELOC_RELATIVE32,

    NBM_RELOC_POINTER

} NBM_RELOCATION_TYPE;


/*
 * ------------------------------------------------------------
 * Section Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_SECTION_READ      = 0x00000001,

    NBM_SECTION_WRITE     = 0x00000002,

    NBM_SECTION_EXECUTE   = 0x00000004,

    NBM_SECTION_ALLOCATE  = 0x00000008,

    NBM_SECTION_DISCARD   = 0x00000010

} NBM_SECTION_FLAGS;


/*
 * ------------------------------------------------------------
 * Module Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_FLAG_RELOCATABLE      = 0x00000001,

    NBM_FLAG_SIGNED           = 0x00000002,

    NBM_FLAG_DEBUG            = 0x00000004,

    NBM_FLAG_COMPRESSED       = 0x00000008,

    NBM_FLAG_STRIPPED         = 0x00000010

} NBM_MODULE_FLAGS;


/*
 * ------------------------------------------------------------
 * Relocation Entry
 * ------------------------------------------------------------
 */

typedef struct
{

    uint64_t offset;

    uint64_t addend;

    uint32_t type;

    uint32_t section;

} NBM_RELOCATION;


/*
 * ------------------------------------------------------------
 * Section Descriptor
 * ------------------------------------------------------------
 */

typedef struct
{

    char name[NBM_NAME_LENGTH];

    uint32_t type;

    uint32_t flags;

    uint64_t file_offset;

    uint64_t virtual_address;

    uint64_t file_size;

    uint64_t memory_size;

    uint64_t alignment;

} NBM_SECTION;


/*
 * ------------------------------------------------------------
 * Module Header
 * ------------------------------------------------------------
 */

typedef struct
{

    uint32_t magic;

    uint16_t version_major;

    uint16_t version_minor;

    uint16_t architecture;

    uint16_t module_type;

    uint32_t flags;

    uint64_t image_size;

    uint64_t entry_point;

    uint64_t preferred_base;

    uint32_t section_count;

    uint32_t relocation_count;

    uint64_t section_table_offset;

    uint64_t relocation_table_offset;

	uint64_t import_table_offset;
	
	uint64_t export_table_offset;
	
	uint32_t import_count;

	uint32_t export_count;

    uint64_t checksum;

    NBM_UUID module_id;

    uint8_t reserved[64];    /* 0x70 */

    uint8_t reserved2[64];   /* 0xB0 */

    uint8_t reserved3[16];   /* 0xF0 */

} NBM_HEADER;

#pragma pack(pop)


/*
 * ------------------------------------------------------------
 * Compile-Time Layout Guards
 * ------------------------------------------------------------
 *
 * The on-disk format must match boot/nbm/spec.md Part 1 exactly.
 * These fire at compile time if a field is added/removed and
 * silently shifts an offset.
 *
 * NBM_HEADER            256 B  (§3.2)
 * NBM_SECTION           112 B  (§3.3 — offsets 0x00..0x68+8)
 * NBM_RELOCATION         24 B  (§3.4)
 * NBM_IMPORT            144 B  (§3.5)
 * NBM_EXPORT             72 B  (§3.6)
 * NBM_METADATA          512 B  (§3.11)
 * NBM_SIGNATURE         520 B  (§3.12)
 */

#define NBM_STATIC_ASSERT(cond, name) \
    typedef char nbm_static_assert_##name[(cond) ? 1 : -1]

NBM_STATIC_ASSERT(sizeof(NBM_HEADER)    == 256, header_size);
NBM_STATIC_ASSERT(sizeof(NBM_SECTION)   == 112, section_size);
NBM_STATIC_ASSERT(sizeof(NBM_RELOCATION)== 24,  relocation_size);
/* NBM_IMPORT / NBM_EXPORT / NBM_METADATA / NBM_SIGNATURE are
 * asserted in nbm_format.h, where those types are defined. */

#endif
