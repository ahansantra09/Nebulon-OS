/*
 * layout.c - Calculate NRM image layout
 */

#include "internal.h"

MKNRM_ERROR mknrm_layout(MKNRM_CONTEXT *ctx)
{
    MKNRM_ELF *elf = &ctx->elf;
    NRM_IMAGE *img = &ctx->image;

    uint64_t offset = sizeof(NRM_HEADER);

    /* Section table */
    img->section_table_offset = offset;

    /* Count qualifying ELF sections */
    uint32_t sec_count = 0;
    for (uint32_t i = 0; i < elf->section_count; i++) {
        Elf64_Shdr *shdr = &elf->sections[i];
        if (shdr->sh_type == SHT_PROGBITS || shdr->sh_type == SHT_NOBITS) {
            if (shdr->sh_size > 0)
                sec_count++;
        }
    }

    if (sec_count == 0)
        sec_count = 1;  /* At least one section */

    img->section_count = sec_count;
    offset += (uint64_t)sec_count * sizeof(NRM_SECTION);

    /* Relocation table */
    img->relocation_offset = offset;
    offset += (uint64_t)elf->relocation_count * sizeof(NRM_RELOCATION);

    /* Import table */
    img->import_offset = offset;
    offset += (uint64_t)elf->import_count * sizeof(NRM_IMPORT);

    /* Export table */
    img->export_offset = offset;
    offset += (uint64_t)elf->export_count * sizeof(NRM_EXPORT);

    /* Section data (4096-byte aligned) */
    offset = (offset + NRM_FILE_ALIGNMENT - 1) & ~(NRM_FILE_ALIGNMENT - 1);
    img->section_data_offset = offset;

    for (uint32_t i = 0; i < elf->section_count; i++) {
        Elf64_Shdr *shdr = &elf->sections[i];
        if (shdr->sh_type == SHT_PROGBITS || shdr->sh_type == SHT_NOBITS) {
            if (shdr->sh_size > 0) {
                offset = (offset + NRM_FILE_ALIGNMENT - 1) & ~(NRM_FILE_ALIGNMENT - 1);
                offset += shdr->sh_size;
            }
        }
    }

    img->size = offset;
    img->preferred_base = 0;  /* Position-independent */

    fprintf(stderr, "  Image size: %lu bytes\n", (unsigned long)img->size);
    fprintf(stderr, "  Sections: %u\n", img->section_count);
    fprintf(stderr, "  Relocations: %u\n", elf->relocation_count);
    fprintf(stderr, "  Exports: %u\n", elf->export_count);
    fprintf(stderr, "  Imports: %u\n", elf->import_count);

    return MKNRM_SUCCESS;
}
