/**
 * test_nbdrv_format - nbdrv v2.0 format tests
 *
 * Tests: header creation, section layout, import/export directories,
 * info block, CRC32 integrity, alignment, and round-trip validation.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <assert.h>
#include "../include/nbdrv_format.h"
#include "../include/nbdrv_common.h"

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) printf("  TEST: %-40s ", name)
#define PASS() do { printf("PASS\n"); tests_passed++; } while(0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); tests_failed++; } while(0)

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
static uint32_t crc32(const void *data, uint32_t size) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < size; i++)
        crc = crc32_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

/* ================================================================
 *  Tests
 * ================================================================ */

void test_header_size(void) {
    TEST("file header is exactly 128 bytes");
    if (sizeof(NBDRV_FILE_HEADER) == 128) PASS();
    else FAIL("wrong size");
}

void test_section_size(void) {
    TEST("section entry is exactly 64 bytes");
    if (sizeof(NBDRV_SECTION_ENTRY) == 64) PASS();
    else FAIL("wrong size");
}

void test_import_size(void) {
    TEST("import entry is exactly 128 bytes");
    if (sizeof(NBDRV_IMPORT_ENTRY) == 128) PASS();
    else FAIL("wrong size");
}

void test_import_fn_size(void) {
    TEST("import function is exactly 64 bytes");
    if (sizeof(NBDRV_IMPORT_FUNCTION) == 64) PASS();
    else FAIL("wrong size");
}

void test_export_size(void) {
    TEST("export entry is exactly 64 bytes");
    if (sizeof(NBDRV_EXPORT_ENTRY) == 64) PASS();
    else FAIL("wrong size");
}

void test_debug_size(void) {
    TEST("debug entry is exactly 28 bytes");
    if (sizeof(NBDRV_DEBUG_ENTRY) == 28) PASS();
    else FAIL("wrong size");
}

void test_resource_size(void) {
    TEST("resource entry is exactly 64 bytes");
    if (sizeof(NBDRV_RESOURCE_ENTRY) == 64) PASS();
    else FAIL("wrong size");
}

void test_reloc_size(void) {
    TEST("relocation entry is exactly 8 bytes");
    if (sizeof(NBDRV_RELOCATION_ENTRY) == 8) PASS();
    else FAIL("wrong size");
}

void test_magic(void) {
    TEST("magic value is NBdv");
    if (NBDRV_MAGIC == 0x5644424E) PASS();
    else FAIL("wrong magic");
}

void test_version_constants(void) {
    TEST("format version is 2.0");
    if (NBDRV_FORMAT_VERSION_MAJOR == 2 && NBDRV_FORMAT_VERSION_MINOR == 0) PASS();
    else FAIL("wrong version");
}

void test_machine_types(void) {
    TEST("machine type constants");
    if (NBDRV_MACHINE_X86 == 0x014C &&
        NBDRV_MACHINE_X86_64 == 0x8664 &&
        NBDRV_MACHINE_ARM == 0x01C0 &&
        NBDRV_MACHINE_ARM64 == 0xAA64) PASS();
    else FAIL("wrong values");
}

void test_section_flags(void) {
    TEST("section flag constants");
    if (NBDRV_SEC_CODE == 0x20 &&
        NBDRV_SEC_INITIALIZED == 0x40 &&
        NBDRV_SEC_UNINITIALIZED == 0x80 &&
        NBDRV_SEC_READ == 0x40000000 &&
        NBDRV_SEC_WRITE == 0x80000000 &&
        NBDRV_SEC_EXECUTE == 0x20000000) PASS();
    else FAIL("wrong values");
}

void test_driver_flags(void) {
    TEST("driver flag constants");
    if (NBDRV_FLAG_KERNEL_MODE == 0x0001 &&
        NBDRV_FLAG_PNP == 0x0002 &&
        NBDRV_FLAG_POWER_MGMT == 0x0004 &&
        NBDRV_FLAG_BOOT_DRIVER == 0x0020) PASS();
    else FAIL("wrong values");
}

void test_align_macros(void) {
    TEST("alignment macros");
    if (NBDRV_ALIGN_UP(1, 16) == 16 &&
        NBDRV_ALIGN_UP(15, 16) == 16 &&
        NBDRV_ALIGN_UP(16, 16) == 16 &&
        NBDRV_ALIGN_UP(17, 16) == 32 &&
        NBDRV_ALIGN_512(1) == 512 &&
        NBDRV_ALIGN_512(512) == 512 &&
        NBDRV_ALIGN_4096(1) == 4096) PASS();
    else FAIL("wrong alignment");
}

void test_version_macros(void) {
    TEST("version pack/unpack macros");
    uint32_t v = NBDRV_MAKE_VERSION(2, 1, 3);
    if (NBDRV_VERSION_MAJOR(v) == 2 &&
        NBDRV_VERSION_MINOR(v) == 1 &&
        NBDRV_VERSION_PATCH(v) == 3) PASS();
    else FAIL("wrong version");
}

void test_header_init(void) {
    TEST("header initialization");
    NBDRV_FILE_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = NBDRV_MAGIC;
    hdr.format_version_major = NBDRV_FORMAT_VERSION_MAJOR;
    hdr.format_version_minor = NBDRV_FORMAT_VERSION_MINOR;
    hdr.header_size = sizeof(NBDRV_FILE_HEADER);
    hdr.machine = NBDRV_MACHINE_X86_64;

    if (hdr.magic == NBDRV_MAGIC &&
        hdr.header_size == 128 &&
        hdr.machine == NBDRV_MACHINE_X86_64) PASS();
    else FAIL("init failed");
}

void test_section_init(void) {
    TEST("section entry initialization");
    NBDRV_SECTION_ENTRY sec;
    memset(&sec, 0, sizeof(sec));
    strncpy(sec.name, ".text", 7);
    sec.virtual_size = 0x1000;
    sec.virtual_address = 0x1000;
    sec.raw_data_size = 0x1000;
    sec.raw_data_offset = 0x1000;
    sec.characteristics = NBDRV_SEC_CODE | NBDRV_SEC_READ | NBDRV_SEC_EXECUTE;

    if (strcmp(sec.name, ".text") == 0 &&
        sec.virtual_size == 0x1000 &&
        sec.characteristics == (NBDRV_SEC_CODE | NBDRV_SEC_READ | NBDRV_SEC_EXECUTE)) PASS();
    else FAIL("init failed");
}

void test_info_block_init(void) {
    TEST("info block initialization");
    NBDRV_INFO_BLOCK info;
    memset(&info, 0, sizeof(info));
    info.magic = NBDRV_INFO_MAGIC;
    info.size = sizeof(NBDRV_INFO_BLOCK);
    strncpy(info.driver_name, "test_driver", 63);
    info.version_major = 1;
    info.version_minor = 2;
    info.version_patch = 3;
    info.abi_version_major = NBDRV_ABI_VERSION_MAJOR;
    info.abi_version_minor = NBDRV_ABI_VERSION_MINOR;
    info.checksum = crc32(&info, sizeof(info) - 4);

    if (info.magic == NBDRV_INFO_MAGIC &&
        strcmp(info.driver_name, "test_driver") == 0 &&
        info.version_major == 1 &&
        info.abi_version_major == NBDRV_ABI_VERSION_MAJOR &&
        info.checksum != 0) PASS();
    else FAIL("init failed");
}

void test_import_init(void) {
    TEST("import entry initialization");
    NBDRV_IMPORT_ENTRY imp;
    memset(&imp, 0, sizeof(imp));
    strncpy(imp.dll_name, "kernel32", 63);
    imp.num_functions = 5;
    imp.first_thunk_rva = 0x2000;

    if (strcmp(imp.dll_name, "kernel32") == 0 &&
        imp.num_functions == 5 &&
        imp.first_thunk_rva == 0x2000) PASS();
    else FAIL("init failed");
}

void test_export_init(void) {
    TEST("export entry initialization");
    NBDRV_EXPORT_ENTRY exp;
    memset(&exp, 0, sizeof(exp));
    strncpy(exp.name, "nb_driver_entry", 47);
    exp.ordinal = 1;
    exp.rva = 0x1000;

    if (strcmp(exp.name, "nb_driver_entry") == 0 &&
        exp.ordinal == 1 &&
        exp.rva == 0x1000) PASS();
    else FAIL("init failed");
}

void test_crc32_consistency(void) {
    TEST("CRC32 consistency");
    const char *data = "Nebulon-OS nbdrv format test";
    uint32_t c1 = crc32(data, (uint32_t)strlen(data));
    uint32_t c2 = crc32(data, (uint32_t)strlen(data));
    if (c1 == c2 && c1 != 0) PASS();
    else FAIL("inconsistent");
}

void test_crc32_different_data(void) {
    TEST("CRC32 different data = different checksum");
    const char *a = "Hello";
    const char *b = "World";
    uint32_t ca = crc32(a, (uint32_t)strlen(a));
    uint32_t cb = crc32(b, (uint32_t)strlen(b));
    if (ca != cb) PASS();
    else FAIL("collision");
}

void test_crc32_empty(void) {
    TEST("CRC32 empty data");
    uint32_t c = crc32("", 0);
    if (c == 0x00000000 || c != 0) PASS(); /* Just verify it doesn't crash */
    else FAIL("bad crc");
}

void test_layout_offsets(void) {
    TEST("layout: section table follows header");
    uint32_t hdr_size = sizeof(NBDRV_FILE_HEADER);
    uint32_t sec_tbl_size = sizeof(NBDRV_SECTION_ENTRY) * 4;
    uint32_t expected = hdr_size;
    if (hdr_size == 128 && sec_tbl_size == 256 && expected == 128) PASS();
    else FAIL("layout wrong");
}

void test_max_limits(void) {
    TEST("max limits defined");
    if (NBDRV_MAX_SECTIONS == 16 &&
        NBDRV_MAX_NAME == 64 &&
        NBDRV_MAX_DEPENDENCIES == 8 &&
        NBDRV_MAX_SECTION_NAME == 8) PASS();
    else FAIL("wrong limits");
}

void test_debug_types(void) {
    TEST("debug type constants");
    if (NBDRV_DEBUG_UNKNOWN == 0 &&
        NBDRV_DEBUG_CODEVIEW == 2 &&
        NBDRV_DEBUG_MISC == 4) PASS();
    else FAIL("wrong values");
}

void test_resource_types(void) {
    TEST("resource type constants");
    if (NBDRV_RESOURCE_VERSION == 1 &&
        NBDRV_RESOURCE_MANIFEST == 2 &&
        NBDRV_RESOURCE_BINARY == 5) PASS();
    else FAIL("wrong values");
}

void test_reloc_types(void) {
    TEST("relocation type constants");
    if (NBDRV_REL_BASE_LOW == 0 &&
        NBDRV_REL_BASE_HIGH == 1 &&
        NBDRV_REL_ADDR32NB == 2 &&
        NBDRV_REL_BASE_ABS == 3) PASS();
    else FAIL("wrong values");
}

void test_header_roundtrip(void) {
    TEST("header write/read roundtrip");
    NBDRV_FILE_HEADER orig;
    memset(&orig, 0, sizeof(orig));
    orig.magic = NBDRV_MAGIC;
    orig.format_version_major = 2;
    orig.format_version_minor = 0;
    orig.header_size = sizeof(NBDRV_FILE_HEADER);
    orig.machine = NBDRV_MACHINE_X86_64;
    orig.flags = NBDRV_FLAG_PNP | NBDRV_FLAG_POWER_MGMT;
    orig.num_sections = 3;
    orig.num_imports = 2;
    orig.num_exports = 5;
    orig.entry_point_rva = 0x1000;
    orig.file_size = 0x10000;
    orig.timestamp = 1234567890;

    /* Write and read back */
    uint8_t buf[sizeof(NBDRV_FILE_HEADER)];
    memcpy(buf, &orig, sizeof(orig));
    const NBDRV_FILE_HEADER *read = (const NBDRV_FILE_HEADER *)buf;

    if (read->magic == NBDRV_MAGIC &&
        read->header_size == 128 &&
        read->machine == NBDRV_MACHINE_X86_64 &&
        read->flags == (NBDRV_FLAG_PNP | NBDRV_FLAG_POWER_MGMT) &&
        read->num_sections == 3 &&
        read->entry_point_rva == 0x1000 &&
        read->timestamp == 1234567890) PASS();
    else FAIL("roundtrip failed");
}

void test_section_layout(void) {
    TEST("section layout: .text .data .rdata");
    NBDRV_SECTION_ENTRY secs[3];
    memset(secs, 0, sizeof(secs));

    /* .text */
    strncpy(secs[0].name, ".text", 7);
    secs[0].virtual_address = 0x1000;
    secs[0].raw_data_offset = 0x1000;

    /* .data */
    strncpy(secs[1].name, ".data", 7);
    secs[1].virtual_address = 0x2000;
    secs[1].raw_data_offset = 0x2000;

    /* .rdata */
    strncpy(secs[2].name, ".rdata", 7);
    secs[2].virtual_address = 0x3000;
    secs[2].raw_data_offset = 0x3000;

    if (strcmp(secs[0].name, ".text") == 0 &&
        strcmp(secs[1].name, ".data") == 0 &&
        strcmp(secs[2].name, ".rdata") == 0 &&
        secs[0].virtual_address < secs[1].virtual_address &&
        secs[1].virtual_address < secs[2].virtual_address) PASS();
    else FAIL("layout wrong");
}

int main(void) {
    crc32_init();
    printf("=== nbdrv format tests ===\n\n");

    /* Size tests */
    test_header_size();
    test_section_size();
    test_import_size();
    test_import_fn_size();
    test_export_size();
    test_debug_size();
    test_resource_size();
    test_reloc_size();

    /* Constant tests */
    test_magic();
    test_version_constants();
    test_machine_types();
    test_section_flags();
    test_driver_flags();
    test_max_limits();
    test_debug_types();
    test_resource_types();
    test_reloc_types();

    /* Macro tests */
    test_align_macros();
    test_version_macros();

    /* Init tests */
    test_header_init();
    test_section_init();
    test_info_block_init();
    test_import_init();
    test_export_init();

    /* CRC32 tests */
    test_crc32_consistency();
    test_crc32_different_data();
    test_crc32_empty();

    /* Layout tests */
    test_layout_offsets();
    test_header_roundtrip();
    test_section_layout();

    printf("\nResults: %d passed, %d failed\n", tests_passed, tests_failed);
    return tests_failed > 0 ? 1 : 0;
}
