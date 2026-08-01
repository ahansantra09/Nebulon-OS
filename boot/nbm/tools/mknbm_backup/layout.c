/*
=============================================================
Nebulon Module Builder

File:
layout.c

Purpose:
Calculate final NBM image layout.

Does not write image data.
Only computes offsets and final size.

=============================================================
*/

#include "internal.h"


/*
---------------------------------------
Align value upwards
---------------------------------------
*/
static uint64_t
align_up(
    uint64_t value,
    uint64_t alignment
)
{
    return
        (value + alignment - 1)
        &
        ~(alignment - 1);
}


/*
---------------------------------------
Layout ELF sections
---------------------------------------
*/
static void
layout_sections(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    for(uint32_t i = 0;
        i < Context->elf.section_count;
        i++)
    {
        Elf64_Shdr *section =
            &Context->elf.sections[i];


        if(section->sh_size == 0)
            continue;


        *offset =
            align_up(
                *offset,
                16
            );


        *offset +=
            section->sh_size;
    }
}


/*
---------------------------------------
Layout relocations
---------------------------------------
*/
static void
layout_relocations(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.relocation_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.relocation_offset =
        *offset;


    *offset +=
        Context->elf.relocation_count *
        sizeof(NBM_RELOCATION);
}


/*
---------------------------------------
Layout imports
---------------------------------------
*/
static void
layout_imports(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.import_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.import_offset =
        *offset;


    *offset +=
        Context->elf.import_count *
        sizeof(NBM_IMPORT);
}


/*
---------------------------------------
Layout exports
---------------------------------------
*/
static void
layout_exports(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.export_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.export_offset =
        *offset;


    *offset +=
        Context->elf.export_count *
        sizeof(NBM_EXPORT);
}


/*
---------------------------------------
Layout strings
---------------------------------------
*/
static void
layout_strings(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    (void)Context;
    (void)offset;
}


/*
---------------------------------------
Calculate complete image
---------------------------------------
*/
MKNBM_ERROR
mknbm_layout_image(
    MKNBM_CONTEXT *Context
)
{
    uint64_t offset;


    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    offset =
        sizeof(NBM_HEADER);


    offset =
        align_up(
            offset,
            4096
        );


    layout_sections(
        Context,
        &offset
    );


    layout_relocations(
        Context,
        &offset
    );


    layout_imports(
        Context,
        &offset
    );


    layout_exports(
        Context,
        &offset
    );


    layout_strings(
        Context,
        &offset
    );


    Context->image.size =
        align_up(
            offset,
            4096
        );


    return MKNBM_SUCCESS;
}
