/*
 * =============================================================
 * Nebulon ELF Symbol Reader
 *
 * Reads:
 *
 *   .symtab
 *   .dynsym
 *
 * Used by:
 *
 *   Relocations
 *   Imports
 *   Exports
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"
#include "memory.h"

/*
 * Load one symbol table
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
        (uint32_t)
        (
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
            file)
        != *count)
    {
        free(*symbols);

        *symbols = NULL;
        *count = 0;

        return MKNBM_ERROR_FILE_READ;
    }


    return MKNBM_SUCCESS;
}



/*
 * Load ELF string table
 */
static MKNBM_ERROR
elf_load_string_table(
    FILE *file,
    MKNBM_ELF *image,
    Elf64_Shdr *section
)
{
    if(file == NULL ||
       image == NULL ||
       section == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    image->string_table =
        NBM_MALLOC(
            section->sh_size
        );


    if(image->string_table == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }


    fseek(
        file,
        section->sh_offset,
        SEEK_SET
    );


    if(fread(
            image->string_table,
            1,
            section->sh_size,
            file)
        != section->sh_size)
    {
        free(image->string_table);

        image->string_table = NULL;

        return MKNBM_ERROR_FILE_READ;
    }


    return MKNBM_SUCCESS;
}



/*
 * Read all ELF symbol tables
 */
MKNBM_ERROR
elf_read_symbols(
    MKNBM_ELF *image
)
{
    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    FILE *file =
        fopen(
            "test.elf",
            "rb"
        );


    /*
     * Later:
     * this will be replaced by
     * reading directly from image->buffer
     *
     * For now compatible with
     * existing loader.
     */

    if(file == NULL)
    {
        return MKNBM_ERROR_FILE_OPEN;
    }



    image->symbol_count = 0;

    image->symbols = NULL;

    image->string_table = NULL;



    for(uint32_t i = 0;
        i < image->section_count;
        i++)
    {
        Elf64_Shdr *section =
            &image->sections[i];


        switch(section->sh_type)
        {


            /*
             * Static symbols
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
             * Dynamic symbols
             *
             * For NBM:
             * treat same as normal symbols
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



            /*
             * String table
             */
            case SHT_STRTAB:

                /*
                 * Ignore section name table
                 */
                if(section->sh_offset ==
                   image->header.e_shstrndx)
                {
                    break;
                }


                if(image->string_table == NULL)
                {
                    if(elf_load_string_table(
                            file,
                            image,
                            section)
                        != MKNBM_SUCCESS)
                    {
                        fclose(file);

                        return MKNBM_ERROR_INVALID_ELF;
                    }
                }

                break;

        }
    }


    fclose(file);


    return MKNBM_SUCCESS;
}



/*
 * =============================================================
 * Nebulon ELF Symbol Utilities
 * =============================================================
 */

