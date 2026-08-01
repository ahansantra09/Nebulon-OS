/*
 * Nebulon Kernel Builder
 *
 * File:
 * mknkrn.c
 *
 * Compatibility layer for CLI
 */

#include "internal.h"
#include "memory.h"



MKNKRN_ERROR
mknkrn_initialize(
    MKNKRN_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }


    memset(
        Context,
        0,
        sizeof(MKNKRN_CONTEXT)
    );


    return MKNKRN_SUCCESS;
}



void
mknkrn_destroy(
    MKNKRN_CONTEXT *Context
)
{
    if(Context == NULL)
        return;



    if(Context->image.buffer)
    {
        MKNKRN_FREE(Context->image.buffer);
        Context->image.buffer = NULL;
    }



    if(Context->elf.buffer)
    {
        MKNKRN_FREE(Context->elf.buffer);
        Context->elf.buffer = NULL;
    }

    /* sections, symbols, string_table all point into elf.buffer, do not free */

    if(Context->elf.relocations)
    {
        MKNKRN_FREE(Context->elf.relocations);
        Context->elf.relocations = NULL;
    }



    if(Context->elf.imports)
    {
        MKNKRN_FREE(Context->elf.imports);
        Context->elf.imports = NULL;
    }



    if(Context->elf.exports)
    {
        MKNKRN_FREE(Context->elf.exports);
        Context->elf.exports = NULL;
    }

    if(Context->image.sections)
    {
        MKNKRN_FREE(Context->image.sections);
        Context->image.sections = NULL;
    }

    if(Context->image.elf_section_indices)
    {
        MKNKRN_FREE(Context->image.elf_section_indices);
        Context->image.elf_section_indices = NULL;
    }
    memset(
        Context,
        0,
        sizeof(MKNKRN_CONTEXT)
    );
}



MKNKRN_ERROR
mknkrn_load_elf(
    MKNKRN_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }


    return elf_load(
        Context->input_file,
        &Context->elf
    );
}



MKNKRN_ERROR
mknkrn_build_image(
    MKNKRN_CONTEXT *Context
)
{
    MKNKRN_ERROR Result;

    if(Context == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    /*
     * Read ELF metadata.
     */

    Result = elf_read_sections(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    Result = elf_read_strings(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    Result = elf_read_symbols(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    Result = elf_read_relocations(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    Result = elf_build_imports(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    Result = elf_build_exports(&Context->elf);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    /*
     * Calculate final image layout.
     */

    Result = mknkrn_layout_image(Context);
    if(Result != MKNKRN_SUCCESS)
        return Result;

    /*
     * Allocate final image.
     */

    Context->image.buffer =
        MKNKRN_MALLOC(Context->image.size);

    if(Context->image.buffer == NULL)
    {
        return MKNKRN_ERROR_OUT_OF_MEMORY;
    }

    memset(
        Context->image.buffer,
        0,
        Context->image.size
    );

    return MKNKRN_SUCCESS;
}
