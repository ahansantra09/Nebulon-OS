#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_open(
    NKRN_HANDLE *Handle,
    void *Image,
    size_t Size
)
{
    if(Handle == NULL)
        return NKRN_ERROR_INVALID_PARAMETER;

    if(Image == NULL)
        return NKRN_ERROR_INVALID_PARAMETER;

    if(Size < sizeof(NKRN_HEADER))
        return NKRN_ERROR_INVALID_PARAMETER;

    Handle->image = Image;
    Handle->image_size = Size;

    Handle->header = (NKRN_HEADER *)Image;

    Handle->sections = NULL;
    Handle->relocations = NULL;
    Handle->imports = NULL;
    Handle->exports = NULL;
    Handle->entry = NULL;
    Handle->flags = 0;

    return NKRN_SUCCESS;
}
