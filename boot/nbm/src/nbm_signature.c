#include "nbm.h"

NBM_ERROR_CODE
nbm_verify_signature(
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

    if((Handle->header->flags & NBM_FLAG_SIGNED) == 0)
    {
        return NBM_SUCCESS;
    }

    return NBM_ERROR_SIGNATURE;
}
