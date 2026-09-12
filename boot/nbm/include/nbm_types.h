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
 * NBM v1.0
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

#define NBM_VERSION_MAJOR      1
#define NBM_VERSION_MINOR      1

#define NBM_MAX_SECTIONS       64
#define NBM_MAX_RELOCATIONS    65535

#define NBM_NAME_LENGTH        64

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

typedef enum
{

    NBM_MODULE_KERNEL = 1,

    NBM_MODULE_DRIVER,

    NBM_MODULE_BOOT,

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

    uint8_t reserved[64];

} NBM_HEADER;

#endif
