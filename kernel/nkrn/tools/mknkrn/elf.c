/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * elf.c
 *
 * Purpose:
 * ELF parsing for mknkrn.
 *
 * ============================================================
 */

#include "internal.h"
#include "memory.h"


MKNKRN_ERROR
elf_load(
    const char *path,
    MKNKRN_ELF *image
)
{
    FILE *file;
    long file_size;

    if(path == NULL || image == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    memset(image, 0, sizeof(MKNKRN_ELF));

    strncpy(image->path, path, MKNKRN_MAX_PATH_LENGTH - 1);

    file = fopen(path, "rb");
    if(file == NULL)
    {
        return MKNKRN_ERROR_FILE_OPEN;
    }

    fseek(file, 0, SEEK_END);
    file_size = ftell(file);
    fseek(file, 0, SEEK_SET);

    if(file_size <= 0)
    {
        fclose(file);
        return MKNKRN_ERROR_FILE_READ;
    }

    image->size = (size_t)file_size;
    image->buffer = MKNKRN_MALLOC(image->size);

    if(image->buffer == NULL)
    {
        fclose(file);
        return MKNKRN_ERROR_OUT_OF_MEMORY;
    }

    if(fread(image->buffer, 1, image->size, file) != image->size)
    {
        MKNKRN_FREE(image->buffer);
        image->buffer = NULL;
        fclose(file);
        return MKNKRN_ERROR_FILE_READ;
    }

    fclose(file);

    memcpy(&image->header, image->buffer, sizeof(Elf64_Ehdr));

    if(memcmp(image->header.e_ident, ELFMAG, SELFMAG) != 0)
    {
        MKNKRN_FREE(image->buffer);
        image->buffer = NULL;
        return MKNKRN_ERROR_INVALID_ELF;
    }

    if(image->header.e_machine != EM_X86_64)
    {
        MKNKRN_FREE(image->buffer);
        image->buffer = NULL;
        return MKNKRN_ERROR_UNSUPPORTED;
    }

    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_read_sections(
    MKNKRN_ELF *image
)
{
    if(image == NULL || image->buffer == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    image->section_count = image->header.e_shnum;

    if(image->section_count == 0)
    {
        return MKNKRN_SUCCESS;
    }

    uint8_t *base = (uint8_t *)image->buffer;

    image->sections =
        (Elf64_Shdr *)(
            base + image->header.e_shoff
        );

    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_read_symbols(
    MKNKRN_ELF *image
)
{
    if(image == NULL || image->sections == NULL)
    {
        return MKNKRN_SUCCESS;
    }

    for(uint32_t i = 0; i < image->section_count; i++)
    {
        Elf64_Shdr *shdr = &image->sections[i];

        if(shdr->sh_type == SHT_SYMTAB)
        {
            uint8_t *base = (uint8_t *)image->buffer;

            image->symbols =
                (Elf64_Sym *)(base + shdr->sh_offset);

            image->symbol_count =
                shdr->sh_size / shdr->sh_entsize;
        }
        else if(shdr->sh_type == SHT_DYNSYM)
        {
            uint8_t *base = (uint8_t *)image->buffer;

            image->dynamic_symbols =
                (Elf64_Sym *)(base + shdr->sh_offset);

            image->dynamic_symbol_count =
                shdr->sh_size / shdr->sh_entsize;
        }
    }

    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_read_strings(
    MKNKRN_ELF *image
)
{
    if(image == NULL || image->sections == NULL)
    {
        return MKNKRN_SUCCESS;
    }

    for(uint32_t i = 0; i < image->section_count; i++)
    {
        Elf64_Shdr *shdr = &image->sections[i];

        if(shdr->sh_type == SHT_STRTAB)
        {
            uint8_t *base = (uint8_t *)image->buffer;

            if(image->string_table == NULL)
            {
                image->string_table =
                    (char *)(base + shdr->sh_offset);

                image->string_table_size = shdr->sh_size;
            }
            else
            {
                image->dynamic_string_table =
                    (char *)(base + shdr->sh_offset);

                image->dynamic_string_table_size = shdr->sh_size;
            }
        }
    }

    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_read_relocations(
    MKNKRN_ELF *image
)
{
    if(image == NULL || image->sections == NULL)
    {
        return MKNKRN_SUCCESS;
    }

    uint32_t total = 0;

    for(uint32_t i = 0; i < image->section_count; i++)
    {
        Elf64_Shdr *shdr = &image->sections[i];

        if(shdr->sh_type == SHT_RELA)
        {
            total += shdr->sh_size / sizeof(Elf64_Rela);
        }
    }

    if(total == 0)
    {
        return MKNKRN_SUCCESS;
    }

    image->relocations =
        MKNKRN_MALLOC(total * sizeof(NKRN_RELOCATION));

    if(image->relocations == NULL)
    {
        return MKNKRN_ERROR_OUT_OF_MEMORY;
    }

    uint32_t idx = 0;

    for(uint32_t i = 0; i < image->section_count; i++)
    {
        Elf64_Shdr *shdr = &image->sections[i];

        if(shdr->sh_type == SHT_RELA)
        {
            uint8_t *base = (uint8_t *)image->buffer;
            Elf64_Rela *rela =
                (Elf64_Rela *)(base + shdr->sh_offset);

            uint32_t count =
                shdr->sh_size / sizeof(Elf64_Rela);

            for(uint32_t j = 0; j < count; j++)
            {
                image->relocations[idx].offset = rela[j].r_offset;
                image->relocations[idx].addend = rela[j].r_addend;

                uint32_t type = ELF64_R_TYPE(rela[j].r_info);

                switch(type)
                {
                    case R_X86_64_64:
                        image->relocations[idx].type = NKRN_RELOC_ABSOLUTE64;
                        break;
                    case R_X86_64_RELATIVE:
                        image->relocations[idx].type = NKRN_RELOC_RELATIVE64;
                        break;
                    case R_X86_64_32:
                        image->relocations[idx].type = NKRN_RELOC_RELATIVE32;
                        break;
                    case R_X86_64_IRELATIVE:
                        image->relocations[idx].type = NKRN_RELOC_POINTER;
                        break;
                    default:
                        image->relocations[idx].type = NKRN_RELOC_NONE;
                        break;
                }

                idx++;
            }
        }
    }

    image->relocation_count = idx;

    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_build_imports(
    MKNKRN_ELF *image
)
{
    (void)image;
    return MKNKRN_SUCCESS;
}


MKNKRN_ERROR
elf_build_exports(
    MKNKRN_ELF *image
)
{
    (void)image;
    return MKNKRN_SUCCESS;
}


const char *
elf_symbol_name(
    MKNKRN_ELF *image,
    Elf64_Sym *symbol,
    int dynamic
)
{
    if(image == NULL || symbol == NULL)
    {
        return "";
    }

    char *strtab = dynamic ?
        image->dynamic_string_table :
        image->string_table;

    if(strtab == NULL)
    {
        return "";
    }

    return &strtab[symbol->st_name];
}
