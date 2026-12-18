/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_sign.c
 *
 * Purpose:
 * Seal an NBM image: strict CRC-64 checksum plus the internal
 * Ed25519 signature.
 *
 * This is HOST-SIDE tooling. Boot code only ever verifies
 * (nbm_checksum / nbm_verify_signature).
 *
 * Ordering contract
 * -----------------
 * The signed region contains the checksum field and the
 * signature block, so sealing must happen in this order:
 *
 *   1. stamp NBM_FLAG_SIGNED            (covered by checksum)
 *   2. initialise the NBM_SIGNATURE block (covered by checksum)
 *   3. compute + store the CRC-64       (covered by signature)
 *   4. sign the digest                  (self-zeroed)
 *
 * The external 160-byte NEB_SIG_BLOCK is appended by the host
 * `nbm-sign` tool AFTER this function returns, so neither signature
 * depends on the other's bytes.
 *
 * ============================================================
 */

#include "nbm.h"
#include "ed25519_sign.h"
#include <string.h>


NBM_ERROR_CODE
nbm_sign_image(
    void *Image,
    size_t Size,
    const uint8_t Seed[32]
)
{
    NBM_HEADER *Header = (NBM_HEADER *)Image;
    uint8_t *Base = (uint8_t *)Image;
    NBM_SIGNATURE *Sig;
    uint8_t Digest[32];
    uint64_t Region;
    uint64_t Offset;
    NBM_ERROR_CODE Result;

    if(Image == NULL || Seed == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    Region = nbm_image_region_size(Image, Size);

    if(Region == 0)
    {
        return NBM_ERROR_CORRUPTED;
    }

    Offset = nbm_signature_offset(Image, Region);

    if(Offset == 0)
    {
        return NBM_ERROR_SIGNATURE;
    }

    Sig = (NBM_SIGNATURE *)(Base + Offset);

    /*
     * 1. Declare the image signed.
     */
    Header->flags |= NBM_FLAG_SIGNED;

    /*
     * 2. Initialise the signature block. algorithm and
     *    signature_size are part of the canonical hashed region,
     *    so they must be final before the checksum is computed.
     */
    Sig->algorithm      = NBM_SIGNATURE_ED25519;
    Sig->signature_size = ED25519_SIGNATURE_SIZE;

    memset(Sig->signature, 0, sizeof(Sig->signature));

    /*
     * 3. Strict CRC-64 over the canonical region. The signature
     *    bytes are excluded from that region, so writing them
     *    below cannot invalidate the checksum.
     */
    Result = nbm_update_checksum(Image, Size);

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }

    /*
     * 4. Sign the digest (also computed over the canonical
     *    region, so signer and verifier cannot disagree).
     */
    Result = nbm_signature_digest(Image, Region, Offset, Digest);

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }

    if(ed25519_sign(Digest, sizeof(Digest),
                    Seed, Sig->signature) != 1)
    {
        return NBM_ERROR_SIGNATURE;
    }

    return NBM_SUCCESS;
}
