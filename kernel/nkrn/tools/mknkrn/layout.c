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
 * Section data is placed at:
 *   file_offset = section_offset + (sh_addr - preferred_base)
 * This preserves the ELF's inter-section displacements so that
 * RIP-relative addressing works correctly at runtime.
 *
 * ============================================================
 */

#include "internal.h"
#include "memory.h"


#define NKRN_PREFERRED_BASE    0x100000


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
            if(shdr->sh_size > 0 &&
               (shdr->sh_flags & SHF_ALLOC))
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
     *
     * Each section is placed at:
     *   section_offset + (sh_addr - preferred_base)
     *
     * This preserves the ELF's inter-section layout so that
     * RIP-relative addressing (lea with displacement) resolves
     * to the correct addresses at runtime.
     */
    Context->image.section_offset = offset;

    uint64_t max_end = 0;

    for(uint32_t i = 0; i < Context->elf.section_count; i++)
    {
        Elf64_Shdr *shdr = &Context->elf.sections[i];

        if(shdr->sh_type != SHT_PROGBITS &&
           shdr->sh_type != SHT_NOBITS)
            continue;

        if(shdr->sh_size == 0)
            continue;

        if(!(shdr->sh_flags & SHF_ALLOC))
            continue;

        uint64_t section_end = shdr->sh_addr + shdr->sh_size;
        if(section_end > max_end)
            max_end = section_end;
    }

    if(max_end > NKRN_PREFERRED_BASE)
    {
        Context->image.size =
            offset + (max_end - NKRN_PREFERRED_BASE);
    }
    else
    {
        Context->image.size = offset;
    }

    return MKNKRN_SUCCESS;
}
