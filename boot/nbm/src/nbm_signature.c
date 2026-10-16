/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_signature.c
 *
 * Purpose:
 * Verify the internal NBM_SIGNATURE block of an NBM image.
 *
 * What this checks
 * ----------------
 * NBM_FLAG_SIGNED declares that the module carries an internal
 * Ed25519 signature over its own payload. This file:
 *
 *   1. locates the NBM_SECTION_SIGNATURE block via the shared
 *      nbm_signature_offset() helper (bounds-checked against the
 *      signed region),
 *   2. digests the canonical form of the region — checksum field
 *      and signature bytes read as zero — matching exactly what
 *      nbm_sign_image() signed,
 *   3. verifies the Ed25519 signature against a trusted public
 *      key installed by the caller.
 *
 * The trusted key is supplied by the embedder via
 * nbm_set_trusted_key(). If NBM_FLAG_SIGNED is set and no key has
 * been installed, verification FAILS CLOSED — an image that
 * claims to be signed must be checkable.
 *
 * This is independent of the external 160-byte NEB_SIG_BLOCK
 * that the boot chain verifies before nbm_load() is ever called.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include "sha256.h"
#include "ed25519.h"
#include <stddef.h>
#include <string.h>


/* Canonical-form zero runs (see nbm_checksum.c). */
static const uint8_t NB_SIG_ZEROS8[8]     = { 0, 0, 0, 0, 0, 0, 0, 0 };
static const uint8_t NB_SIG_ZEROS512[512] = { 0 };


/*
 * ------------------------------------------------------------
 * Digest the canonical form
 * ------------------------------------------------------------
 *
 * See the declaration in nbm.h for the exact byte layout.
 */
NBM_ERROR_CODE
nbm_signature_digest(
    const void *Image,
    uint64_t Region,
    uint64_t SigOffset,
    uint8_t Digest[32]
)
{
    const uint8_t *Base = (const uint8_t *)Image;
    const uint64_t FieldOffset = offsetof(NBM_HEADER, checksum);
    SHA256_CTX Ctx;
    uint64_t Tail;

    if(Base == NULL || Digest == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Region < (uint64_t)sizeof(NBM_HEADER))
    {
        return NBM_ERROR_CORRUPTED;
    }

    /* The signature block must not overlap the header, and must
     * sit entirely inside the region. */
    if(SigOffset < (uint64_t)sizeof(NBM_HEADER))
    {
        return NBM_ERROR_INVALID_SECTION;
    }

    if(!nbm_fits(SigOffset, sizeof(NBM_SIGNATURE), Region))
    {
        return NBM_ERROR_INVALID_SECTION;
    }

    sha256_init(&Ctx);

    /* [0, 0x58) — everything before the checksum field. */
    sha256_update(&Ctx, Base, (size_t)FieldOffset);

    /* The checksum field contributes as zero. */
    sha256_update(&Ctx, NB_SIG_ZEROS8, sizeof(NB_SIG_ZEROS8));

    /* [0x60, SigOffset+8) — includes algorithm + signature_size. */
    Tail = FieldOffset + sizeof(NB_SIG_ZEROS8);
    sha256_update(&Ctx, Base + Tail, (size_t)(SigOffset + 8 - Tail));

    /* The signature bytes contribute as zero. */
    sha256_update(&Ctx, NB_SIG_ZEROS512, sizeof(NB_SIG_ZEROS512));

    /* [SigOffset+520, Region) — the section payload. */
    Tail = SigOffset + (uint64_t)sizeof(NBM_SIGNATURE);

    if(Region > Tail)
    {
        sha256_update(&Ctx, Base + Tail, (size_t)(Region - Tail));
    }

    sha256_final(&Ctx, Digest);

    return NBM_SUCCESS;
}


/*
 * ------------------------------------------------------------
 * Trust anchor
 * ------------------------------------------------------------
 */
NBM_ERROR_CODE
nbm_set_trusted_key(
    NBM_HANDLE *Handle,
    const uint8_t PublicKey[32]
)
{
    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    Handle->trusted_key = PublicKey;

    return NBM_SUCCESS;
}


/*
 * ------------------------------------------------------------
 * Verify
 * ------------------------------------------------------------
 */
NBM_ERROR_CODE
nbm_verify_signature(
    NBM_HANDLE *Handle
)
{
    NBM_SIGNATURE Local;
    uint8_t Digest[32];
    uint64_t Region;
    uint64_t Offset;
    const uint8_t *Key;

    if(Handle == NULL || Handle->image == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    /*
     * No internal signature claimed. The external NEB_SIG_BLOCK
     * remains the boot chain's authority in that case.
     */
    if((Handle->header->flags & NBM_FLAG_SIGNED) == 0)
    {
        return NBM_SUCCESS;
    }

    /*
     * An image that claims to be signed but gives us nothing to
     * check against must be rejected.
     */
    Key = Handle->trusted_key;

    if(Key == NULL)
    {
        return NBM_ERROR_SIGNATURE;
    }

    Region = nbm_image_region_size(Handle->image, Handle->image_size);

    if(Region == 0)
    {
        return NBM_ERROR_CORRUPTED;
    }

    Offset = nbm_signature_offset(Handle->image, Region);

    if(Offset == 0)
    {
        /* Malformed or absent signature section, yet SIGNED is
         * set — reject. */
        return NBM_ERROR_SIGNATURE;
    }

    /*
     * Bound the block against the buffer actually handed to us,
     * not only the declared region.
     */
    if(!nbm_fits(Offset, sizeof(NBM_SIGNATURE),
                 (uint64_t)Handle->image_size))
    {
        return NBM_ERROR_SIGNATURE;
    }

    /*
     * Copy the block out before use: it is a packed, possibly
     * unaligned in-buffer field, and this keeps the later reads
     * consistent even if the buffer is concurrently disturbed.
     */
    memcpy(&Local,
           (const uint8_t *)Handle->image + Offset,
           sizeof(Local));

    if(Local.algorithm != NBM_SIGNATURE_ED25519)
    {
        return NBM_ERROR_UNSUPPORTED_FORMAT;
    }

    if(Local.signature_size != ED25519_SIGNATURE_SIZE)
    {
        return NBM_ERROR_SIGNATURE;
    }

    if(nbm_signature_digest(Handle->image, Region, Offset,
                            Digest) != NBM_SUCCESS)
    {
        return NBM_ERROR_SIGNATURE;
    }

    if(ed25519_verify(Local.signature, Key,
                       Digest, sizeof(Digest)) != 1)
    {
        return NBM_ERROR_SIGNATURE;
    }

    return NBM_SUCCESS;
}
