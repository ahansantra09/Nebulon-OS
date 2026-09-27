/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * finalize.c
 *
 * Purpose:
 * Populate NKRN image buffer with section table, relocation
 * table, and section data parsed from the ELF.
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


static uint32_t
elf_flags_to_nkrn(Elf64_Word sh_flags)
{
    uint32_t flags = 0;

    if(sh_flags & SHF_ALLOC)
        flags |= NKRN_SECTION_ALLOCATE;

    if(sh_flags & SHF_WRITE)
        flags |= NKRN_SECTION_WRITE;

    if(sh_flags & SHF_EXECINSTR)
        flags |= NKRN_SECTION_EXECUTE;

    if(!(sh_flags & SHF_ALLOC))
        flags |= NKRN_SECTION_DISCARD;

    return flags;
}


static uint32_t
elf_type_to_nkrn(Elf64_Word sh_type, Elf64_Word sh_flags)
{
    if(sh_type == SHT_NOBITS)
        return NKRN_SECTION_BSS;

    if(sh_flags & SHF_EXECINSTR)
        return NKRN_SECTION_TEXT;

    if(sh_flags & SHF_WRITE)
        return NKRN_SECTION_DATA;

    return NKRN_SECTION_RODATA;
}


MKNKRN_ERROR
mknkrn_finalize(
    MKNKRN_CONTEXT *Context
)
{
    if(Context == NULL || Context->image.buffer == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    uint8_t *buf = Context->image.buffer;
    uint64_t section_offset = Context->image.section_offset;

    /*
     * Build section table entries and copy section data.
     *
     * Each section is placed at:
     *   section_offset + (sh_addr - preferred_base)
     *
     * This preserves the ELF's inter-section layout exactly,
     * so RIP-relative displacements (lea D(%rip)) resolve to
     * the correct addresses at runtime.
     */
    uint32_t nkrn_idx = 0;

    /*
     * Temporary mapping for relocation offset conversion.
     */
    typedef struct {
        uint64_t elf_vaddr;
        uint64_t nkrn_file_offset;
        uint64_t memory_size;
    } SECTION_MAP;

    SECTION_MAP *smap = MKNKRN_MALLOC(
        Context->elf.section_count * sizeof(SECTION_MAP));
    if(smap == NULL)
        return MKNKRN_ERROR_OUT_OF_MEMORY;
    memset(smap, 0, Context->elf.section_count * sizeof(SECTION_MAP));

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

        if(nkrn_idx >= Context->image.section_count)
            break;

        /*
         * Compute file offset preserving ELF layout.
         */
        uint64_t file_offset =
            section_offset + (shdr->sh_addr - NKRN_PREFERRED_BASE);

        /*
         * Get section name from ELF string table
         */
        const char *name = "";
        if(Context->elf.string_table && shdr->sh_name != 0)
        {
            name = &Context->elf.string_table[shdr->sh_name];
        }

        /*
         * Fill NKRN_SECTION entry
         */
        NKRN_SECTION *sec = &((NKRN_SECTION *)(
            buf + Context->image.section_table_offset))[nkrn_idx];

        memset(sec, 0, sizeof(NKRN_SECTION));
        strncpy(sec->name, name, NKRN_NAME_LENGTH - 1);
        sec->type = elf_type_to_nkrn(shdr->sh_type, shdr->sh_flags);
        sec->flags = elf_flags_to_nkrn(shdr->sh_flags);
        sec->file_offset = file_offset;
        sec->virtual_address = shdr->sh_addr;
        sec->alignment = shdr->sh_addralign;

        if(shdr->sh_type == SHT_NOBITS)
        {
            sec->file_size = 0;
            sec->memory_size = shdr->sh_size;
        }
        else
        {
            sec->file_size = shdr->sh_size;
            sec->memory_size = shdr->sh_size;
        }

        /*
         * Record mapping for relocation conversion
         */
        smap[i].elf_vaddr = shdr->sh_addr;
        smap[i].nkrn_file_offset = file_offset;
        smap[i].memory_size = shdr->sh_size;

        /*
         * Copy section data from ELF to NKRN buffer.
         * Skip BSS — no file data.
         */
        if(shdr->sh_type != SHT_NOBITS && shdr->sh_offset > 0)
        {
            uint8_t *elf_data =
                (uint8_t *)Context->elf.buffer + shdr->sh_offset;
            uint8_t *nkrn_data = buf + file_offset;

            for(uint64_t b = 0; b < shdr->sh_size; b++)
                nkrn_data[b] = elf_data[b];
        }

        nkrn_idx++;
    }

    /*
     * Set entry point: section_offset + (elf_entry - preferred_base)
     * The ELF entry is at preferred_base, so offset = 0.
     */
    Context->image.entry_offset = section_offset;

    /*
     * Convert relocation offsets from ELF virtual addresses
     * to NKRN file offsets.
     *
     * The NBM does: *(uint64_t*)(KernelBuffer + Rel->offset)
     * So Rel->offset must be the byte position within the
     * NKRN image where the relocated value lives.
     */
    for(uint32_t r = 0; r < Context->elf.relocation_count; r++)
    {
        NKRN_RELOCATION *rel = &Context->elf.relocations[r];
        uint64_t elf_vaddr = rel->offset;

        for(uint32_t i = 0; i < Context->elf.section_count; i++)
        {
            if(smap[i].memory_size == 0 && smap[i].elf_vaddr == 0)
                continue;

            uint64_t sec_start = smap[i].elf_vaddr;
            uint64_t sec_end = sec_start + smap[i].memory_size;

            if(elf_vaddr >= sec_start && elf_vaddr < sec_end)
            {
                uint64_t offset_in_section = elf_vaddr - sec_start;
                rel->offset = smap[i].nkrn_file_offset + offset_in_section;
                break;
            }
        }
    }

    MKNKRN_FREE(smap);

    /*
     * Write relocation table into the NKRN buffer
     */
    if(Context->elf.relocation_count > 0 &&
       Context->image.relocation_offset > 0)
    {
        NKRN_RELOCATION *dst =
            (NKRN_RELOCATION *)(buf + Context->image.relocation_offset);

        for(uint32_t r = 0; r < Context->elf.relocation_count; r++)
        {
            dst[r] = Context->elf.relocations[r];
        }
    }

    return MKNKRN_SUCCESS;
}
