/*
 * ============================================================
 * Nebulon Import Table Builder
 *
 * Reads undefined ELF symbols and converts them into the
 * Nebulon Import Table.
 *
 * Phase 2.2
 * ============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Add one import.
 */
/*
 * Add one import.
 */
static MKNBM_ERROR
nbm_add_import(
    MKNBM_ELF *image,
    const char *name
)
{
    NBM_IMPORT *imports;

    imports =
        NBM_REALLOC(
            image->imports,
            sizeof(NBM_IMPORT) *
            (image->import_count + 1)
        );

    if(imports == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }

    image->imports =
        imports;

    imports =
        &image->imports[
            image->import_count
        ];

    memset(
        imports,
        0,
        sizeof(NBM_IMPORT)
    );

    strncpy(
        imports->symbol,
        name,
        sizeof(imports->symbol) - 1
    );

    image->import_count++;

    return MKNBM_SUCCESS;
}





/*
 * Build import table.
 */
MKNBM_ERROR
elf_build_imports(
    MKNBM_ELF *image
)
{

    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    image->imports = NULL;
    image->import_count = 0;



    for(uint32_t i = 0;
        i < image->symbol_count;
        i++)
    {

        Elf64_Sym *symbol =
            &image->symbols[i];



        /*
         * Skip symbols that are
         * defined locally.
         */
        if(symbol->st_shndx != SHN_UNDEF)
        {
            continue;
        }



        const char *name =
            elf_symbol_name(
                image,
                symbol,
                0
            );



        if(name == NULL)
        {
            continue;
        }



        if(name[0] == '\0')
        {
            continue;
        }



        MKNBM_ERROR result =
            nbm_add_import(
                image,
                name
            );



        if(result !=
           MKNBM_SUCCESS)
        {
            return result;
        }

    }



    return MKNBM_SUCCESS;

}
