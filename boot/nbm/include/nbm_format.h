#ifndef NEBULON_NBM_FORMAT_H
#define NEBULON_NBM_FORMAT_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Binary File Format
 *
 * File:
 * nbm_format.h
 *
 * Defines the serialized (.nbm) layout.
 *
 * Specification:
 * NBM v1.0
 * ============================================================
 */

#include "nbm_types.h"

/*
 * ------------------------------------------------------------
 * Binary Layout
 * ------------------------------------------------------------
 *
 * +---------------------------+
 * | NBM_HEADER                |
 * +---------------------------+
 * | Section Table             |
 * +---------------------------+
 * | Relocation Table          |
 * +---------------------------+
 * | Import Table (optional)   |
 * +---------------------------+
 * | Export Table (optional)   |
 * +---------------------------+
 * | Metadata (optional)       |
 * +---------------------------+
 * | Signature (optional)      |
 * +---------------------------+
 * | Section Data              |
 * +---------------------------+
 *
 */


/*
 * ------------------------------------------------------------
 * File Alignment
 * ------------------------------------------------------------
 */

#define NBM_FILE_ALIGNMENT          4096
#define NBM_SECTION_ALIGNMENT       4096


/*
 * ------------------------------------------------------------
 * Metadata
 * ------------------------------------------------------------
 */

typedef struct
{

    char module_name[64];

    char module_version[32];

    char compiler[64];

    char build_date[32];

    char build_time[32];

    char target_os[32];

    uint8_t reserved[256];

} NBM_METADATA;


/*
 * ------------------------------------------------------------
 * Import Descriptor
 * ------------------------------------------------------------
 */

typedef struct
{

    char library[64];

    char symbol[64];

    uint64_t patch_offset;

    void *address;

} NBM_IMPORT;


/*
 * ------------------------------------------------------------
 * Export Descriptor
 * ------------------------------------------------------------
 */

typedef struct
{

    char symbol[64];

    uint64_t address;

} NBM_EXPORT;


/*
 * ------------------------------------------------------------
 * Signature Block
 * ------------------------------------------------------------
 */

typedef struct
{

    uint32_t algorithm;

    uint32_t signature_size;

    uint8_t signature[512];

} NBM_SIGNATURE;


/*
 * ------------------------------------------------------------
 * Checksum
 * ------------------------------------------------------------
 */

typedef struct
{

    uint64_t crc64;

} NBM_CHECKSUM;


/*
 * ------------------------------------------------------------
 * Loader Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_LOAD_NORMAL       = 0x00000001,

    NBM_LOAD_VERIFY       = 0x00000002,

    NBM_LOAD_RELOCATE     = 0x00000004,

    NBM_LOAD_ZERO_BSS     = 0x00000008,

    NBM_LOAD_DEBUG        = 0x00000010

} NBM_LOAD_FLAGS;


/*
 * ------------------------------------------------------------
 * Signature Algorithms
 * ------------------------------------------------------------
 */

typedef enum
{

    NBM_SIGNATURE_NONE = 0,

    NBM_SIGNATURE_SHA256,

    NBM_SIGNATURE_SHA512,

    NBM_SIGNATURE_ED25519,

    NBM_SIGNATURE_RSA4096

} NBM_SIGNATURE_ALGORITHM;

#endif
