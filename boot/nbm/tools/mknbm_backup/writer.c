/*
=============================================================
Nebulon Module Builder

File:
writer.c

Purpose:
Serialize the completed NBM image and write it
to the output .nbm file.

=============================================================
*/

#include "internal.h"



/*
---------------------------------------
Write header
---------------------------------------
*/
static void
write_header(
    MKNBM_CONTEXT *Context,
    uint8_t *image
)
{
    memcpy(
        image,
        Context->image.buffer,
        sizeof(NBM_HEADER)
    );
}



/*
---------------------------------------
Write ELF sections
---------------------------------------
*/
static void
write_sections(
    MKNBM_CONTEXT *Context
)
{
    uint64_t offset;


    offset =
        sizeof(NBM_HEADER);


    offset =
        (offset + 4095) &
        ~4095ULL;


    for(uint32_t i = 0;
        i < Context->elf.section_count;
        i++)
    {
        Elf64_Shdr *section =
            &Context->elf.sections[i];


        if(section->sh_size == 0)
            continue;


        offset =
            (offset + 15) &
            ~15ULL;


        memcpy(
            Context->image.buffer + offset,
            (uint8_t *)Context->elf.buffer +
            section->sh_offset,
            section->sh_size
        );


        offset +=
            section->sh_size;
    }
}



/*
---------------------------------------
Write relocations
---------------------------------------
*/
static void
write_relocations(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.relocation_count == 0)
        return;


    memcpy(
        Context->image.buffer +
        Context->image.relocation_offset,

        Context->elf.relocations,

        Context->elf.relocation_count *
        sizeof(NBM_RELOCATION)
    );
}



/*
---------------------------------------
Write imports
---------------------------------------
*/
static void
write_imports(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.import_count == 0)
        return;


    memcpy(
        Context->image.buffer +
        Context->image.import_offset,

        Context->elf.imports,

        Context->elf.import_count *
        sizeof(NBM_IMPORT)
    );
}



/*
---------------------------------------
Write exports
---------------------------------------
*/
static void
write_exports(
    MKNBM_CONTEXT *Context
)
{
    if(Context->elf.export_count == 0)
        return;


    memcpy(
        Context->image.buffer +
        Context->image.export_offset,

        Context->elf.exports,

        Context->elf.export_count *
        sizeof(NBM_EXPORT)
    );
}



/*
---------------------------------------
Write complete NBM file
---------------------------------------
*/
MKNBM_ERROR
mknbm_write_output(
    MKNBM_CONTEXT *Context
)
{
    FILE *file;

    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }

    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_NBM;
    }


    uint8_t *image =
        calloc(
            1,
            Context->image.size
        );


    if(image == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }


    uint64_t offset =
        sizeof(NBM_HEADER);


    write_header(
        Context,
        image
    );


    write_sections(
        Context
    );


    write_relocations(
        Context
    );


    write_imports(
        Context
    );


    write_exports(
        Context
    );


    file =
        fopen(
            Context->output_file,
            "wb"
        );


    if(file == NULL)
    {
        free(image);
        return MKNBM_ERROR_FILE_WRITE;
    }


    fwrite(
        image,
        1,
        Context->image.size,
        file
    );


    fclose(file);

    free(image);


    return MKNBM_SUCCESS;
}
