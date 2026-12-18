/*
 * nrm_signature.c - Cryptographic signature block validation
 *
 * Validates the signature block structure. Actual cryptographic
 * verification is performed by the security tools at build time
 * and by the kernel loader at load time.
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_verify_signature(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    if (!(handle->header->flags & NRM_FLAG_SIGNED))
        return NRM_SUCCESS;

    NRM_SIGNATURE *sig = (NRM_SIGNATURE *)(
        (uint8_t *)handle->header +
        handle->header->signature_offset
    );

    if (sig->algorithm == NRM_SIGNATURE_NONE)
        return NRM_ERROR_SIGNATURE;

    if (sig->signature_size == 0 || sig->signature_size > 512)
        return NRM_ERROR_SIGNATURE;

    return NRM_SUCCESS;
}
