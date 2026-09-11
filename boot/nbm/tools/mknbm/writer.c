/*
=============================================================
Nebulon Module Builder

File:
writer.c

Purpose:
Serialize completed NBM image.
=============================================================
*/

#include "internal.h"
#include "memory.h"



/*
=============================================================
Write section table
=============================================================
*/

static void
write_section_table(
    MKNBM_CONTEXT *Context
)
{
    if(Context->image.section_count == 0)
        return;

    memcpy(
        Context->image.buffer +
        Context->image.section_table_offset,
        Context->image.sections,
        Context->image.section_count *
        sizeof(NBM_SECTION)
    );
}
/*
=============================================================
Write ELF sections
=============================================================
*/

static void
write_sections(
    MKNBM_CONTEXT *Context
)
{
    for(uint32_t i = 0;
        i < Context->image.section_count;
        i++)
    {
        uint32_t ElfIndex =
            Context->image.elf_section_indices[i];
        Elf64_Shdr *ElfSection =
            &Context->elf.sections[ElfIndex];
        NBM_SECTION *Section =
            &Context->image.sections[i];

        if(Section->file_size == 0)
            continue;

        memcpy(
            Context->image.buffer +
            Section->file_offset,

            (uint8_t *)
            Context->elf.buffer +
            ElfSection->sh_offset,

            Section->file_size
        );
    }
}



/*
=============================================================
Write relocations
=============================================================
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
=============================================================
Write imports
=============================================================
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
=============================================================
Write exports
=============================================================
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
=============================================================
Write complete NBM file
=============================================================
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



    /*
     * Serialize image
     */

    MKNBM_ERROR Result =
        mknbm_finalize(
            Context
        );

    if(Result != MKNBM_SUCCESS)
    {
        return Result;
    }

    write_section_table(
        Context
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

    /*
     * Validate image before serialization
     */
    MKNBM_ERROR ValResult =
        mknbm_validate_image(
            Context
        );

    if(ValResult != MKNBM_SUCCESS)
    {
        return ValResult;
    }

    /*
     * Open output
     */

    file =
        fopen(
            Context->output_file,
            "wb"
        );


    if(file == NULL)
    {
        return MKNBM_ERROR_FILE_WRITE;
    }



    /*
     * Write image
     */

    if(fwrite(
            Context->image.buffer,
            1,
            Context->image.size,
            file)
       != Context->image.size)
    {

        fclose(file);

        return MKNBM_ERROR_FILE_WRITE;
    }



    fclose(file);



    return MKNBM_SUCCESS;
}
