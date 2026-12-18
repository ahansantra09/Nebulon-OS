/*
 * Nebulon Module Builder
 *
 * File:
 * mknbm.c
 *
 * Compatibility layer for CLI
 */

#include "internal.h"
#include "memory.h"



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

    /*
     * Defaults; the CLI overrides them.
     *
     * NBM_MODULE_BOOT is the default because nebuloader loads every
     * .nbm at boot time -- that is the only thing NBM images are for.
     */
    Context->module_type = NBM_MODULE_BOOT;

    strncpy(
        Context->import_library,
        "nebulon",
        sizeof(Context->import_library) - 1
    );

    strncpy(
        Context->target_os,
        "Nebulon",
        sizeof(Context->target_os) - 1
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



    if(Context->image.buffer)
    {
        NBM_FREE(Context->image.buffer);
        Context->image.buffer = NULL;
    }



    if(Context->elf.buffer)
    {
        NBM_FREE(Context->elf.buffer);
        Context->elf.buffer = NULL;
    }



    if(Context->elf.sections)
    {
        NBM_FREE(Context->elf.sections);
        Context->elf.sections = NULL;
    }



    if(Context->elf.symbols)
    {
        NBM_FREE(Context->elf.symbols);
        Context->elf.symbols = NULL;
    }



    if(Context->elf.string_table)
    {
        NBM_FREE(Context->elf.string_table);
        Context->elf.string_table = NULL;
    }



    if(Context->elf.dynamic_string_table)
    {
        NBM_FREE(Context->elf.dynamic_string_table);
        Context->elf.dynamic_string_table = NULL;
    }



    if(Context->elf.relocations)
    {
        NBM_FREE(Context->elf.relocations);
        Context->elf.relocations = NULL;
    }



    if(Context->elf.imports)
    {
        NBM_FREE(Context->elf.imports);
        Context->elf.imports = NULL;
    }



    if(Context->elf.exports)
    {
        NBM_FREE(Context->elf.exports);
        Context->elf.exports = NULL;
    }

    if(Context->elf.reloc_symbols)
    {
        NBM_FREE(Context->elf.reloc_symbols);
        Context->elf.reloc_symbols = NULL;
    }

    if(Context->elf.import_patch_vas)
    {
        NBM_FREE(Context->elf.import_patch_vas);
        Context->elf.import_patch_vas = NULL;
    }

    if(Context->image.sections)
    {
        NBM_FREE(Context->image.sections);
        Context->image.sections = NULL;
    }

    if(Context->image.elf_section_indices)
    {
        NBM_FREE(Context->image.elf_section_indices);
        Context->image.elf_section_indices = NULL;
    }
    memset(
        Context,
        0,
        sizeof(MKNBM_CONTEXT)
    );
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






MKNBM_ERROR
mknbm_build_image(
    MKNBM_CONTEXT *Context
)
{
    MKNBM_ERROR Result;

    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }

    /*
     * Read ELF metadata.
     */

    Result = elf_read_sections(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    Result = elf_read_strings(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    Result = elf_read_symbols(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    Result = elf_read_relocations(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    Result = elf_build_imports(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    /*
     * Stamp the provider library name onto every import. The ELF
     * reader only knows symbol names, not who exports them.
     */
    if(Context->import_library[0] != '\0')
    {
        for(uint32_t i = 0; i < Context->elf.import_count; i++)
        {
            strncpy(
                Context->elf.imports[i].library,
                Context->import_library,
                sizeof(Context->elf.imports[i].library) - 1
            );

            Context->elf.imports[i].library[
                sizeof(Context->elf.imports[i].library) - 1] = '\0';
        }
    }

    Result = elf_build_exports(&Context->elf);
    if(Result != MKNBM_SUCCESS)
        return Result;

    /*
     * Calculate final image layout.
     * This computes Context->image.size and
     * all table offsets.
     */

    Result = mknbm_layout_image(Context);
    if(Result != MKNBM_SUCCESS)
        return Result;

    /*
     * Allocate final image.
     */

    Context->image.buffer =
        NBM_MALLOC(Context->image.size);

    if(Context->image.buffer == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }

    memset(
        Context->image.buffer,
        0,
        Context->image.size
    );

    /*
     * Header will be written later by writer.c
     */

    return MKNBM_SUCCESS;
}
