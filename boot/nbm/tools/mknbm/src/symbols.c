/*
 * ==============================================================
 * Nebulon ELF Symbol Reader
 *
 * Reads:
 *
 *      .symtab
 *      .dynsym
 *
 * Used by:
 *
 *      Relocations
 *      Imports
 *      Exports
 *
 * Phase 2.2
 * ==============================================================
 */

#include "internal.h"
#include "memory.h"

/*
 * --------------------------------------------------------------
 * Load one symbol table
 * --------------------------------------------------------------
 */
static MKNBM_ERROR
elf_load_symbol_table(
    FILE *file,
    Elf64_Shdr *section,
    Elf64_Sym **symbols,
    uint32_t *count
)
{
    if(file == NULL ||
       section == NULL ||
       symbols == NULL ||
       count == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }

    *count =
        (uint32_t)(
            section->sh_size /
            sizeof(Elf64_Sym)
        );

    *symbols =
        NBM_MALLOC(
            section->sh_size
        );

    if(*symbols == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }

    fseek(
        file,
        section->sh_offset,
        SEEK_SET
    );

    if(fread(
            *symbols,
            sizeof(Elf64_Sym),
            *count,
            file
        ) != *count)
    {
        NBM_FREE(*symbols);

        *symbols = NULL;
        *count   = 0;

        return MKNBM_ERROR_FILE_READ;
    }

    return MKNBM_SUCCESS;
}

/*
 * --------------------------------------------------------------
 * Read all ELF symbol tables
 * --------------------------------------------------------------
 */
MKNBM_ERROR
elf_read_symbols(
    MKNBM_ELF *image
)
{
    FILE *file;

    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }

    file =
        fopen(
            image->path,
            "rb"
        );

    if(file == NULL)
    {
        return MKNBM_ERROR_FILE_OPEN;
    }

    image->symbol_count = 0;
    image->symbols = NULL;

    /*
     * DO NOT reset image->string_table here.
     *
     * strings.c already loaded:
     *
     *      image->string_table
     *      image->dynamic_string_table
     *
     * This function only loads symbol tables.
     */

    for(uint32_t i = 0;
        i < image->section_count;
        i++)
    {
        Elf64_Shdr *section =
            &image->sections[i];

        switch(section->sh_type)
        {
            /*
             * Static symbol table
             */
            case SHT_SYMTAB:

                if(elf_load_symbol_table(
                        file,
                        section,
                        &image->symbols,
                        &image->symbol_count)
                    != MKNBM_SUCCESS)
                {
                    fclose(file);

                    return MKNBM_ERROR_INVALID_ELF;
                }

                break;

            /*
             * Dynamic symbol table
             *
             * Only load if no normal symbol table exists.
             */
            case SHT_DYNSYM:

                if(image->symbols == NULL)
                {
                    if(elf_load_symbol_table(
                            file,
                            section,
                            &image->symbols,
                            &image->symbol_count)
                        != MKNBM_SUCCESS)
                    {
                        fclose(file);

                        return MKNBM_ERROR_INVALID_ELF;
                    }
                }

                break;

            default:
                break;
        }
    }

    fclose(file);

    return MKNBM_SUCCESS;
}
