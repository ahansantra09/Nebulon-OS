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
    /*
     * Only the ELF-derived sections carry payload bytes copied
     * from the input. The trailing METADATA / SIGNATURE
     * descriptors are synthesised separately.
     */
    for(uint32_t i = 0;
        i < Context->image.elf_section_count;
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
 Write metadata descriptor block
 =============================================================
 */

static void
write_metadata(
    MKNBM_CONTEXT *Context
)
{
    NBM_METADATA *Meta = (NBM_METADATA *)
        (Context->image.buffer +
         Context->image.metadata_offset);

    memset(Meta, 0, sizeof(*Meta));

    strncpy(Meta->module_name,    Context->module_name,    sizeof(Meta->module_name)    - 1);
    strncpy(Meta->module_version, Context->module_version, sizeof(Meta->module_version) - 1);
    strncpy(Meta->compiler,       Context->compiler,       sizeof(Meta->compiler)       - 1);
    strncpy(Meta->build_date,     Context->build_date,     sizeof(Meta->build_date)     - 1);
    strncpy(Meta->build_time,     Context->build_time,     sizeof(Meta->build_time)     - 1);
    strncpy(Meta->target_os,      Context->target_os,      sizeof(Meta->target_os)      - 1);
}


/*
 =============================================================
 Write signature descriptor block
 =============================================================
 */

static void
write_signature(
    MKNBM_CONTEXT *Context
)
{
    NBM_SIGNATURE *Sig = (NBM_SIGNATURE *)
        (Context->image.buffer +
         Context->image.signature_offset);

    /* Reserved compatibility descriptor. The only new-image signature
     * is appended by the universal nbm sign command after construction. */
    memset(Sig, 0, sizeof(*Sig));
    Sig->algorithm = NBM_SIGNATURE_NONE;
    Sig->signature_size = 0;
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

    write_metadata(
        Context
    );

    write_signature(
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

    /* Build unsigned. The one signing operation runs after this image
     * is written, via the universal `nbm sign` command. */
    {
        NBM_ERROR_CODE SealResult = nbm_update_checksum(
            Context->image.buffer, (size_t)Context->image.size);
        if(SealResult != NBM_SUCCESS) {
            printf("Checksum sealing failed: %s\n", nbm_error_string(SealResult));
            return MKNBM_ERROR_INTERNAL;
        }
    }

    /*
     * Open output/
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
