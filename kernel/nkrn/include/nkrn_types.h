#ifndef NEBULON_NKRN_TYPES_H
#define NEBULON_NKRN_TYPES_H

/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * Core Type Definitions
 *
 * File:
 * nkrn_types.h
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>

/*
 * ------------------------------------------------------------
 * Format Constants
 * ------------------------------------------------------------
 */

#define NKRN_MAGIC             0x304E4B52      /* "NKR0" */

#define NKRN_VERSION_MAJOR     1
#define NKRN_VERSION_MINOR     0

#define NKRN_MAX_SECTIONS      64
#define NKRN_MAX_RELOCATIONS   65535

#define NKRN_NAME_LENGTH       64

/*
 * ------------------------------------------------------------
 * UUID
 * ------------------------------------------------------------
 */

typedef struct
{
    uint8_t data[16];

} NKRN_UUID;


/*
 * ------------------------------------------------------------
 * CPU Architecture
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_ARCH_UNKNOWN = 0,

    NKRN_ARCH_X86_64  = 1

} NKRN_ARCHITECTURE;


/*
 * ------------------------------------------------------------
 * Module Type
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_MODULE_KERNEL = 1,

    NKRN_MODULE_DRIVER,

    NKRN_MODULE_BOOT,

    NKRN_MODULE_LIBRARY

} NKRN_MODULE_TYPE;


/*
 * ------------------------------------------------------------
 * Section Types
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_SECTION_NULL = 0,

    NKRN_SECTION_TEXT,

    NKRN_SECTION_RODATA,

    NKRN_SECTION_DATA,

    NKRN_SECTION_BSS,

    NKRN_SECTION_RELOCATION,

    NKRN_SECTION_IMPORT,

    NKRN_SECTION_EXPORT,

    NKRN_SECTION_METADATA,

    NKRN_SECTION_SIGNATURE

} NKRN_SECTION_TYPE;


/*
 * ------------------------------------------------------------
 * Relocation Types
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_RELOC_NONE = 0,

    NKRN_RELOC_ABSOLUTE64,

    NKRN_RELOC_RELATIVE64,

    NKRN_RELOC_RELATIVE32,

    NKRN_RELOC_POINTER

} NKRN_RELOCATION_TYPE;


/*
 * ------------------------------------------------------------
 * Section Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_SECTION_READ      = 0x00000001,

    NKRN_SECTION_WRITE     = 0x00000002,

    NKRN_SECTION_EXECUTE   = 0x00000004,

    NKRN_SECTION_ALLOCATE  = 0x00000008,

    NKRN_SECTION_DISCARD   = 0x00000010

} NKRN_SECTION_FLAGS;


/*
 * ------------------------------------------------------------
 * Module Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_FLAG_RELOCATABLE      = 0x00000001,

    NKRN_FLAG_SIGNED           = 0x00000002,

    NKRN_FLAG_DEBUG            = 0x00000004,

    NKRN_FLAG_COMPRESSED       = 0x00000008,

    NKRN_FLAG_STRIPPED         = 0x00000010

} NKRN_MODULE_FLAGS;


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

} NKRN_RELOCATION;


/*
 * ------------------------------------------------------------
 * Section Descriptor
 * ------------------------------------------------------------
 */

typedef struct
{

    char name[NKRN_NAME_LENGTH];

    uint32_t type;

    uint32_t flags;

    uint64_t file_offset;

    uint64_t virtual_address;

    uint64_t file_size;

    uint64_t memory_size;

    uint64_t alignment;

} NKRN_SECTION;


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

    NKRN_UUID module_id;

    uint8_t reserved[64];

} NKRN_HEADER;

#endif
