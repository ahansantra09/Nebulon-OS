/*
 * =============================================================
 * Nebulon ELF Section Reader
 *
 * Reads ELF sections required to build an NBM image.
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"



/*
 * Get section name
 */
static const char *
elf_section_name(
    MKNBM_ELF *image,
    uint32_t index
)
{
    if(image == NULL)
        return NULL;


    if(index >= image->section_count)
        return NULL;


    Elf64_Shdr *string_section =
        &image->sections[
            image->header.e_shstrndx
        ];


    if(image->buffer == NULL)
        return NULL;


    return
        (char *)image->buffer +
        string_section->sh_offset +
        image->sections[index].sh_name;
}



/*
 * Read ELF sections
 */
MKNBM_ERROR
elf_read_sections(
    MKNBM_ELF *image
)
{
    if(image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }


    if(image->buffer == NULL)
    {
        return MKNBM_ERROR_INVALID_ELF;
    }



    /*
     * Validate section table
     */
    if(image->sections == NULL)
    {
        return MKNBM_ERROR_INVALID_ELF;
    }



    for(uint32_t i = 0;
        i < image->section_count;
        i++)
    {

        Elf64_Shdr *section =
            &image->sections[i];


        const char *name =
            elf_section_name(
                image,
                i
            );


        if(name == NULL)
        {
            continue;
        }



        /*
         * Ignore empty sections
         */
        if(section->sh_size == 0)
        {
            continue;
        }



        /*
         * Verify bounds
         */
        if(section->sh_type != SHT_NOBITS &&
           section->sh_offset +
           section->sh_size >
           image->size)
        {
            return MKNBM_ERROR_INVALID_ELF;
        }



        /*
         * Future:
         *
         * NBM layout builder will use
         * these section headers directly.
         *
         * We do not copy .text/.data here.
         */



        if(strcmp(name, ".text") == 0)
        {
            /*
             * Code section
             */
            section->sh_flags |= SHF_ALLOC;
        }



        else if(strcmp(name, ".data") == 0)
        {
            /*
             * Writable data
             */
            section->sh_flags |= SHF_ALLOC;
        }



        else if(strcmp(name, ".rodata") == 0)
        {
            /*
             * Read-only data
             */
            section->sh_flags |= SHF_ALLOC;
        }



        else if(strcmp(name, ".bss") == 0)
        {
            /*
             * NOBITS section.
             *
             * Size is stored in
             * section header.
             */
        }

    }



    return MKNBM_SUCCESS;
}
