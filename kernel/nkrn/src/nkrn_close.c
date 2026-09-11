#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_close(
    NKRN_HANDLE *Handle
)
{
    if(Handle == NULL)
        return NKRN_ERROR_INVALID_PARAMETER;

    Handle->image = NULL;
    Handle->header = NULL;
    Handle->sections = NULL;
    Handle->relocations = NULL;
    Handle->imports = NULL;
    Handle->exports = NULL;
    Handle->entry = NULL;

    return NKRN_SUCCESS;
}
