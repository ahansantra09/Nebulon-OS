/*
 * =============================================================
 * Nebulon Module Builder
 *
 * File:
 * builder.c
 *
 * Purpose:
 * Build a valid .nbm image.
 *
 * Specification:
 * NBM v1.0
 * =============================================================
 */

#include "internal.h"





/*
 * Set preferred image base
 */
MKNBM_ERROR
mknbm_set_image_base(
    MKNBM_CONTEXT *Context,
    uint64_t Base
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }


    NBM_HEADER *Header =
        (NBM_HEADER *)
        Context->image.buffer;



    Header->preferred_base =
        Base;


    return MKNBM_SUCCESS;
}



/*
 * Set entry point
 */
MKNBM_ERROR
mknbm_set_entry(
    MKNBM_CONTEXT *Context,
    uint64_t Offset
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }


    NBM_HEADER *Header =
        (NBM_HEADER *)
        Context->image.buffer;



    Header->entry_point =
        Offset;


    return MKNBM_SUCCESS;
}



/*
 * Finalize NBM header
 */
MKNBM_ERROR
mknbm_finalize(
    MKNBM_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    NBM_HEADER *Header =
        (NBM_HEADER *)
        Context->image.buffer;



    Header->image_size =
        Context->image.size;



    Header->section_count =
        Context->elf.section_count;



    Header->relocation_count =
        Context->elf.relocation_count;



    return MKNBM_SUCCESS;
}



/*
 * Copy final image to output buffer
 */
MKNBM_ERROR
mknbm_write_image(
    MKNBM_CONTEXT *Context,
    void *Buffer,
    size_t BufferSize
)
{
    if(Context == NULL ||
       Buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    if(BufferSize <
       Context->image.size)
    {
        return MKNBM_ERROR_INTERNAL;
    }



    memcpy(
        Buffer,
        Context->image.buffer,
        Context->image.size
    );


    return MKNBM_SUCCESS;
}
