/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * layout.c
 *
 * Purpose:
 * Calculate NKRN image layout.
 *
 * ============================================================
 */

#include "internal.h"
#include "memory.h"


MKNKRN_ERROR
mknkrn_layout_image(
    MKNKRN_CONTEXT *Context
)
{
    if(Context == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    uint64_t offset = sizeof(NKRN_HEADER);

    /*
     * Section table
     */
    Context->image.section_table_offset = offset;

    uint32_t section_count = 0;

    for(uint32_t i = 0; i < Context->elf.section_count; i++)
    {
        Elf64_Shdr *shdr = &Context->elf.sections[i];

        if(shdr->sh_type == SHT_PROGBITS ||
           shdr->sh_type == SHT_NOBITS)
        {
            if(shdr->sh_size > 0)
            {
                section_count++;
            }
        }
    }

    Context->image.section_count = section_count;

    offset +=
        (uint64_t)section_count * sizeof(NKRN_SECTION);

    /*
     * Relocation table
     */
    Context->image.relocation_offset = offset;

    offset +=
        (uint64_t)Context->elf.relocation_count *
        sizeof(NKRN_RELOCATION);

    /*
     * Section data
     */
    Context->image.section_offset = offset;

    for(uint32_t i = 0; i < Context->elf.section_count; i++)
    {
        Elf64_Shdr *shdr = &Context->elf.sections[i];

        if(shdr->sh_type == SHT_PROGBITS ||
           shdr->sh_type == SHT_NOBITS)
        {
            if(shdr->sh_size > 0)
            {
                offset =
                    (offset + NKRN_SECTION_ALIGNMENT - 1) &
                    ~(NKRN_SECTION_ALIGNMENT - 1);

                offset += shdr->sh_size;
            }
        }
    }

    Context->image.size = offset;

    return MKNKRN_SUCCESS;
}
