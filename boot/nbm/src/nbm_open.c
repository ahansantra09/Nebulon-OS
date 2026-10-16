#include "nbm.h"

NBM_ERROR_CODE
nbm_open(
    NBM_HANDLE *Handle,
    void *Image,
    size_t Size
)
{
    if(Handle == NULL)
        return NBM_ERROR_INVALID_PARAMETER;

    if(Image == NULL)
        return NBM_ERROR_INVALID_PARAMETER;

    if(Size < sizeof(NBM_HEADER))
        return NBM_ERROR_INVALID_PARAMETER;

    Handle->image = Image;
    Handle->image_size = Size;

    Handle->header = (NBM_HEADER *)Image;

    Handle->sections = NULL;
    Handle->relocations = NULL;
    Handle->imports = NULL;
    Handle->exports = NULL;
    Handle->entry = NULL;
    Handle->flags = 0;

    /*
     * Do not carry a trust anchor over from a previous image —
     * the caller must install one explicitly for each handle.
     */
    Handle->trusted_key = NULL;

    return NBM_SUCCESS;
}
