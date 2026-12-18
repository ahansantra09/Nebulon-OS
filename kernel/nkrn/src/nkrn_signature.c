/*
 * nkrn_signature.c - Signature block validation
 *
 * Validates the signature block structure. Actual cryptographic
 * verification is performed by the security tools at build time
 * and by the bootloader at load time.
 */

#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_verify_signature(
    NKRN_HANDLE *Handle
)
{
    if (Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if (Handle->header == NULL)
    {
        return NKRN_ERROR_INVALID_HEADER;
    }

    if ((Handle->header->flags & NKRN_FLAG_SIGNED) == 0)
    {
        return NKRN_SUCCESS;
    }

    NKRN_SIGNATURE *sig = (NKRN_SIGNATURE *)(
        (uint8_t *)Handle->image +
        Handle->header->image_size -
        sizeof(NKRN_SIGNATURE)
    );

    if (sig->algorithm == NKRN_SIGNATURE_NONE)
    {
        return NKRN_ERROR_SIGNATURE;
    }

    if (sig->signature_size == 0 || sig->signature_size > 512)
    {
        return NKRN_ERROR_SIGNATURE;
    }

    return NKRN_SUCCESS;
}
