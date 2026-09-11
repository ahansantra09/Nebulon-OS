/*
 * elf.c - ELF parsing and conversion
 */

#include "internal.h"

MKNRM_ERROR elf_load(const char *path, MKNRM_ELF *elf)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "Error: Cannot open file: %s\n", path);
        return MKNRM_ERROR_FILE_OPEN;
    }

    fseek(f, 0, SEEK_END);
    elf->size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);

    if (elf->size < sizeof(Elf64_Ehdr)) {
        fclose(f);
        return MKNRM_ERROR_INVALID_ELF;
    }

    elf->buffer = (uint8_t *)malloc(elf->size);
    if (!elf->buffer) {
        fclose(f);
        return MKNRM_ERROR_OUT_OF_MEMORY;
    }

    if (fread(elf->buffer, 1, elf->size, f) != elf->size) {
        fclose(f);
        return MKNRM_ERROR_FILE_READ;
    }
    fclose(f);

    memcpy(elf->path, path, strlen(path) + 1);

    /* Validate ELF */
    Elf64_Ehdr *ehdr = (Elf64_Ehdr *)elf->buffer;
    if (ehdr->e_ident[EI_MAG0] != ELFMAG0 ||
        ehdr->e_ident[EI_MAG1] != ELFMAG1 ||
        ehdr->e_ident[EI_MAG2] != ELFMAG2 ||
        ehdr->e_ident[EI_MAG3] != ELFMAG3) {
        return MKNRM_ERROR_INVALID_ELF;
    }

    if (ehdr->e_machine != EM_X86_64) {
        fprintf(stderr, "Error: Only x86_64 ELF is supported\n");
        return MKNRM_ERROR_UNSUPPORTED;
    }

    memcpy(&elf->header, ehdr, sizeof(Elf64_Ehdr));

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_read_sections(MKNRM_ELF *elf)
{
    if (!elf->buffer)
        return MKNRM_ERROR_INVALID_ELF;

    elf->section_count = elf->header.e_shnum;
    elf->sections = (Elf64_Shdr *)(elf->buffer + elf->header.e_shoff);

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_read_strings(MKNRM_ELF *elf)
{
    int found = 0;

    for (uint32_t i = 0; i < elf->section_count && found < 2; i++) {
        Elf64_Shdr *sh = &elf->sections[i];
        if (sh->sh_type == SHT_STRTAB) {
            if (!elf->string_table) {
                elf->string_table = (char *)(elf->buffer + sh->sh_offset);
                elf->string_table_size = (uint32_t)sh->sh_size;
            } else {
                elf->dynamic_string_table = (char *)(elf->buffer + sh->sh_offset);
                elf->dynamic_string_table_size = (uint32_t)sh->sh_size;
            }
            found++;
        }
    }

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_read_symbols(MKNRM_ELF *elf)
{
    for (uint32_t i = 0; i < elf->section_count; i++) {
        Elf64_Shdr *sh = &elf->sections[i];

        if (sh->sh_type == SHT_SYMTAB) {
            elf->symbols = (Elf64_Sym *)(elf->buffer + sh->sh_offset);
            elf->symbol_count = (uint32_t)(sh->sh_size / sizeof(Elf64_Sym));
        }

        if (sh->sh_type == SHT_DYNSYM) {
            elf->dynamic_symbols = (Elf64_Sym *)(elf->buffer + sh->sh_offset);
            elf->dynamic_symbol_count = (uint32_t)(sh->sh_size / sizeof(Elf64_Sym));
        }
    }

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_read_relocations(MKNRM_ELF *elf)
{
    /* Count total relocations first */
    uint32_t count = 0;
    for (uint32_t i = 0; i < elf->section_count; i++) {
        Elf64_Shdr *sh = &elf->sections[i];
        if (sh->sh_type == SHT_RELA)
            count += (uint32_t)(sh->sh_size / sizeof(Elf64_Rela));
    }

    if (count == 0) {
        elf->relocation_count = 0;
        return MKNRM_SUCCESS;
    }

    elf->relocations = (NRM_RELOCATION *)calloc(count, sizeof(NRM_RELOCATION));
    if (!elf->relocations)
        return MKNRM_ERROR_OUT_OF_MEMORY;

    elf->relocation_count = 0;

    for (uint32_t i = 0; i < elf->section_count; i++) {
        Elf64_Shdr *sh = &elf->sections[i];
        if (sh->sh_type != SHT_RELA)
            continue;

        Elf64_Rela *rela = (Elf64_Rela *)(elf->buffer + sh->sh_offset);
        uint32_t rela_count = (uint32_t)(sh->sh_size / sizeof(Elf64_Rela));

        for (uint32_t j = 0; j < rela_count; j++) {
            NRM_RELOCATION *reloc = &elf->relocations[elf->relocation_count];

            reloc->offset = rela[j].r_offset;
            reloc->addend = (uint64_t)rela[j].r_addend;
            reloc->section = (uint32_t)i;

            uint32_t r_type = ELF64_R_TYPE(rela[j].r_info);

            switch (r_type) {
                case R_X86_64_64:
                    reloc->type = NRM_RELOC_ABSOLUTE64;
                    break;
                case R_X86_64_RELATIVE:
                    reloc->type = NRM_RELOC_RELATIVE64;
                    break;
                case R_X86_64_32:
                    reloc->type = NRM_RELOC_RELATIVE32;
                    break;
                case R_X86_64_IRELATIVE:
                    reloc->type = NRM_RELOC_POINTER;
                    break;
                default:
                    reloc->type = NRM_RELOC_NONE;
                    break;
            }

            elf->relocation_count++;
        }
    }

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_build_exports(MKNRM_ELF *elf)
{
    /* Count global/weak defined symbols */
    uint32_t count = 0;
    for (uint32_t i = 1; i < elf->symbol_count; i++) {
        Elf64_Sym *sym = &elf->symbols[i];

        if (sym->st_shndx == SHN_UNDEF)
            continue;

        int binding = ELF64_ST_BIND(sym->st_info);
        int type = ELF64_ST_TYPE(sym->st_info);

        if ((binding == STB_GLOBAL || binding == STB_WEAK) &&
            (type == STT_FUNC || type == STT_OBJECT || type == STT_NOTYPE))
        {
            count++;
        }
    }

    if (count == 0) {
        elf->exports = NULL;
        elf->export_count = 0;
        return MKNRM_SUCCESS;
    }

    elf->exports = (NRM_EXPORT *)calloc(count, sizeof(NRM_EXPORT));
    if (!elf->exports)
        return MKNRM_ERROR_OUT_OF_MEMORY;

    elf->export_count = 0;

    for (uint32_t i = 1; i < elf->symbol_count; i++) {
        Elf64_Sym *sym = &elf->symbols[i];

        if (sym->st_shndx == SHN_UNDEF)
            continue;

        int binding = ELF64_ST_BIND(sym->st_info);
        int type = ELF64_ST_TYPE(sym->st_info);

        if ((binding == STB_GLOBAL || binding == STB_WEAK) &&
            (type == STT_FUNC || type == STT_OBJECT || type == STT_NOTYPE))
        {
            NRM_EXPORT *exp = &elf->exports[elf->export_count];

            const char *name = elf_symbol_name(elf, sym, 0);
            if (name && name[0] != '\0') {
                strncpy(exp->symbol, name, NRM_NAME_LENGTH - 1);
            } else {
                snprintf(exp->symbol, NRM_NAME_LENGTH, "export_%u", elf->export_count);
            }

            exp->address      = sym->st_value;
            exp->size         = sym->st_size;
            exp->section_index = sym->st_shndx;
            exp->flags        = 0;

            elf->export_count++;
        }
    }

    fprintf(stderr, "  Exports: %u symbols\n", elf->export_count);

    return MKNRM_SUCCESS;
}

MKNRM_ERROR elf_build_imports(MKNRM_ELF *elf)
{
    if (!elf->symbols || elf->symbol_count == 0) {
        elf->imports = NULL;
        elf->import_count = 0;
        return MKNRM_SUCCESS;
    }

    /* Count undefined symbols (imports needed) */
    uint32_t count = 0;
    for (uint32_t i = 1; i < elf->symbol_count; i++) {
        Elf64_Sym *sym = &elf->symbols[i];
        if (sym->st_shndx == SHN_UNDEF && sym->st_name != 0) {
            /* Skip _GLOBAL_OFFSET_TABLE_ and other compiler-generated symbols */
            const char *name = elf_symbol_name(elf, sym, 0);
            if (name && name[0] != '\0' && strcmp(name, "_GLOBAL_OFFSET_TABLE_") != 0)
                count++;
        }
    }

    if (count == 0) {
        elf->imports = NULL;
        elf->import_count = 0;
        return MKNRM_SUCCESS;
    }

    elf->imports = (NRM_IMPORT *)calloc(count, sizeof(NRM_IMPORT));
    if (!elf->imports)
        return MKNRM_ERROR_OUT_OF_MEMORY;

    elf->import_count = 0;

    for (uint32_t i = 1; i < elf->symbol_count; i++) {
        Elf64_Sym *sym = &elf->symbols[i];
        if (sym->st_shndx != SHN_UNDEF || sym->st_name == 0)
            continue;

        const char *name = elf_symbol_name(elf, sym, 0);
        if (!name || name[0] == '\0')
            continue;
        if (strcmp(name, "_GLOBAL_OFFSET_TABLE_") == 0)
            continue;

        NRM_IMPORT *imp = &elf->imports[elf->import_count];

        /* Symbol name */
        strncpy(imp->symbol, name, NRM_NAME_LENGTH - 1);

        /* Library name: unknown at build time, will be resolved by loader */
        strncpy(imp->library, "unknown", NRM_NAME_LENGTH - 1);

        /* Patch offset and size will be filled by layout pass */
        imp->patch_offset = 0;
        imp->patch_size = 8;  /* x86_64 pointers are 8 bytes */
        imp->reserved = 0;

        elf->import_count++;
    }

    fprintf(stderr, "  Imports: %u symbols\n", elf->import_count);

    return MKNRM_SUCCESS;
}

const char *elf_symbol_name(MKNRM_ELF *elf, Elf64_Sym *sym, int dynamic)
{
    char *strtab;
    if (dynamic && elf->dynamic_string_table)
        strtab = elf->dynamic_string_table;
    else
        strtab = elf->string_table;

    if (!strtab)
        return "";

    return &strtab[sym->st_name];
}
