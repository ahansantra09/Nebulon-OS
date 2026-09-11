#include "nbm.h"

NBM_ERROR_CODE
nbm_close(
    NBM_HANDLE *Handle
)
{
    if(Handle == NULL)
        return NBM_ERROR_INVALID_PARAMETER;

    Handle->image = NULL;
    Handle->header = NULL;
    Handle->sections = NULL;
    Handle->relocations = NULL;
    Handle->imports = NULL;
    Handle->exports = NULL;
    Handle->entry = NULL;
    Handle->flags = 0;

    return NBM_SUCCESS;
}
