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
 * NBM v2.3.1.2
 * ============================================================
 */

#include "nbm_types.h"

/*
 * ------------------------------------------------------------
 * Binary Layout
 * ------------------------------------------------------------
 *
 * Matches boot/nbm/spec.md §1.2. All tables precede the section
 * data so a loader can parse every descriptor without touching
 * the payload region.
 *
 * +---------------------------+
 * | NBM_HEADER                |  256 B
 * +---------------------------+
 * | Section Table             |  N x 112 B
 * +---------------------------+
 * | Relocation Table          |  M x 24 B
 * +---------------------------+
 * | Import Table (optional)   |  I x 144 B
 * +---------------------------+
 * | Export Table (optional)   |  E x 72 B
 * +---------------------------+
 * | Metadata (optional)       |  512 B
 * +---------------------------+
 * | Signature (optional)      |  520 B
 * +---------------------------+
 * | -- alignment 4096 --      |
 * +---------------------------+
 * | Section Data              |
 * +---------------------------+
 * | -- alignment 4096 --      |
 * +---------------------------+
 * | NEB_SIG_BLOCK (optional)  |  160 B, appended by nbm-sign
 * +---------------------------+
 *
 * The Metadata and Signature blocks are each described by a
 * section-table entry of type NBM_SECTION_METADATA /
 * NBM_SECTION_SIGNATURE, whose file_offset points at the block.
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
 * Fixed Structure Sizes (boot/nbm/spec.md Part 1)
 * ------------------------------------------------------------
 */

/* Size of NBM_METADATA block (§3.11). */
#define NBM_METADATA_SIZE           512

/* Size of NBM_SIGNATURE block (§3.12). */
#define NBM_SIGNATURE_SIZE          520

/*
 * Size of the external NEB_SIG_BLOCK appended to the file by the
 * host `nbm-sign` tool (boot/nbm/spec.md §2.2).
 *
 * The internal NBM_SIGNATURE and the CRC-64 checksum both cover
 * the image EXCLUDING this trailer, so they are independent of
 * whether the file has been externally signed. libnbm detects the
 * trailer by checking for the "NEBS" commit marker at the end.
 */
#define NBM_EXTERNAL_SIG_SIZE       160


#pragma pack(push, 1)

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
 *
 * Internal (per-module) Ed25519 signature.
 *
 * This is INDEPENDENT of the external NEB_SIG_BLOCK appended to
 * the file end. The internal signature provides authenticity for
 * the module payload itself; the external block is the boot
 * chain's trust anchor.
 *
 * algorithm = NBM_SIGNATURE_ED25519 (3):
 *   signature[0..63]  = Ed25519 R||S over the signed region
 *   signature[64..511]= zero
 *
 * The signed region is the image EXCLUDING the external trailer,
 * with this signature block's own `signature[]` bytes zeroed
 * (see nbm_signature.c). Signing order matters: the internal
 * signature is computed BEFORE the external block is appended,
 * so neither depends on the other's bytes.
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

#pragma pack(pop)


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

/* Layout guards — see nbm_types.h for the NBM_STATIC_ASSERT macro. */
NBM_STATIC_ASSERT(sizeof(NBM_IMPORT)    == 144, import_size);
NBM_STATIC_ASSERT(sizeof(NBM_EXPORT)    == 72,  export_size);
NBM_STATIC_ASSERT(sizeof(NBM_METADATA) == NBM_METADATA_SIZE,  metadata_size);
NBM_STATIC_ASSERT(sizeof(NBM_SIGNATURE)== NBM_SIGNATURE_SIZE, signature_size);

#endif
