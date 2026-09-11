/*
 * nrm_checksum.c - CRC64 checksum verification (stub)
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_checksum(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    /* No checksum set — skip verification */
    if (handle->header->checksum == 0)
        return NRM_SUCCESS;

    /* TODO: Implement CRC64 verification */

    return NRM_ERROR_CHECKSUM;
}
