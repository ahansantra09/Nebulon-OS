/*
============================================================
Nebulon Module Builder
File:
mknbm.c

Compatibility layer for CLI
============================================================
*/

#include "internal.h"



MKNBM_ERROR
mknbm_initialize(
    MKNBM_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    memset(
        Context,
        0,
        sizeof(MKNBM_CONTEXT)
    );


    return MKNBM_SUCCESS;
}


void
mknbm_destroy(
MKNBM_CONTEXT *Context
)
{
    if(Context == NULL)
        return;


    printf("FREE image %p\n",
        Context->image.buffer);

    if(Context->image.buffer)
        free(Context->image.buffer);



    printf("FREE elf buffer %p\n",
        Context->elf.buffer);

    if(Context->elf.buffer)
        free(Context->elf.buffer);



    printf("FREE sections %p\n",
        Context->elf.sections);

    if(Context->elf.sections)
        free(Context->elf.sections);



    printf("FREE symbols %p\n",
        Context->elf.symbols);

    if(Context->elf.symbols)
        free(Context->elf.symbols);



    printf("FREE strtab %p\n",
        Context->elf.string_table);

    if(Context->elf.string_table)
        free(Context->elf.string_table);



    printf("FREE dynstr %p\n",
        Context->elf.dynamic_string_table);

    if(Context->elf.dynamic_string_table)
        free(Context->elf.dynamic_string_table);



    printf("FREE reloc %p\n",
        Context->elf.relocations);

    if(Context->elf.relocations)
        free(Context->elf.relocations);



    printf("FREE imports %p\n",
        Context->elf.imports);

    if(Context->elf.imports)
        free(Context->elf.imports);



    printf("FREE exports %p\n",
        Context->elf.exports);

    if(Context->elf.exports)
        free(Context->elf.exports);
}


MKNBM_ERROR
mknbm_load_elf(
    MKNBM_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    return elf_load(
        Context->input_file,
        &Context->elf
    );
}



/*
=============================================================
Nebulon Module Builder

Function:
mknbm_build_image()

Purpose:
Complete ELF -> NBM conversion pipeline.

=============================================================
*/
MKNBM_ERROR
mknbm_build_image(
MKNBM_CONTEXT *Context
)
{
    MKNBM_ERROR result;


    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    /*
     * Read ELF information
     */

    result =
    elf_read_sections(
        &Context->elf
    );

    if(result != MKNBM_SUCCESS)
        return result;



    result =
    elf_read_strings(
        &Context->elf
    );

    if(result != MKNBM_SUCCESS)
        return result;



    result =
    elf_read_symbols(
        &Context->elf
    );

    if(result != MKNBM_SUCCESS)
        return result;



    /*
     * Allocate image buffer
     *
     * First pass:
     * reserve enough space
     */

    Context->image.size = 4096 * 16;


    Context->image.buffer =
    calloc(
        1,
        Context->image.size
    );


    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    /*
     * Create NBM header
     */

    NBM_HEADER *Header =
    (NBM_HEADER *)
    Context->image.buffer;


    Header->magic =
        NBM_MAGIC;



    /*
     * Calculate layout
     */

    result =
    mknbm_layout_image(
        Context
    );


    if(result != MKNBM_SUCCESS)
        return result;



    return MKNBM_SUCCESS;
}
