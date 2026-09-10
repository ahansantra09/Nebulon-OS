/*
 * writer.c - Fill NRM_HEADER and write to disk
 */

#include "internal.h"

MKNRM_ERROR mknrm_write_output(MKNRM_CONTEXT *ctx)
{
    MKNRM_ELF *elf = &ctx->elf;
    NRM_IMAGE *img = &ctx->image;

    if (!img->buffer || img->size == 0)
        return MKNRM_ERROR_INTERNAL;

    /* Fill header */
    NRM_HEADER *hdr = (NRM_HEADER *)img->buffer;
    hdr->magic                       = NRM_MAGIC;
    hdr->version_major               = NRM_VERSION_MAJOR;
    hdr->version_minor               = NRM_VERSION_MINOR;
    hdr->architecture                = NRM_ARCH_X86_64;
    hdr->module_type                 = NRM_MODULE_LIBRARY;
    hdr->flags                       = NRM_FLAG_RELOCATABLE;
    hdr->image_size                  = img->size;
    hdr->preferred_base              = img->preferred_base;
    hdr->init_offset                 = 0;  /* No init function detected */
    hdr->fini_offset                 = 0;  /* No fini function detected */
    hdr->section_count               = img->section_count;
    hdr->relocation_count            = elf->relocation_count;
    hdr->import_count                = elf->import_count;
    hdr->export_count                = elf->export_count;
    hdr->dependency_count            = 0;
    hdr->section_table_offset        = img->section_table_offset;
    hdr->relocation_table_offset     = img->relocation_offset;
    hdr->import_table_offset         = img->import_offset;
    hdr->export_table_offset         = img->export_offset;
    hdr->dependency_table_offset     = 0;
    hdr->metadata_offset             = 0;
    hdr->signature_offset            = 0;
    hdr->checksum                    = 0;
    memset(&hdr->module_id, 0, sizeof(NRM_UUID));
    memset(hdr->reserved, 0, sizeof(hdr->reserved));

    /* Fill section table */
    NRM_SECTION *sec_table = (NRM_SECTION *)(img->buffer + img->section_table_offset);
    uint32_t sec_idx = 0;

    for (uint32_t i = 0; i < elf->section_count && sec_idx < img->section_count; i++) {
        Elf64_Shdr *shdr = &elf->sections[i];
        if (shdr->sh_type != SHT_PROGBITS && shdr->sh_type != SHT_NOBITS)
            continue;
        if (shdr->sh_size == 0)
            continue;

        NRM_SECTION *sec = &sec_table[sec_idx];

        /* Section name from shstrtab */
        if (elf->sections[elf->header.e_shstrndx].sh_offset > 0) {
            char *shstrtab = (char *)(elf->buffer +
                elf->sections[elf->header.e_shstrndx].sh_offset);
            strncpy(sec->name, &shstrtab[shdr->sh_name], NRM_NAME_LENGTH - 1);
        } else {
            snprintf(sec->name, NRM_NAME_LENGTH, "section_%u", sec_idx);
        }

        /* Map ELF section type to NRM section type */
        if (shdr->sh_flags & SHF_EXECINSTR)
            sec->type = NRM_SECTION_TEXT;
        else if (shdr->sh_flags & SHF_WRITE)
            sec->type = (shdr->sh_type == SHT_NOBITS) ? NRM_SECTION_BSS : NRM_SECTION_DATA;
        else
            sec->type = NRM_SECTION_RODATA;

        /* Map flags */
        sec->flags = NRM_SECTION_READ | NRM_SECTION_ALLOCATE;
        if (shdr->sh_flags & SHF_WRITE)
            sec->flags |= NRM_SECTION_WRITE;
        if (shdr->sh_flags & SHF_EXECINSTR)
            sec->flags |= NRM_SECTION_EXECUTE;

        sec->virtual_address = shdr->sh_addr;
        sec->file_size       = (shdr->sh_type == SHT_NOBITS) ? 0 : shdr->sh_size;
        sec->memory_size     = shdr->sh_size;
        sec->alignment       = shdr->sh_addralign > 0 ? shdr->sh_addralign : 1;

        /* Compute file_offset: align within section data area */
        sec->file_offset = 0;  /* Will be filled by layout pass */

        sec_idx++;
    }

    /* Copy section data into image buffer */
    sec_idx = 0;
    uint64_t data_offset = img->section_data_offset;

    for (uint32_t i = 0; i < elf->section_count && sec_idx < img->section_count; i++) {
        Elf64_Shdr *shdr = &elf->sections[i];
        if (shdr->sh_type != SHT_PROGBITS && shdr->sh_type != SHT_NOBITS)
            continue;
        if (shdr->sh_size == 0)
            continue;

        NRM_SECTION *sec = &sec_table[sec_idx];

        /* Align */
        data_offset = (data_offset + NRM_FILE_ALIGNMENT - 1) & ~(NRM_FILE_ALIGNMENT - 1);

        sec->file_offset = data_offset;

        /* Copy data (skip BSS — it's zeroed by calloc) */
        if (shdr->sh_type == SHT_PROGBITS && shdr->sh_size > 0) {
            memcpy(img->buffer + data_offset,
                   elf->buffer + shdr->sh_offset,
                   shdr->sh_size);
        }

        data_offset += shdr->sh_size;
        sec_idx++;
    }

    /* Copy relocations */
    if (elf->relocation_count > 0) {
        memcpy(img->buffer + img->relocation_offset,
               elf->relocations,
               elf->relocation_count * sizeof(NRM_RELOCATION));
    }

    /* Copy exports */
    if (elf->export_count > 0) {
        memcpy(img->buffer + img->export_offset,
               elf->exports,
               elf->export_count * sizeof(NRM_EXPORT));
    }

    /* Copy imports */
    if (elf->import_count > 0) {
        memcpy(img->buffer + img->import_offset,
               elf->imports,
               elf->import_count * sizeof(NRM_IMPORT));
    }

    /* Write to file */
    FILE *f = fopen(ctx->output_file, "wb");
    if (!f) {
        fprintf(stderr, "Error: Cannot create output file: %s\n", ctx->output_file);
        return MKNRM_ERROR_FILE_WRITE;
    }

    if (fwrite(img->buffer, 1, img->size, f) != img->size) {
        fclose(f);
        return MKNRM_ERROR_FILE_WRITE;
    }

    fclose(f);

    fprintf(stderr, "Created %s (%lu bytes)\n", ctx->output_file, (unsigned long)img->size);

    return MKNRM_SUCCESS;
}
