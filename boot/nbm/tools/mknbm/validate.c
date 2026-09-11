/*
 * =============================================================
 * Nebulon Module Builder
 *
 * File:
 * validate.c
 *
 * Purpose:
 * Validate a completed NBM image before serialization.
 *
 * =============================================================
 */

#include "internal.h"



/*
 * Validate NBM header
 */
static MKNBM_ERROR
validate_header(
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


    if(Context->image.size <
       sizeof(NBM_HEADER))
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    NBM_HEADER *header =
        (NBM_HEADER *)
        Context->image.buffer;



    if(header->magic != NBM_MAGIC)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    if(header->version_major !=
       NBM_VERSION_MAJOR)
    {
        return MKNBM_ERROR_UNSUPPORTED;
    }



    if(header->image_size >
       Context->image.size)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    return MKNBM_SUCCESS;
}



/*
 * Validate sections
 */
static MKNBM_ERROR
validate_sections(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.sections == NULL)
    {
        return MKNBM_SUCCESS;
    }



    for(uint32_t i = 0;
        i < Context->elf.section_count;
        i++)
    {
        Elf64_Shdr *section =
            &Context->elf.sections[i];


        if(section->sh_type == SHT_NOBITS)
            continue;

        if(section->sh_offset +
           section->sh_size >
           Context->elf.size)
        {
            return MKNBM_ERROR_INVALID_ELF;
        }
    }



    return MKNBM_SUCCESS;
}



/*
 * Validate relocations
 */
static MKNBM_ERROR
validate_relocations(
    MKNBM_CONTEXT *Context
)
{
    NBM_HEADER *header =
        (NBM_HEADER *)
        Context->image.buffer;



    if(header->relocation_count == 0)
    {
        return MKNBM_SUCCESS;
    }



    if(header->relocation_table_offset >=
       header->image_size)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    return MKNBM_SUCCESS;
}



/*
 * Validate imports
 */
static MKNBM_ERROR
validate_imports(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.imports == NULL)
    {
        return MKNBM_SUCCESS;
    }



    for(uint32_t i = 0;
        i < Context->elf.import_count;
        i++)
    {
        NBM_IMPORT *Import =
            &Context->elf.imports[i];


        if(Import->symbol[0] == '\0')
        {
            return MKNBM_ERROR_INVALID_NBM;
        }
    }



    return MKNBM_SUCCESS;
}



/*
 * Validate exports
 */
static MKNBM_ERROR
validate_exports(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.exports == NULL)
    {
        return MKNBM_SUCCESS;
    }



    for(uint32_t i = 0;
        i < Context->elf.export_count;
        i++)
    {
        NBM_EXPORT *Export =
            &Context->elf.exports[i];


        if(Export->symbol[0] == '\0')
        {
            return MKNBM_ERROR_INVALID_NBM;
        }
    }



    return MKNBM_SUCCESS;
}



/*
 * Validate entry point
 */
static MKNBM_ERROR
validate_entry(
    MKNBM_CONTEXT *Context
)
{
    NBM_HEADER *header =
        (NBM_HEADER *)
        Context->image.buffer;



    if(header->entry_point >=
       header->image_size)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }



    return MKNBM_SUCCESS;
}



/*
 * =============================================================
 * Validate complete NBM image
 * =============================================================
 */
MKNBM_ERROR
mknbm_validate_image(
    MKNBM_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    MKNBM_ERROR Result;



    Result =
        validate_header(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    Result =
        validate_sections(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    Result =
        validate_relocations(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    Result =
        validate_imports(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    Result =
        validate_exports(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    Result =
        validate_entry(Context);

    if(Result != MKNBM_SUCCESS)
        return Result;



    return MKNBM_SUCCESS;
}
