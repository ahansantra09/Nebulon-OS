/*
 * =============================================================
 * Nebulon Export Table Builder
 *
 * Builds the NBM export table from symbols explicitly marked
 * with the NBM_EXPORT attribute.
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Add one export
 */
static MKNBM_ERROR
nbm_add_export(
    MKNBM_ELF *image,
    const char *name,
    uint64_t address
)
{
    if(image == NULL ||
       name == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    NBM_EXPORT *exports =
        NBM_REALLOC(
            image->exports,
            sizeof(NBM_EXPORT) *
            (image->export_count + 1)
        );


    if(exports == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    image->exports =
        exports;



    exports =
        &image->exports[
            image->export_count
        ];



    memset(
        exports,
        0,
        sizeof(NBM_EXPORT)
    );



    strncpy(
        exports->symbol,
        name,
        sizeof(exports->symbol) - 1
    );



    exports->address =
        address;



    image->export_count++;



    return MKNBM_SUCCESS;
}



/*
 * Build export table
 */
MKNBM_ERROR
elf_build_exports(
    MKNBM_ELF *image
)
{
    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    image->exports = NULL;

    image->export_count = 0;



    for(uint32_t i = 0;
        i < image->symbol_count;
        i++)
    {

        Elf64_Sym *symbol =
            &image->symbols[i];



        /*
         * Undefined symbols
         * cannot be exported.
         */
        if(symbol->st_shndx == SHN_UNDEF)
        {
            continue;
        }



        /*
         * Export only functions.
         */
        if(ELF64_ST_TYPE(symbol->st_info)
            != STT_FUNC)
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



        /*
         * Temporary export marker.
         *
         * Later replaced by
         * NBM_EXPORT attribute.
         */
        if(strncmp(
                name,
                "__nbm_export_",
                13)
            != 0)
        {
            continue;
        }



        MKNBM_ERROR result =
            nbm_add_export(
                image,
                name + 13,
                symbol->st_value
            );



        if(result != MKNBM_SUCCESS)
        {
            return result;
        }

    }



    return MKNBM_SUCCESS;
}
