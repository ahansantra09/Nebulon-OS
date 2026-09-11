#ifndef NEBULON_NKRN_FORMAT_H
#define NEBULON_NKRN_FORMAT_H

/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * Binary File Format
 *
 * File:
 * nkrn_format.h
 *
 * Defines the serialized (.nkrn) layout.
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

#include "nkrn_types.h"

/*
 * ------------------------------------------------------------
 * Binary Layout
 * ------------------------------------------------------------
 *
 * +---------------------------+
 * | NKRN_HEADER               |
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

#define NKRN_FILE_ALIGNMENT          4096
#define NKRN_SECTION_ALIGNMENT       4096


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

} NKRN_METADATA;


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

} NKRN_IMPORT;


/*
 * ------------------------------------------------------------
 * Export Descriptor
 * ------------------------------------------------------------
 */

typedef struct
{

    char symbol[64];

    uint64_t address;

} NKRN_EXPORT;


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

} NKRN_SIGNATURE;


/*
 * ------------------------------------------------------------
 * Checksum
 * ------------------------------------------------------------
 */

typedef struct
{

    uint64_t crc64;

} NKRN_CHECKSUM;


/*
 * ------------------------------------------------------------
 * Loader Flags
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_LOAD_NORMAL       = 0x00000001,

    NKRN_LOAD_VERIFY       = 0x00000002,

    NKRN_LOAD_RELOCATE     = 0x00000004,

    NKRN_LOAD_ZERO_BSS     = 0x00000008,

    NKRN_LOAD_DEBUG        = 0x00000010

} NKRN_LOAD_FLAGS;


/*
 * ------------------------------------------------------------
 * Signature Algorithms
 * ------------------------------------------------------------
 */

typedef enum
{

    NKRN_SIGNATURE_NONE = 0,

    NKRN_SIGNATURE_SHA256,

    NKRN_SIGNATURE_SHA512,

    NKRN_SIGNATURE_ED25519,

    NKRN_SIGNATURE_RSA4096

} NKRN_SIGNATURE_ALGORITHM;

#endif
