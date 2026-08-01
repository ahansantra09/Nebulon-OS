#include "nbm.h"

NBM_ERROR_CODE
nbm_checksum(
    NBM_HANDLE *Handle
)
{
    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    if(Handle->header->checksum == 0)
    {
        return NBM_SUCCESS;
    }

    return NBM_ERROR_CHECKSUM;
}
