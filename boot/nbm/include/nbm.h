#ifndef NEBULON_NBM_H
#define NEBULON_NBM_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Public API
 *
 * File:
 * nbm.h
 *
 * Specification:
 * NBM v2.3.1.2
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>

#include "nbm_error.h"
#include "nbm_types.h"
#include "nbm_format.h"
#include "nbm_context.h"


/*
 * ------------------------------------------------------------
 * NBM Handle
 * ------------------------------------------------------------
 *
 * Represents one loaded NBM image.
 *
 */

typedef struct
{
    /*
     * Base of loaded image.
     */
    void *image;

    /*
     * Size of loaded image.
     */
    size_t image_size;

    /*
     * Parsed header.
     */
    NBM_HEADER *header;

    /*
     * Section table.
     */
    NBM_SECTION *sections;

    /*
     * Relocation table.
     */
    NBM_RELOCATION *relocations;

    /*
     * Import table.
     */
    NBM_IMPORT *imports;

    /*
     * Export table.
     */
    NBM_EXPORT *exports;

    /*
     * Module entry point.
     */
    NBM_ENTRY_POINT entry;

    /*
     * Loader state.
     */
    uint32_t flags;

    /*
     * Trusted Ed25519 public key used to verify the internal
     * NBM_SIGNATURE block (32 bytes).
     *
     * Set by the caller via nbm_set_trusted_key(). If this is NULL
     * while NBM_FLAG_SIGNED is set, nbm_verify_signature() fails
     * closed — an unsigned-trust-anchor image is never loaded.
     */
    const uint8_t *trusted_key;

} NBM_HANDLE;


/*
 * ------------------------------------------------------------
 * Overflow-Safe Range Check
 * ------------------------------------------------------------
 *
 * Returns 1 if the byte range [Offset, Offset + Count*Size) lies
 * entirely within Limit.
 *
 * Written with subtraction rather than addition so that a
 * maliciously large Offset cannot wrap around and pass the test.
 * Every table bound check in the library routes through this.
 */
static inline int
nbm_range_ok(
    uint64_t Offset,
    uint64_t Count,
    uint64_t Size,
    uint64_t Limit
)
{
    if(Size == 0)
    {
        return 0;
    }

    if(Offset > Limit)
    {
        return 0;
    }

    if(Count > (Limit - Offset) / Size)
    {
        return 0;
    }

    return 1;
}


/*
 * Zero-Size-Tolerant Range Check
 * ------------------------------
 *
 * Returns 1 if [Offset, Offset+Size) lies within Limit. Unlike
 * nbm_range_ok(), a Size of 0 is legal — a BSS section has
 * file_size == 0 but a real memory_size.
 */
static inline int
nbm_fits(
    uint64_t Offset,
    uint64_t Size,
    uint64_t Limit
)
{
    if(Offset > Limit)
    {
        return 0;
    }

    if(Size > Limit - Offset)
    {
        return 0;
    }

    return 1;
}


/*
 * ------------------------------------------------------------
 * Loader API
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_open(
    NBM_HANDLE *Handle,
    void *Image,
    size_t Size
);


NBM_ERROR_CODE
nbm_close(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Parser
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_parse(
    NBM_HANDLE *Handle
);


NBM_ERROR_CODE
nbm_validate(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Relocation
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_apply_relocations(
    NBM_HANDLE *Handle,
    uint64_t LoadAddress
);


/*
 * ------------------------------------------------------------
 * Loader
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_load(
    NBM_HANDLE *Handle
);


NBM_ERROR_CODE
nbm_execute(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
);


/*
 * ------------------------------------------------------------
 * Writer
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_write(
    NBM_HANDLE *Handle,
    void *Buffer,
    size_t Size
);


/*
 * ------------------------------------------------------------
 * Checksum
 * ------------------------------------------------------------
 */

/*
 * Verify the strict CRC-64 stored in the header.
 *
 * Always checked — a zero checksum field is an error, never a
 * bypass. Covers the whole signed region with the checksum field
 * itself treated as zero (see nbm_image_checksum).
 */
NBM_ERROR_CODE
nbm_checksum(
    NBM_HANDLE *Handle
);


/*
 * Size of the region covered by the internal checksum and the
 * internal signature: the image minus the external 160-byte
 * NEB_SIG_BLOCK trailer, if one is attached.
 *
 * Returns 0 if Size is too small to hold a header.
 */
uint64_t
nbm_image_region_size(
    const void *Image,
    size_t Size
);


/*
 * Compute the CRC-64 over the canonical form of [0, Region): the
 * header checksum field and the NBM_SIGNATURE.signature[] bytes
 * both contribute as zero. This is the value that must be stored
 * in NBM_HEADER.checksum.
 */
uint64_t
nbm_image_checksum(
    const void *Image,
    uint64_t Region
);


/*
 * File offset of the internal NBM_SIGNATURE block, or 0 if the
 * image has none (or its section table is malformed).
 *
 * Shared by the checksum, the digest and the signing tool so they
 * can never disagree about where the signature lives.
 */
uint64_t
nbm_signature_offset(
    const void *Image,
    uint64_t Region
);


/*
 * Recompute and store the header checksum in place.
 * Returns NBM_ERROR_CHECKSUM if the image is too small.
 */
NBM_ERROR_CODE
nbm_update_checksum(
    void *Image,
    size_t Size
);


/*
 * ------------------------------------------------------------
 * Security
 * ------------------------------------------------------------
 */

/*
 * Install the trusted Ed25519 public key (32 bytes) used to
 * verify the internal NBM_SIGNATURE block.
 *
 * Pass NULL to clear it.
 */
NBM_ERROR_CODE
nbm_set_trusted_key(
    NBM_HANDLE *Handle,
    const uint8_t PublicKey[32]
);


/*
 * Verify the internal NBM_SIGNATURE block.
 *
 * If NBM_FLAG_SIGNED is not set there is no internal signature,
 * so this returns NBM_SUCCESS.
 *
 * If NBM_FLAG_SIGNED is set, a trusted key MUST have been
 * installed with nbm_set_trusted_key() or this fails closed.
 */
NBM_ERROR_CODE
nbm_verify_signature(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Image Signing (host-side tooling)
 * ------------------------------------------------------------
 */

/*
 * Seal an image for transport:
 *
 *   1. recompute and store the strict CRC-64 checksum,
 *   2. set NBM_FLAG_SIGNED,
 *   3. write the Ed25519 internal signature over the SHA-256 of
 *      the signed region (with the signature bytes zeroed).
 *
 * The external NEB_SIG_BLOCK is appended separately, AFTER this
 * call, by the host `nbm-sign` tool — so neither signature depends
 * on the other's bytes.
 *
 * `Seed` is the raw 32-byte RFC 8032 private key seed.
 *
 * Returns NBM_ERROR_SIGNATURE if there is no signature section
 * or the image is too small.
 */
NBM_ERROR_CODE
nbm_sign_image(
    void *Image,
    size_t Size,
    const uint8_t Seed[32]
);


/*
 * Compute the SHA-256 digest that the internal signature covers:
 *
 *     SHA-256( image[0, 0x58)
 *              || 8 zero bytes
 *              || image[0x60, SigOffset+8)
 *              || 512 zero bytes
 *              || image[SigOffset+520, Region) )
 *
 * That is the same canonical form the CRC-64 uses: the checksum
 * field and the signature[] bytes read as zero, while algorithm
 * and signature_size stay covered so the algorithm cannot be
 * swapped after signing.
 *
 * Both nbm_verify_signature() and nbm_sign_image() use this, so
 * they can never disagree about what was signed.
 */
NBM_ERROR_CODE
nbm_signature_digest(
    const void *Image,
    uint64_t Region,
    uint64_t SigOffset,
    uint8_t Digest[32]
);


/*
 * ------------------------------------------------------------
 * Import Resolution
 * ------------------------------------------------------------
 *
 * Resolve imports against a symbol table.
 * The caller provides a lookup function that
 * maps (library, symbol) -> address.
 */

typedef uint64_t (*NBM_RESOLVE_FN)(
    const char *library,
    const char *symbol,
    void *context
);

NBM_ERROR_CODE
nbm_resolve_imports(
    NBM_HANDLE *Handle,
    NBM_RESOLVE_FN resolver,
    void *context
);


/*
 * ------------------------------------------------------------
 * Export Lookup
 * ------------------------------------------------------------
 *
 * Find an exported symbol by name.
 * Returns the symbol address or 0 if not found.
 */

uint64_t
nbm_find_export(
    NBM_HANDLE *Handle,
    const char *symbol
);


/*
 * ------------------------------------------------------------
 * Module Info
 * ------------------------------------------------------------
 *
 * Retrieve module metadata.
 */

typedef struct
{
    char module_name[64];
    char module_version[32];
    char compiler[64];
    char build_date[32];
    char build_time[32];
    char target_os[32];
    uint32_t section_count;
    uint32_t relocation_count;
    uint32_t import_count;
    uint32_t export_count;
    uint64_t entry_point;
    uint64_t preferred_base;
    uint32_t flags;
    uint8_t  module_id[16];

} NBM_MODULE_INFO;

NBM_ERROR_CODE
nbm_get_module_info(
    NBM_HANDLE *Handle,
    NBM_MODULE_INFO *Info
);


/*
 * ------------------------------------------------------------
 * Section Lookup
 * ------------------------------------------------------------
 *
 * Find a section by name.
 * Returns pointer to section or NULL.
 */

NBM_SECTION *
nbm_find_section(
    NBM_HANDLE *Handle,
    const char *name
);

#endif
