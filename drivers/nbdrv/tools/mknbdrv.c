/**
 * mknbdrv - Nebulon Driver Packager
 *
 * Converts an ELF shared library (.so / .nbdrv) into the nbdrv v2.0 format.
 * Reads ELF section headers, builds import/export directories, and writes
 * a properly formatted .nbdrv file with CRC32 integrity check.
 *
 * Usage: mknbdrv -i input.elf -o output.nbdrv [options]
 *   --name <name>         Driver name
 *   --version <maj.min.p> Driver version
 *   --vendor <name>       Vendor name
 *   --description <text>  Driver description
 *   --dependency <name>   Add dependency (repeatable)
 *   --flag <flag>         Add flag: pnp, power, boot, system, auto
 *   --verbose             Verbose output
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include "../include/nbdrv_format.h"
#include "../include/nbdrv_common.h"

/* Local limits */
#define MKNBDRV_MAX_EXPORTS  64
#define MKNBDRV_MAX_IMPORTS  32

/* ================================================================
 *  ELF definitions (minimal, just enough to parse)
 * ================================================================ */

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} Elf64_Shdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym;

#define SHT_PROGBITS   1
#define SHT_STRTAB     3
#define SHT_RELA       4
#define SHT_NOBITS     8
#define SHT_REL        9
#define SHT_DYNSYM     11
#define SHT_INIT_ARRAY 14
#define SHT_FINI_ARRAY 15

#define SHF_WRITE      0x1
#define SHF_ALLOC      0x2
#define SHF_EXECINSTR  0x4

#define ELF64_ST_BIND(i)   ((i) >> 4)
#define ELF64_ST_TYPE(i)   ((i) & 0xf)
#define STT_FUNC    2
#define STT_OBJECT  1
#define STT_NOTYPE  0
#define STB_GLOBAL  1
#define STB_WEAK    2

/* ================================================================
 *  CRC32 (IEEE 802.3)
 * ================================================================ */

static uint32_t crc32_table[256];
static int crc32_table_ready = 0;

static void crc32_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc32_table[i] = c;
    }
    crc32_table_ready = 1;
}

static uint32_t crc32_compute(const void *data, uint32_t size) {
    if (!crc32_table_ready) crc32_init();
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < size; i++)
        crc = crc32_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

/* ================================================================
 *  Memory management
 * ================================================================ */

static void *read_file(const char *path, uint64_t *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Error: cannot open '%s': %s\n", path, strerror(errno)); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    void *buf = malloc(sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *out_size = (uint64_t)sz;
    return buf;
}

static int write_file(const char *path, const void *data, uint64_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "Error: cannot create '%s': %s\n", path, strerror(errno)); return -1; }
    if (fwrite(data, 1, (size_t)size, f) != (size_t)size) { fclose(f); return -1; }
    fclose(f);
    return 0;
}

/* ================================================================
 *  ELF parsing helpers
 * ================================================================ */

static const char *elf_strtab(const uint8_t *data, uint64_t offset, uint64_t shoff, uint16_t shnum, uint16_t shstrndx) {
    if (shstrndx >= shnum) return "";
    const Elf64_Shdr *shdrs = (const Elf64_Shdr *)(data + shoff);
    const Elf64_Shdr *strtab = &shdrs[shstrndx];
    return (const char *)(data + strtab->sh_offset + offset);
}

static const Elf64_Shdr *elf_find_section(const uint8_t *data, uint64_t shoff, uint16_t shnum, uint16_t shstrndx, const char *name) {
    const Elf64_Shdr *shdrs = (const Elf64_Shdr *)(data + shoff);
    for (uint16_t i = 0; i < shnum; i++) {
        const char *sname = elf_strtab(data, shdrs[i].sh_name, shoff, shnum, shstrndx);
        if (strcmp(sname, name) == 0) return &shdrs[i];
    }
    return NULL;
}

/* ================================================================
 *  Build nbdrv from ELF
 * ================================================================ */

typedef struct {
    /* Section data */
    uint8_t  *text_data;     uint32_t text_size;
    uint8_t  *data_data;     uint32_t data_size;
    uint8_t  *rodata_data;   uint32_t rodata_size;
    uint32_t  bss_size;

    /* Symbols */
    struct { char name[48]; uint64_t rva; uint32_t size; int is_func; } *exports;
    uint32_t num_exports;

    struct { char name[48]; uint16_t ordinal; } *imports;
    uint32_t num_imports;

    /* Info */
    char      driver_name[64];
    uint32_t  version_major, version_minor, version_patch;
    char      vendor[64];
    char      description[128];
    char      dependencies[8][64];
    uint32_t  dependency_count;
    uint32_t  flags;
    int       verbose;
} NbDrvBuilder;

static void safe_copy(char *dst, uint32_t dst_size, const char *src) {
    uint32_t len = (uint32_t)strlen(src);
    if (len >= dst_size) len = dst_size - 1;
    memcpy(dst, src, len);
    dst[len] = 0;
}

static int builder_add_export(NbDrvBuilder *b, const char *name, uint64_t rva, uint32_t size, int is_func) {
    if (b->num_exports >= MKNBDRV_MAX_EXPORTS) return -1;
    int idx = b->num_exports++;
    safe_copy(b->exports[idx].name, 48, name);
    b->exports[idx].rva = rva;
    b->exports[idx].size = size;
    b->exports[idx].is_func = is_func;
    return 0;
}

static int builder_add_import(NbDrvBuilder *b, const char *name) {
    if (b->num_imports >= MKNBDRV_MAX_IMPORTS) return -1;
    /* Check for duplicate */
    for (uint32_t i = 0; i < b->num_imports; i++)
        if (strcmp(b->imports[i].name, name) == 0) return 0;
    int idx = b->num_imports++;
    safe_copy(b->imports[idx].name, 48, name);
    b->imports[idx].ordinal = (uint16_t)(idx + 1);
    return 0;
}

static int build_nbdrv(const char *input_path, const char *output_path, NbDrvBuilder *builder) {
    uint64_t file_size = 0;
    uint8_t *elf = (uint8_t *)read_file(input_path, &file_size);
    if (!elf) return 1;

    /* Parse ELF header */
    if (file_size < sizeof(Elf64_Ehdr)) {
        fprintf(stderr, "Error: file too small for ELF header\n");
        free(elf); return 1;
    }
    const Elf64_Ehdr *ehdr = (const Elf64_Ehdr *)elf;
    if (memcmp(ehdr->e_ident, "\x7f\x45\x4c\x46", 4) != 0) {
        fprintf(stderr, "Error: not an ELF file\n");
        free(elf); return 1;
    }
    if (ehdr->e_ident[4] != 2) { /* 64-bit */
        fprintf(stderr, "Error: not a 64-bit ELF\n");
        free(elf); return 1;
    }

    uint64_t shoff = ehdr->e_shoff;
    uint16_t shnum = ehdr->e_shnum;
    uint16_t shstrndx = ehdr->e_shstrndx;

    if (builder->verbose)
        printf("ELF: %u sections, shoff=%lu\n", shnum, (unsigned long)shoff);

    /* Find key sections */
    const Elf64_Shdr *sh_text = elf_find_section(elf, shoff, shnum, shstrndx, ".text");
    const Elf64_Shdr *sh_data = elf_find_section(elf, shoff, shnum, shstrndx, ".data");
    const Elf64_Shdr *sh_rodata = elf_find_section(elf, shoff, shnum, shstrndx, ".rodata");
    const Elf64_Shdr *sh_bss = elf_find_section(elf, shoff, shnum, shstrndx, ".bss");
    const Elf64_Shdr *sh_dynsym = elf_find_section(elf, shoff, shnum, shstrndx, ".dynsym");
    const Elf64_Shdr *sh_dynstr = elf_find_section(elf, shoff, shnum, shstrndx, ".dynstr");
    const Elf64_Shdr *sh_init = elf_find_section(elf, shoff, shnum, shstrndx, ".init_array");
    (void)sh_init;
    const Elf64_Shdr *sh_fini = elf_find_section(elf, shoff, shnum, shstrndx, ".fini_array");
    (void)sh_fini;

    if (!sh_text) { fprintf(stderr, "Error: no .text section\n"); free(elf); return 1; }

    /* Extract section data */
    builder->text_data = elf + sh_text->sh_offset;
    builder->text_size = (uint32_t)sh_text->sh_size;
    if (sh_data) { builder->data_data = elf + sh_data->sh_offset; builder->data_size = (uint32_t)sh_data->sh_size; }
    if (sh_rodata) { builder->rodata_data = elf + sh_rodata->sh_offset; builder->rodata_size = (uint32_t)sh_rodata->sh_size; }
    if (sh_bss) builder->bss_size = (uint32_t)sh_bss->sh_size;

    if (builder->verbose)
        printf(".text=%u .data=%u .rodata=%u .bss=%u\n",
               builder->text_size, builder->data_size, builder->rodata_size, builder->bss_size);

    /* Parse dynamic symbols for exports and imports */
    if (sh_dynsym && sh_dynstr) {
        const Elf64_Sym *syms = (const Elf64_Sym *)(elf + sh_dynsym->sh_offset);
        uint32_t num_syms = (uint32_t)(sh_dynsym->sh_size / sizeof(Elf64_Sym));
        const char *strtab = (const char *)(elf + sh_dynstr->sh_offset);

        for (uint32_t i = 1; i < num_syms; i++) {
            if (syms[i].st_shndx == 0) continue; /* undefined = import */
            const char *name = strtab + syms[i].st_name;
            if (name[0] == 0) continue;

            int bind = ELF64_ST_BIND(syms[i].st_info);
            int type = ELF64_ST_TYPE(syms[i].st_info);

            if (syms[i].st_shndx != 0 && (bind == STB_GLOBAL || bind == STB_WEAK)) {
                /* Export */
                uint64_t rva = syms[i].st_value;
                /* Convert ELF virtual address to section-relative RVA */
                if (sh_text && syms[i].st_value >= sh_text->sh_addr &&
                    syms[i].st_value < sh_text->sh_addr + sh_text->sh_size) {
                    rva = syms[i].st_value - sh_text->sh_addr;
                }
                builder_add_export(builder, name, rva, (uint32_t)syms[i].st_size,
                                   (type == STT_FUNC) ? 1 : 0);
            }
        }

        /* Find imports (undefined symbols) */
        for (uint32_t i = 1; i < num_syms; i++) {
            if (syms[i].st_shndx != 0) continue;
            const char *name = strtab + syms[i].st_name;
            if (name[0] == 0) continue;
            builder_add_import(builder, name);
        }
    }

    if (builder->verbose)
        printf("Exports: %u, Imports: %u\n", builder->num_exports, builder->num_imports);

    /* ============================================================
     *  Build the nbdrv file
     * ============================================================ */

    /* Calculate layout */
    uint32_t hdr_size = sizeof(NBDRV_FILE_HEADER);
    uint32_t sec_tbl_size = sizeof(NBDRV_SECTION_ENTRY) * NBDRV_MAX_SECTIONS;
    uint32_t imp_dir_size = sizeof(NBDRV_IMPORT_ENTRY) * builder->num_imports;
    uint32_t exp_dir_size = sizeof(NBDRV_EXPORT_ENTRY) * builder->num_exports;
    uint32_t dbg_dir_size = sizeof(NBDRV_DEBUG_ENTRY) * 1;
    uint32_t res_dir_size = 0;
    uint32_t reloc_tbl_size = 0;

    /* Info block */
    NBDRV_INFO_BLOCK info;
    memset(&info, 0, sizeof(info));
    info.magic = NBDRV_INFO_MAGIC;
    info.size = sizeof(NBDRV_INFO_BLOCK);
    safe_copy(info.driver_name, 64, builder->driver_name);
    info.version_major = builder->version_major;
    info.version_minor = builder->version_minor;
    info.version_patch = builder->version_patch;
    safe_copy(info.vendor, 64, builder->vendor);
    safe_copy(info.description, 128, builder->description);
    info.abi_version_major = NBDRV_ABI_VERSION_MAJOR;
    info.abi_version_minor = NBDRV_ABI_VERSION_MINOR;
    info.dependency_count = builder->dependency_count;
    for (uint32_t i = 0; i < builder->dependency_count && i < NBDRV_MAX_DEPENDENCIES; i++)
        safe_copy(info.dependencies[i], 64, builder->dependencies[i]);
    info.flags = builder->flags;
    info.checksum = crc32_compute(&info, sizeof(info) - 4);

    /* Layout offsets:
     * [0, hdr_size)                          - file header
     * [hdr_size, hdr_size+sec_tbl_size)      - section table
     * [...+imp_dir_size)                     - import directory
     * [...+exp_dir_size)                     - export directory
     * [...+dbg_dir_size)                     - debug directory
     * [...+res_dir_size)                     - resource directory
     * [...+reloc_tbl_size)                   - relocation table
     * then: .rdata (with info block)
     * then: .text
     * then: .data
     * then: .bss (no raw data)
     */

    uint32_t sec_tbl_off = hdr_size;
    uint32_t imp_dir_off = sec_tbl_off + sec_tbl_size;
    uint32_t exp_dir_off = imp_dir_off + imp_dir_size;
    uint32_t dbg_dir_off = exp_dir_off + exp_dir_size;
    uint32_t res_dir_off = dbg_dir_off + dbg_dir_size;
    uint32_t reloc_tbl_off = res_dir_off + res_dir_size;
    uint32_t headers_end = NBDRV_ALIGN_16(reloc_tbl_off + reloc_tbl_size);

    /* Data sections follow headers at 16-byte alignment */
    uint32_t rodata_off = headers_end;
    uint32_t rodata_raw = builder->rodata_size + sizeof(NBDRV_INFO_BLOCK);
    rodata_raw = NBDRV_ALIGN_16(rodata_raw);

    uint32_t text_off = rodata_off + rodata_raw;
    uint32_t text_raw = NBDRV_ALIGN_16(builder->text_size);

    uint32_t data_off = text_off + text_raw;
    uint32_t data_raw = NBDRV_ALIGN_16(builder->data_size);

    uint32_t total_size = data_off + data_raw;
    if (builder->bss_size > 0) {
        /* BSS doesn't occupy file space, just virtual */
    }

    if (builder->verbose)
        printf("Layout: hdr=%u sec=%u imp=%u exp=%u dbg=%u -> rodata=%u text=%u data=%u total=%u\n",
               hdr_size, sec_tbl_size, imp_dir_size, exp_dir_size, dbg_dir_size,
               rodata_raw, text_raw, data_raw, total_size);

    /* Build file header */
    NBDRV_FILE_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = NBDRV_MAGIC;
    hdr.format_version_major = NBDRV_FORMAT_VERSION_MAJOR;
    hdr.format_version_minor = NBDRV_FORMAT_VERSION_MINOR;
    hdr.header_size = hdr_size;
    hdr.machine = NBDRV_MACHINE_X86_64;
    hdr.flags = (uint16_t)builder->flags;
    hdr.num_sections = 3; /* .text, .data, .rdata */
    hdr.num_imports = builder->num_imports;
    hdr.num_import_functions = builder->num_imports;
    hdr.num_exports = builder->num_exports;
    hdr.num_resources = 0;
    hdr.num_relocations = 0;
    hdr.timestamp = (uint64_t)time(NULL);
    hdr.driver_id = crc32_compute(builder->driver_name, (uint32_t)strlen(builder->driver_name));

    hdr.section_table_offset = sec_tbl_off;
    hdr.section_table_size = sec_tbl_size;
    hdr.import_directory_offset = imp_dir_off;
    hdr.import_directory_size = imp_dir_size;
    hdr.export_directory_offset = exp_dir_off;
    hdr.export_directory_size = exp_dir_size;
    hdr.debug_directory_offset = dbg_dir_off;
    hdr.debug_directory_size = dbg_dir_size;
    hdr.resource_directory_offset = res_dir_off;
    hdr.resource_directory_size = res_dir_size;
    hdr.relocation_table_offset = reloc_tbl_off;
    hdr.relocation_table_size = reloc_tbl_size;

    hdr.entry_point_rva = 0; /* Will be resolved at load time */
    hdr.info_block_rva = rodata_off; /* Info block is first in .rdata */
    hdr.file_size = total_size;

    /* Build section table */
    NBDRV_SECTION_ENTRY sec_text, sec_data, sec_rdata;
    memset(&sec_text, 0, sizeof(sec_text));
    memset(&sec_data, 0, sizeof(sec_data));
    memset(&sec_rdata, 0, sizeof(sec_rdata));

    /* .text */
    safe_copy(sec_text.name, 8, ".text");
    sec_text.virtual_size = builder->text_size;
    sec_text.virtual_address = 0x1000; /* Base RVA */
    sec_text.raw_data_size = text_raw;
    sec_text.raw_data_offset = text_off;
    sec_text.characteristics = NBDRV_SEC_CODE | NBDRV_SEC_READ | NBDRV_SEC_EXECUTE;

    /* .data */
    safe_copy(sec_data.name, 8, ".data");
    sec_data.virtual_size = builder->data_size;
    sec_data.virtual_address = 0x1000 + text_raw;
    sec_data.raw_data_size = data_raw;
    sec_data.raw_data_offset = data_off;
    sec_data.characteristics = NBDRV_SEC_INITIALIZED | NBDRV_SEC_READ | NBDRV_SEC_WRITE;

    /* .rdata */
    safe_copy(sec_rdata.name, 8, ".rdata");
    sec_rdata.virtual_size = rodata_raw;
    sec_rdata.virtual_address = 0x1000 + text_raw + data_raw;
    sec_rdata.raw_data_size = rodata_raw;
    sec_rdata.raw_data_offset = rodata_off;
    sec_rdata.characteristics = NBDRV_SEC_INITIALIZED | NBDRV_SEC_READ;

    /* Build import directory */
    NBDRV_IMPORT_ENTRY *imp_entries = NULL;
    if (builder->num_imports > 0) {
        imp_entries = calloc(builder->num_imports, sizeof(NBDRV_IMPORT_ENTRY));
        for (uint32_t i = 0; i < builder->num_imports; i++) {
            safe_copy(imp_entries[i].dll_name, 64, builder->imports[i].name);
            imp_entries[i].num_functions = 1;
        }
    }

    /* Build export directory */
    NBDRV_EXPORT_ENTRY *exp_entries = NULL;
    if (builder->num_exports > 0) {
        exp_entries = calloc(builder->num_exports, sizeof(NBDRV_EXPORT_ENTRY));
        for (uint32_t i = 0; i < builder->num_exports; i++) {
            safe_copy(exp_entries[i].name, 48, builder->exports[i].name);
            exp_entries[i].ordinal = (uint16_t)(i + 1);
            exp_entries[i].rva = builder->exports[i].rva;
        }
    }

    /* Debug directory (single entry) */
    NBDRV_DEBUG_ENTRY dbg_entry;
    memset(&dbg_entry, 0, sizeof(dbg_entry));
    dbg_entry.type = NBDRV_DEBUG_MISC;
    dbg_entry.time_date_stamp = (uint32_t)time(NULL);

    /* Compute checksum */
    hdr.checksum_size = total_size;
    hdr.checksum = 0;
    {
        /* Build the file in memory */
        uint8_t *file_buf = calloc(1, total_size);
        if (!file_buf) { fprintf(stderr, "Error: out of memory\n"); free(elf); return 1; }

        /* Write headers */
        memcpy(file_buf + sec_tbl_off, &sec_text, sizeof(sec_text));
        memcpy(file_buf + sec_tbl_off + sizeof(sec_text), &sec_data, sizeof(sec_data));
        memcpy(file_buf + sec_tbl_off + sizeof(sec_text) + sizeof(sec_data), &sec_rdata, sizeof(sec_rdata));
        if (imp_entries)
            memcpy(file_buf + imp_dir_off, imp_entries, imp_dir_size);
        if (exp_entries)
            memcpy(file_buf + exp_dir_off, exp_entries, exp_dir_size);
        memcpy(file_buf + dbg_dir_off, &dbg_entry, sizeof(dbg_entry));

        /* Write .rdata: info block + rodata */
        memcpy(file_buf + rodata_off, &info, sizeof(info));
        if (builder->rodata_data)
            memcpy(file_buf + rodata_off + sizeof(info), builder->rodata_data, builder->rodata_size);

        /* Write .text */
        if (builder->text_data)
            memcpy(file_buf + text_off, builder->text_data, builder->text_size);

        /* Write .data */
        if (builder->data_data)
            memcpy(file_buf + data_off, builder->data_data, builder->data_size);

        /* Compute CRC32 over everything except checksum field */
        hdr.checksum = 0;
        memcpy(file_buf, &hdr, sizeof(hdr));

        /* CRC32 covers the whole file */
        hdr.checksum = crc32_compute(file_buf, total_size);
        memcpy(file_buf, &hdr, sizeof(hdr));

        /* Write to disk */
        if (write_file(output_path, file_buf, total_size) != 0) {
            free(file_buf); free(elf); free(imp_entries); free(exp_entries);
            return 1;
        }

        free(file_buf);
    }

    printf("mknbdrv: %s -> %s (%u bytes, %u exports, %u imports)\n",
           input_path, output_path, total_size, builder->num_exports, builder->num_imports);

    free(elf);
    free(imp_entries);
    free(exp_entries);
    return 0;
}

/* ================================================================
 *  Main
 * ================================================================ */

static void usage(const char *prog) {
    fprintf(stderr, "Usage: %s -i input.elf -o output.nbdrv [options]\n", prog);
    fprintf(stderr, "  --name <name>         Driver name\n");
    fprintf(stderr, "  --version <maj.min.p> Driver version (default: 1.0.0)\n");
    fprintf(stderr, "  --vendor <name>       Vendor name\n");
    fprintf(stderr, "  --description <text>  Driver description\n");
    fprintf(stderr, "  --dependency <name>   Add dependency (repeatable)\n");
    fprintf(stderr, "  --flag <flag>         pnp|power|boot|system|auto|legacy|dynamic\n");
    fprintf(stderr, "  --verbose             Verbose output\n");
}

int main(int argc, char **argv) {
    const char *input = NULL, *output = NULL;
    NbDrvBuilder builder;
    memset(&builder, 0, sizeof(builder));
    builder.exports = calloc(MKNBDRV_MAX_EXPORTS, sizeof(builder.exports[0]));
    builder.imports = calloc(MKNBDRV_MAX_IMPORTS, sizeof(builder.imports[0]));
    if (!builder.exports || !builder.imports) { fprintf(stderr, "Out of memory\n"); return 1; }
    safe_copy(builder.driver_name, 64, "unknown");
    safe_copy(builder.vendor, 64, "Nebulon-OS");
    builder.version_major = 1;
    builder.version_minor = 0;
    builder.version_patch = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) input = argv[++i];
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) output = argv[++i];
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) safe_copy(builder.driver_name, 64, argv[++i]);
        else if (strcmp(argv[i], "--version") == 0 && i + 1 < argc) {
            i++;
            sscanf(argv[i], "%u.%u.%u", &builder.version_major, &builder.version_minor, &builder.version_patch);
        }
        else if (strcmp(argv[i], "--vendor") == 0 && i + 1 < argc) safe_copy(builder.vendor, 64, argv[++i]);
        else if (strcmp(argv[i], "--description") == 0 && i + 1 < argc) safe_copy(builder.description, 128, argv[++i]);
        else if (strcmp(argv[i], "--dependency") == 0 && i + 1 < argc) {
            if (builder.dependency_count < NBDRV_MAX_DEPENDENCIES)
                safe_copy(builder.dependencies[builder.dependency_count], 64, argv[++i]);
        }
        else if (strcmp(argv[i], "--flag") == 0 && i + 1 < argc) {
            i++;
            if (strcmp(argv[i], "pnp") == 0) builder.flags |= NBDRV_FLAG_PNP;
            else if (strcmp(argv[i], "power") == 0) builder.flags |= NBDRV_FLAG_POWER_MGMT;
            else if (strcmp(argv[i], "boot") == 0) builder.flags |= NBDRV_FLAG_BOOT_DRIVER;
            else if (strcmp(argv[i], "system") == 0) builder.flags |= NBDRV_FLAG_SYSTEM_DRIVER;
            else if (strcmp(argv[i], "auto") == 0) builder.flags |= NBDRV_FLAG_AUTO_START;
            else if (strcmp(argv[i], "legacy") == 0) builder.flags |= NBDRV_FLAG_LEGACY;
            else if (strcmp(argv[i], "dynamic") == 0) builder.flags |= NBDRV_FLAG_DYNAMIC_UNLOAD;
            else fprintf(stderr, "Warning: unknown flag '%s'\n", argv[i]);
        }
        else if (strcmp(argv[i], "--verbose") == 0) builder.verbose = 1;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); usage(argv[0]); return 1; }
    }

    if (!input || !output) { usage(argv[0]); return 1; }

    return build_nbdrv(input, output, &builder);
}
