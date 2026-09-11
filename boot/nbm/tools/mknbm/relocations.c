/*
 * =============================================================
 * Nebulon ELF Relocation Reader
 *
 * Reads ELF relocation records and converts them into the
 * Nebulon relocation table.
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Append one relocation
 */
static MKNBM_ERROR
nbm_add_relocation(
    MKNBM_ELF *image,
    uint64_t offset,
    uint64_t addend,
    uint32_t type
)
{
    NBM_RELOCATION *table;


    table =
        NBM_REALLOC(
            image->relocations,
            sizeof(NBM_RELOCATION) *
            (image->relocation_count + 1)
        );


    if(table == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    image->relocations =
        table;



    table =
        &image->relocations[
            image->relocation_count
        ];



    memset(
        table,
        0,
        sizeof(NBM_RELOCATION)
    );



    table->offset =
        offset;

    table->addend =
        addend;

    table->type =
        type;



    image->relocation_count++;



    return MKNBM_SUCCESS;
}



/*
 * Convert ELF relocation type
 * into NBM relocation type.
 */
static uint32_t
convert_relocation_type(
    uint32_t type
)
{
    switch(type)
    {

        case R_X86_64_64:

            return NBM_RELOC_ABSOLUTE64;



        case R_X86_64_PC32:

            return NBM_RELOC_RELATIVE32;



        case R_X86_64_RELATIVE:

            return NBM_RELOC_RELATIVE64;



        default:

            return NBM_RELOC_NONE;
    }
}



/*
 * Read one relocation section
 */
static MKNBM_ERROR
read_relocation_section(
    MKNBM_ELF *image,
    Elf64_Shdr *section
)
{
    uint32_t count;


    count =
        section->sh_size /
        sizeof(Elf64_Rela);



    Elf64_Rela *entries =
        (Elf64_Rela *)
        NBM_MALLOC(
            section->sh_size
        );



    if(entries == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    memcpy(
        entries,

        (uint8_t *)image->buffer +
        section->sh_offset,

        section->sh_size
    );



    for(uint32_t i = 0;
        i < count;
        i++)
    {

        Elf64_Rela *rela =
            &entries[i];



        uint32_t type =
            ELF64_R_TYPE(
                rela->r_info
            );



        uint32_t nbm_type =
            convert_relocation_type(
                type
            );



        /*
         * Ignore unsupported relocations
         */
        if(nbm_type ==
           NBM_RELOC_NONE)
        {
            continue;
        }



        MKNBM_ERROR result =
            nbm_add_relocation(
                image,
                rela->r_offset,
                (uint64_t)rela->r_addend,
                nbm_type
            );



        if(result != MKNBM_SUCCESS)
        {
            NBM_FREE(entries);

            return result;
        }
    }



    NBM_FREE(entries);


    return MKNBM_SUCCESS;
}



/*
 * Read all relocation sections
 */
MKNBM_ERROR
elf_read_relocations(
    MKNBM_ELF *image
)
{

    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    image->relocations = NULL;

    image->relocation_count = 0;



    for(uint32_t i = 0;
        i < image->section_count;
        i++)
    {

        Elf64_Shdr *section =
            &image->sections[i];



        if(section->sh_type != SHT_RELA)
        {
            continue;
        }



        MKNBM_ERROR result =
            read_relocation_section(
                image,
                section
            );



        if(result != MKNBM_SUCCESS)
        {
            return result;
        }
    }



    return MKNBM_SUCCESS;
}
