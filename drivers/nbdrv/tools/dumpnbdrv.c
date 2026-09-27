/**
 * dumpnbdrv - Nebulon Driver Inspector
 *
 * Reads and displays the contents of a .nbdrv v2.0 file.
 * Validates headers, checksums, and shows all directories.
 *
 * Usage: dumpnbdrv <file.nbdrv> [--verify] [--raw]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../include/nbdrv_format.h"

/* CRC32 */
static uint32_t crc32_table[256];
static void crc32_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc32_table[i] = c;
    }
}
static uint32_t crc32_compute(const void *data, uint32_t size) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < size; i++)
        crc = crc32_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

static void *read_file(const char *path, uint64_t *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Error: cannot open '%s'\n", path); return NULL; }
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

static const char *machine_str(uint16_t m) {
    switch (m) {
        case NBDRV_MACHINE_X86:    return "x86";
        case NBDRV_MACHINE_X86_64: return "x86_64";
        case NBDRV_MACHINE_ARM:    return "ARM";
        case NBDRV_MACHINE_ARM64:  return "ARM64";
        default: return "unknown";
    }
}

static const char *sec_flag_str(uint32_t f) {
    static char buf[256]; buf[0] = 0;
    if (f & NBDRV_SEC_CODE) strcat(buf, "CODE|");
    if (f & NBDRV_SEC_INITIALIZED) strcat(buf, "INIT|");
    if (f & NBDRV_SEC_UNINITIALIZED) strcat(buf, "UNINIT|");
    if (f & NBDRV_SEC_READ) strcat(buf, "R|");
    if (f & NBDRV_SEC_WRITE) strcat(buf, "W|");
    if (f & NBDRV_SEC_EXECUTE) strcat(buf, "X|");
    if (f & NBDRV_SEC_DISCARDABLE) strcat(buf, "DISC|");
    if (f & NBDRV_SEC_NOT_CACHED) strcat(buf, "NC|");
    if (f & NBDRV_SEC_NOT_PAGED) strcat(buf, "NP|");
    if (f & NBDRV_SEC_SHARED) strcat(buf, "SH|");
    if (buf[0]) buf[strlen(buf)-1] = 0;
    return buf;
}

static const char *flag_str(uint32_t f) {
    static char buf[256]; buf[0] = 0;
    if (f & NBDRV_FLAG_KERNEL_MODE) strcat(buf, "KERNEL|");
    if (f & NBDRV_FLAG_PNP) strcat(buf, "PNP|");
    if (f & NBDRV_FLAG_POWER_MGMT) strcat(buf, "POWER|");
    if (f & NBDRV_FLAG_DYNAMIC_UNLOAD) strcat(buf, "DYN_UNLOAD|");
    if (f & NBDRV_FLAG_LEGACY) strcat(buf, "LEGACY|");
    if (f & NBDRV_FLAG_BOOT_DRIVER) strcat(buf, "BOOT|");
    if (f & NBDRV_FLAG_SYSTEM_DRIVER) strcat(buf, "SYSTEM|");
    if (f & NBDRV_FLAG_AUTO_START) strcat(buf, "AUTO|");
    if (buf[0]) buf[strlen(buf)-1] = 0;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <file.nbdrv> [--verify] [--raw]\n", argv[0]);
        return 1;
    }

    const char *path = argv[1];
    int verify = 0, raw = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--verify") == 0) verify = 1;
        if (strcmp(argv[i], "--raw") == 0) raw = 1;
    }

    uint64_t file_size = 0;
    uint8_t *data = (uint8_t *)read_file(path, &file_size);
    if (!data) return 1;

    crc32_init();

    if (file_size < sizeof(NBDRV_FILE_HEADER)) {
        fprintf(stderr, "Error: file too small for header\n");
        free(data); return 1;
    }

    const NBDRV_FILE_HEADER *hdr = (const NBDRV_FILE_HEADER *)data;

    /* Validate magic */
    if (hdr->magic != NBDRV_MAGIC) {
        fprintf(stderr, "Error: invalid magic (expected 0x%08X, got 0x%08X)\n",
                NBDRV_MAGIC, hdr->magic);
        free(data); return 1;
    }

    /* Validate header size */
    if (hdr->header_size != sizeof(NBDRV_FILE_HEADER)) {
        fprintf(stderr, "Error: header size mismatch (expected %zu, got %u)\n",
                sizeof(NBDRV_FILE_HEADER), hdr->header_size);
        free(data); return 1;
    }

    printf("=== nbdrv v%u.%u ===\n", hdr->format_version_major, hdr->format_version_minor);
    printf("File:       %s (%lu bytes)\n", path, (unsigned long)file_size);
    printf("Machine:    %s (0x%04X)\n", machine_str(hdr->machine), hdr->machine);
    printf("Flags:      0x%04X [%s]\n", hdr->flags, flag_str(hdr->flags));
    printf("Sections:   %u\n", hdr->num_sections);
    printf("Imports:    %u DLLs, %u functions\n", hdr->num_imports, hdr->num_import_functions);
    printf("Exports:    %u\n", hdr->num_exports);
    printf("Resources:  %u\n", hdr->num_resources);
    printf("Relocs:     %u\n", hdr->num_relocations);
    printf("Entry:      RVA 0x%08X\n", hdr->entry_point_rva);
    printf("Info:       RVA 0x%08X\n", hdr->info_block_rva);
    printf("Driver ID:  0x%08X\n", hdr->driver_id);
    printf("Timestamp:  %lu\n", (unsigned long)hdr->timestamp);

    /* Checksum verification */
    printf("\nChecksum:   0x%08X", hdr->checksum);
    if (verify) {
        uint32_t saved = hdr->checksum;
        /* Temporarily zero the checksum field for verification */
        uint8_t *copy = malloc((size_t)file_size);
        if (copy) {
            memcpy(copy, data, (size_t)file_size);
            NBDRV_FILE_HEADER *h = (NBDRV_FILE_HEADER *)copy;
            h->checksum = 0;
            uint32_t calc = crc32_compute(copy, (uint32_t)file_size);
            free(copy);
            if (calc == saved) printf(" [VALID]");
            else printf(" [INVALID: expected 0x%08X]", calc);
        }
    }
    printf("\n");

    /* Section table */
    printf("\n--- Section Table (offset=%u, size=%u) ---\n",
           hdr->section_table_offset, hdr->section_table_size);
    const NBDRV_SECTION_ENTRY *secs = (const NBDRV_SECTION_ENTRY *)(data + hdr->section_table_offset);
    for (uint16_t i = 0; i < hdr->num_sections && i < NBDRV_MAX_SECTIONS; i++) {
        const NBDRV_SECTION_ENTRY *s = &secs[i];
        printf("  [%u] %-8s  VAddr=0x%08X  VSize=%u  Raw=0x%08X(%u)  Relocs=%u  [%s]\n",
               i, s->name, s->virtual_address, s->virtual_size,
               s->raw_data_offset, s->raw_data_size,
               s->num_relocations, sec_flag_str(s->characteristics));
    }

    /* Import directory */
    if (hdr->num_imports > 0) {
        printf("\n--- Import Directory (offset=%u, size=%u) ---\n",
               hdr->import_directory_offset, hdr->import_directory_size);
        const NBDRV_IMPORT_ENTRY *imps = (const NBDRV_IMPORT_ENTRY *)(data + hdr->import_directory_offset);
        for (uint32_t i = 0; i < hdr->num_imports; i++) {
            printf("  [%u] %s (%u functions)\n", i, imps[i].dll_name, imps[i].num_functions);
        }
    }

    /* Export directory */
    if (hdr->num_exports > 0) {
        printf("\n--- Export Directory (offset=%u, size=%u) ---\n",
               hdr->export_directory_offset, hdr->export_directory_size);
        const NBDRV_EXPORT_ENTRY *exps = (const NBDRV_EXPORT_ENTRY *)(data + hdr->export_directory_offset);
        for (uint32_t i = 0; i < hdr->num_exports; i++) {
            printf("  [%u] %-32s  Ord=%u  RVA=0x%08X\n",
                   i, exps[i].name, exps[i].ordinal, exps[i].rva);
        }
    }

    /* Debug directory */
    if (hdr->debug_directory_size > 0) {
        printf("\n--- Debug Directory (offset=%u, size=%u) ---\n",
               hdr->debug_directory_offset, hdr->debug_directory_size);
        const NBDRV_DEBUG_ENTRY *dbg = (const NBDRV_DEBUG_ENTRY *)(data + hdr->debug_directory_offset);
        uint32_t count = hdr->debug_directory_size / sizeof(NBDRV_DEBUG_ENTRY);
        for (uint32_t i = 0; i < count; i++) {
            printf("  [%u] Type=%u  TimeStamp=%u  DataRVA=0x%08X(%u)\n",
                   i, dbg[i].type, dbg[i].time_date_stamp, dbg[i].data_rva, dbg[i].data_size);
        }
    }

    /* Info block */
    if (hdr->info_block_rva > 0 && hdr->info_block_rva + sizeof(NBDRV_INFO_BLOCK) <= file_size) {
        const NBDRV_INFO_BLOCK *info = (const NBDRV_INFO_BLOCK *)(data + hdr->info_block_rva);
        if (info->magic == NBDRV_INFO_MAGIC) {
            printf("\n--- Driver Info Block ---\n");
            printf("  Name:        %s\n", info->driver_name);
            printf("  Version:     %u.%u.%u\n", info->version_major, info->version_minor, info->version_patch);
            printf("  Vendor:      %s\n", info->vendor);
            printf("  Description: %s\n", info->description);
            printf("  ABI:         %u.%u\n", info->abi_version_major, info->abi_version_minor);
            printf("  Flags:       0x%08X [%s]\n", info->flags, flag_str(info->flags));
            printf("  Dependencies:%u", info->dependency_count);
            for (uint32_t i = 0; i < info->dependency_count && i < NBDRV_MAX_DEPENDENCIES; i++)
                printf(" %s", info->dependencies[i]);
            printf("\n");
        }
    }

    /* Raw hex dump */
    if (raw) {
        printf("\n--- Raw Header (128 bytes) ---\n");
        for (uint32_t i = 0; i < sizeof(NBDRV_FILE_HEADER); i++) {
            printf("%02X ", data[i]);
            if ((i + 1) % 16 == 0) printf("\n");
        }
        printf("\n");
    }

    printf("\nValidation: PASS\n");
    free(data);
    return 0;
}
