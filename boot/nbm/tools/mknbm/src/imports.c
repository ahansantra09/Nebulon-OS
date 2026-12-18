/*
 * ============================================================
 * Nebulon Import Table Builder
 *
 * Reads undefined ELF symbols and converts them into the
 * Nebulon Import Table.
 *
 * Each import records:
 *
 *   symbol        the undefined ELF symbol name
 *   library       the provider library name
 *   patch_offset  the image file offset that receives the
 *                 resolved address at load time
 *
 * The patch site is found by looking for the first relocation
 * that references the same ELF symbol: that relocation's target
 * is exactly the word the loader must overwrite.
 *
 * Phase 2.2
 * ============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Default provider for undefined symbols when the CLI does not
 * name one. Overridden by mknbm_build_image() when
 * --library is supplied.
 */
#define NBM_DEFAULT_LIBRARY   "nebulon"


/*
 * Find the virtual address of the first relocation that
 * references `symbol_index`. Returns 0 when the symbol is
 * referenced nowhere we can patch (0 is never a valid patch
 * site, because the header occupies image offset 0).
 */
static uint64_t
find_patch_virtual_address(
    MKNBM_ELF *image,
    uint32_t symbol_index
)
{
    if(image->reloc_symbols == NULL ||
       image->relocations == NULL)
    {
        return 0;
    }

    for(uint32_t i = 0; i < image->relocation_count; i++)
    {
        if(image->reloc_symbols[i] == symbol_index)
        {
            return image->relocations[i].offset;
        }
    }

    return 0;
}


/*
 * Add one import.
 */
static MKNBM_ERROR
nbm_add_import(
    MKNBM_ELF *image,
    const char *name,
    uint32_t symbol_index
)
{
    NBM_IMPORT *imports;
    uint64_t *patch_vas;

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

    image->imports = imports;

    patch_vas =
        NBM_REALLOC(
            image->import_patch_vas,
            sizeof(uint64_t) *
            (image->import_count + 1)
        );

    if(patch_vas == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }

    image->import_patch_vas = patch_vas;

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

    strncpy(
        imports->library,
        NBM_DEFAULT_LIBRARY,
        sizeof(imports->library) - 1
    );

    /*
     * Address is filled in by the loader's resolver; patch_offset
     * is the image offset of the word to overwrite.
     */
    image->import_patch_vas[image->import_count] =
        find_patch_virtual_address(image, symbol_index);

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
    image->import_patch_vas = NULL;
    image->import_count = 0;

    for(uint32_t i = 0;
        i < image->symbol_count;
        i++)
    {
        Elf64_Sym *symbol =
            &image->symbols[i];

        /*
         * Skip symbols that are defined locally.
         */
        if(symbol->st_shndx != SHN_UNDEF)
        {
            continue;
        }

        /*
         * Undefined SECTION / FILE / COMMON entries carry no
         * name and are not linkable imports.
         */
        if(ELF64_ST_TYPE(symbol->st_info) == STT_SECTION ||
           ELF64_ST_TYPE(symbol->st_info) == STT_FILE)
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
                name,
                i
            );

        if(result != MKNBM_SUCCESS)
        {
            return result;
        }
    }

    return MKNBM_SUCCESS;
}
