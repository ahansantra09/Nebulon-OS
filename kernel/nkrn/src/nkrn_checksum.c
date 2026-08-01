#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_checksum(
    NKRN_HANDLE *Handle
)
{
    if(Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NKRN_ERROR_INVALID_HEADER;
    }

    if(Handle->header->checksum == 0)
    {
        return NKRN_SUCCESS;
    }

    return NKRN_ERROR_CHECKSUM;
}
