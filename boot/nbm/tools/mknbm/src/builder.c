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
 * NBM v2.3.1.2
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
        return MKNBM_ERROR_INVALID_PARAMETER;

    if(Context->image.buffer == NULL)
        return MKNBM_ERROR_INVALID_NBM;

    NBM_HEADER *Header =
        (NBM_HEADER *)Context->image.buffer;

    Header->magic = NBM_MAGIC;

    Header->version_major = NBM_VERSION_MAJOR;
    Header->version_minor = NBM_VERSION_MINOR;

    Header->architecture = NBM_ARCH_X86_64;

    Header->module_type = Context->module_type;

    Header->flags = 0;

    Header->image_size = Context->image.size;

    Header->entry_point = Context->image.entry_offset;

    Header->preferred_base = Context->image.preferred_base;

    Header->section_count = Context->image.section_count;
    Header->relocation_count = Context->elf.relocation_count;
    Header->import_count = Context->elf.import_count;
    Header->export_count = Context->elf.export_count;

    Header->section_table_offset =
        Context->image.section_table_offset;

    Header->relocation_table_offset =
        Context->image.relocation_offset;

    Header->import_table_offset =
        Context->image.import_offset;

    Header->export_table_offset =
        Context->image.export_offset;

    Header->checksum = 0;

    memset(
        &Header->module_id,
        0,
        sizeof(Header->module_id)
    );

    /*
     * The 256-byte header (boot/spec.md §3.2) carries three
     * reserved regions; zero all of them.
     */
    memset(
        Header->reserved,
        0,
        sizeof(Header->reserved)
    );

    memset(
        Header->reserved2,
        0,
        sizeof(Header->reserved2)
    );

    memset(
        Header->reserved3,
        0,
        sizeof(Header->reserved3)
    );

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
