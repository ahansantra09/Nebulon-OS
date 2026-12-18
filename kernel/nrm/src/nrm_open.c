/*
 * nrm_open.c - Initialize a handle from a memory-resident NRM image
 */

#include "nrm.h"
#include <string.h>

NRM_ERROR_CODE nrm_open(NRM_HANDLE *handle, void *image, size_t image_size)
{
    if (!handle || !image)
        return NRM_ERROR_INVALID_PARAMETER;

    if (image_size < sizeof(NRM_HEADER))
        return NRM_ERROR_BUFFER_TOO_SMALL;

    memset(handle, 0, sizeof(NRM_HANDLE));

    handle->image      = image;
    handle->image_size = image_size;
    handle->header     = (NRM_HEADER *)image;
    handle->flags      = NRM_STATE_OPENED;

    return NRM_SUCCESS;
}
