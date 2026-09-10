/*
 * nrm_signature.c - Cryptographic signature verification (stub)
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_verify_signature(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    /* Not signed — skip verification */
    if (!(handle->header->flags & NRM_FLAG_SIGNED))
        return NRM_SUCCESS;

    /* TODO: Implement cryptographic signature verification */

    return NRM_ERROR_SIGNATURE;
}
