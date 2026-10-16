/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_write.c
 *
 * Purpose:
 * Serialize an NBM handle to a flat binary buffer.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include <string.h>


NBM_ERROR_CODE
nbm_write(
    NBM_HANDLE *Handle,
    void *Buffer,
    size_t Size
)
{
    uint8_t *Cursor;
    uint64_t Required;

    if(Handle == NULL || Buffer == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    Required = Handle->header->image_size;

    /*
     * Never claim to serialise more than we actually hold, even
     * if the header says otherwise.
     */
    if(Required > (uint64_t)Handle->image_size)
    {
        return NBM_ERROR_CORRUPTED;
    }

    if((uint64_t)Size < Required)
    {
        return NBM_ERROR_BUFFER_TOO_SMALL;
    }

    Cursor = (uint8_t *)Buffer;

    memcpy(Cursor, Handle->image, (size_t)Required);

    return NBM_SUCCESS;
}
