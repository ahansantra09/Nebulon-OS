/*
 * =============================================================
 * Nebulon ELF String Reader
 *
 * Reads:
 *
 * .strtab
 * .dynstr
 *
 * Provides names for ELF symbols.
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Load one string table
 */
static MKNBM_ERROR
elf_load_string_table(
    MKNBM_ELF *image,
    Elf64_Shdr *section,
    char **table,
    uint32_t *size
)
{

    if(image == NULL ||
       section == NULL ||
       table == NULL ||
       size == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    *size =
        (uint32_t)section->sh_size;



    *table =
        NBM_MALLOC(*size);



    if(*table == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    memcpy(
        *table,

        (uint8_t *)image->buffer +
        section->sh_offset,

        *size
    );



    return MKNBM_SUCCESS;
}



/*
 * Read ELF string tables
 */
MKNBM_ERROR
elf_read_strings(
    MKNBM_ELF *image
)
{
    if(image == NULL)
        return MKNBM_ERROR_INVALID_PARAMETER;


    image->string_table = NULL;
    image->string_table_size = 0;

    image->dynamic_string_table = NULL;
    image->dynamic_string_table_size = 0;


    for(uint32_t i = 0;
        i < image->section_count;
        i++)
    {
        Elf64_Shdr *section =
            &image->sections[i];


        if(section->sh_type != SHT_STRTAB)
            continue;


        if(i == image->header.e_shstrndx)
            continue;



        if(image->string_table == NULL)
        {
            MKNBM_ERROR result =
                elf_load_string_table(
                    image,
                    section,
                    &image->string_table,
                    &image->string_table_size
                );


            if(result != MKNBM_SUCCESS)
                return result;


            continue;
        }



        if(image->dynamic_string_table == NULL)
        {
            MKNBM_ERROR result =
                elf_load_string_table(
                    image,
                    section,
                    &image->dynamic_string_table,
                    &image->dynamic_string_table_size
                );


            if(result != MKNBM_SUCCESS)
                return result;


            break;
        }
    }


    return MKNBM_SUCCESS;
}



/*
 * Lookup a symbol name
 */
const char *
elf_symbol_name(
    MKNBM_ELF *image,
    Elf64_Sym *symbol,
    int dynamic
)
{
    if(image == NULL ||
       symbol == NULL)
    {
        return NULL;
    }


    if(dynamic)
    {
        if(image->dynamic_string_table == NULL)
        {
            return NULL;
        }

        if(symbol->st_name >=
           image->dynamic_string_table_size)
        {
            return NULL;
        }

        return image->dynamic_string_table +
               symbol->st_name;
    }


    if(image->string_table == NULL)
    {
        return NULL;
    }


    if(symbol->st_name >=
       image->string_table_size)
    {
        return NULL;
    }


    return image->string_table +
           symbol->st_name;
}
