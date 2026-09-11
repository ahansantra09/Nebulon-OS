#include "internal.h"



/*
 * NBT Security Context
 *
 * Passed to the secure
 * verification subsystem.
 */


/*
 * Initialize security context
 */
NBT_ERROR_CODE
nbt_security_initialize(
    NBT_SECURITY_CONTEXT *context
)
{

    if(context == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    context->signature_required = 1;

    context->verified = 0;


    for(int i = 0; i < 6; i++)
    {
        context->reserved[i] = 0;
    }


    return NBT_SUCCESS;
}





/*
 * Verify NBT security state
 *
 * Actual crypto verification
 * is delegated to NXCRYPT.
 */
NBT_ERROR_CODE
nbt_security_verify(
    NBT_HANDLE *handle,
    NBT_SECURITY_CONTEXT *context
)
{

    if(handle == NULL ||
       context == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    /*
     * Future:
     *
     * 1. Read NSIG metadata
     * 2. Locate certificate
     * 3. Verify signature
     * 4. Validate trust chain
     */


    if(context->signature_required)
    {

        /*
         * Placeholder until
         * NXCRYPT integration.
         */
        return NBT_ERROR_SIGNATURE_FAILURE;

    }



    context->verified = 1;


    return NBT_SUCCESS;
}
