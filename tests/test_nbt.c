/*
 * ============================================================
 * Nebulon Boot Table
 *
 * File:
 * tests/test_nbt.c
 *
 * Purpose:
 * The single master NBT test suite. One compiled C binary, built
 * by `make -C boot/nbt test`, covering the whole NBT surface:
 *
 *   - format constants pinned to boot/nbt/spec.md (header 72,
 *     metadata 256, entry 352, security region 512 bytes;
 *     magic NBTT, format version 2.1, 64-entry limit)
 *   - freestanding memory primitives (zero / copy / compare,
 *     including a negative compare)
 *   - CRC-32 IEEE known-answer ("123456789" -> 0xCBF43926) and
 *     the empty-input case
 *   - parsing: a valid empty table is accepted, wrong magic is
 *     rejected
 *   - validation: valid header, invalid magic, one active entry
 *   - serialization: write a table with a real string table, pin
 *     the exact serialized size, then round-trip it back through
 *     open -> parse -> validate -> get_entry -> string_table_get
 *
 * Replaces the old tools/test.c, tools/test_parser.c,
 * tools/test_header.c, tools/test_entries.c, tools/test_memory.c,
 * tools/test_writer.c and tools/test_validation.c runners.
 *
 * Build & run:
 *   make -C boot/nbt test
 * ============================================================
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "nbt.h"
#include "internal.h"

/* ----------------------------------------------------------------
 * Test harness
 * ---------------------------------------------------------------- */

static int g_failures = 0;
static int g_checks   = 0;

static void
check(const char *Name, int Cond)
{
    g_checks++;
    if(!Cond)
    {
        g_failures++;
        printf("  [FAIL] %s\n", Name);
    }
}

static void
make_handle(NBT_HANDLE *h, NBT_TABLE *t, size_t size, STRING_TABLE *strings)
{
    h->table = t;
    h->size  = size;
    h->readonly = 0;

    if(strings)
    {
        h->strings.data     = strings->data;
        h->strings.size     = strings->size;
        h->strings.capacity = strings->capacity;
    }
    else
    {
        h->strings.data     = NULL;
        h->strings.size     = 0;
        h->strings.capacity = 0;
    }
}

/* ----------------------------------------------------------------
 * Format constants (pinned to boot/nbt/spec.md)
 * ---------------------------------------------------------------- */

static void
test_format_constants(void)
{
    check("sizeof(NBT_HEADER) == 72",    (int)sizeof(NBT_HEADER)    == 72);
    check("sizeof(NBT_METADATA) == 256", (int)sizeof(NBT_METADATA)  == 256);
    check("sizeof(NBT_ENTRY) == 352",    (int)sizeof(NBT_ENTRY)     == 352);
    check("sizeof(NBT_SECURITY) == 512", (int)sizeof(NBT_SECURITY)  == 512);
    check("NBT_MAGIC == 0x5454424E (NBTT)", NBT_MAGIC == 0x5454424Eu);
    check("NBT_VERSION_MAJOR == 2",      NBT_VERSION_MAJOR == 2);
    check("NBT_VERSION_MINOR == 1",      NBT_VERSION_MINOR == 1);
    check("NBT_MAX_ENTRIES == 64",       NBT_MAX_ENTRIES == 64);
}

/* ----------------------------------------------------------------
 * Memory primitives
 * ---------------------------------------------------------------- */

static void
test_memory(void)
{
    uint8_t a[8];
    uint8_t b[8];
    int all_zero = 1;

    nbt_memory_zero(a, sizeof(a));

    for(int i = 0; i < 8; i++)
    {
        if(a[i] != 0)
        {
            all_zero = 0;
        }
    }
    check("nbt_memory_zero clears bytes", all_zero);

    for(int i = 0; i < 8; i++)
    {
        b[i] = (uint8_t)i;
    }
    nbt_memory_copy(a, b, sizeof(a));
    check("nbt_memory_copy + compare round-trip",
          nbt_memory_compare(a, b, sizeof(a)) == 0);

    b[7] ^= 0xFF;
    check("nbt_memory_compare detects difference",
          nbt_memory_compare(a, b, sizeof(a)) != 0);
}

/* ----------------------------------------------------------------
 * CRC-32 (IEEE 802.3)
 * ---------------------------------------------------------------- */

static void
test_crc32(void)
{
    check("CRC-32 IEEE known-answer \"123456789\" == 0xCBF43926",
          nbt_crc32("123456789", 9) == 0xCBF43926u);
    check("CRC-32 of empty input == 0",
          nbt_crc32("", 0) == 0u);
}

/* ----------------------------------------------------------------
 * Parser
 * ---------------------------------------------------------------- */

static void
test_parse(void)
{
    NBT_TABLE table;
    NBT_HANDLE handle;

    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 0;

    make_handle(&handle, &table, sizeof(table), NULL);

    check("nbt_parse accepts a valid empty table",
          nbt_parse(&handle) == NBT_SUCCESS);

    table.header.magic = 0;
    check("nbt_parse rejects wrong magic",
          nbt_parse(&handle) == NBT_ERROR_INVALID_MAGIC);
}

/* ----------------------------------------------------------------
 * Validation
 * ---------------------------------------------------------------- */

static void
test_validate(void)
{
    NBT_TABLE table;
    NBT_HANDLE handle;

    /* Valid empty header */
    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 0;

    make_handle(&handle, &table, sizeof(table), NULL);

    check("nbt_validate accepts a valid header",
          nbt_validate(&handle) == NBT_SUCCESS);

    /* Invalid magic */
    table.header.magic = 0;
    check("nbt_validate rejects invalid magic",
          nbt_validate(&handle) == NBT_ERROR_INVALID_MAGIC);
    table.header.magic = NBT_MAGIC;

    /* One active entry */
    table.header.entry_count = 1;

    table.metadata.creation_time       = 1000;
    table.metadata.modification_time   = 1000;
    table.metadata.nbm_version_major   = 1;

    table.entries[0].name_offset = 0;
    table.entries[0].name_length = 1;
    table.entries[0].path_offset = 0;
    table.entries[0].path_length = 1;
    table.entries[0].priority    = 1;
    table.entries[0].flags       = NBT_ENTRY_ACTIVE;

    handle.strings.data     = NULL;
    handle.strings.size     = 256;
    handle.strings.capacity = 256;

    check("nbt_validate accepts one active entry",
          nbt_validate(&handle) == NBT_SUCCESS);
}

/* ----------------------------------------------------------------
 * Writer + full round-trip
 * ---------------------------------------------------------------- */

static void
test_write_roundtrip(void)
{
    static char strbuf[4096];
    static char strbuf2[4096];

    NBT_TABLE table;
    NBT_HANDLE handle;
    STRING_TABLE strings;
    STRING_TABLE strings2;
    uint8_t buffer[4096];

    uint32_t name_off = 0, name_len = 0;
    uint32_t path_off = 0, path_len = 0;

    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 1;

    table.metadata.creation_time     = 1000;
    table.metadata.modification_time = 1000;
    table.metadata.nbm_version_major = 1;

    string_table_init(&strings, strbuf, sizeof(strbuf));
    string_table_add(&strings, "Linux",        &name_off, &name_len);
    string_table_add(&strings, "/boot/linux.nbm", &path_off, &path_len);

    table.entries[0].name_offset = name_off;
    table.entries[0].name_length = name_len;
    table.entries[0].path_offset = path_off;
    table.entries[0].path_length = path_len;
    table.entries[0].priority    = 1;
    table.entries[0].flags       = NBT_ENTRY_ACTIVE;

    make_handle(&handle, &table, sizeof(table), &strings);

    check("nbt_write succeeds",
          nbt_write(&handle, buffer, sizeof(buffer)) == NBT_SUCCESS);

    NBT_HEADER *header = (NBT_HEADER *)buffer;

    check("nbt_write serializes exact size "
          "(header+metadata+entry+strings+security)",
          header->table_size ==
              sizeof(NBT_HEADER) + sizeof(NBT_METADATA) +
              sizeof(NBT_ENTRY)  + header->string_table_size +
              sizeof(NBT_SECURITY));

    /* Round-trip the written image back through the API */
    NBT_HANDLE handle2;

    check("nbt_open accepts the written buffer",
          nbt_open(&handle2, buffer, (size_t)header->table_size)
              == NBT_SUCCESS);

    check("nbt_parse accepts the written buffer",
          nbt_parse(&handle2) == NBT_SUCCESS);

    string_table_init(&strings2, strbuf2, sizeof(strbuf2));
    check("string_table_load loads the written string table",
          string_table_load(&strings2,
                            (const uint8_t *)buffer +
                                header->string_table_offset,
                            header->string_table_size)
              == NBT_SUCCESS);

    handle2.strings.data     = strings2.data;
    handle2.strings.size     = strings2.size;
    handle2.strings.capacity = strings2.capacity;

    check("nbt_validate passes on the round-tripped file",
          nbt_validate(&handle2) == NBT_SUCCESS);

    NBT_ENTRY entry;

    check("nbt_get_entry returns the entry",
          nbt_get_entry(&handle2, 0, &entry) == NBT_SUCCESS);
    check("entry priority round-trips", entry.priority == 1);
    check("entry flags round-trip",
          (entry.flags & NBT_ENTRY_ACTIVE) != 0);

    const char *name = NULL;

    check("entry name round-trips through the string table",
          string_table_get(&strings2, entry.name_offset,
                           entry.name_length, &name) == NBT_SUCCESS
              && name != NULL
              && strncmp(name, "Linux", 5) == 0);
}

/* ----------------------------------------------------------------
 * Runner
 * ---------------------------------------------------------------- */

int
main(void)
{
    printf("\nNebulon NBT Test Suite\n");
    printf("======================\n\n");

    printf("[TEST] format constants\n");    test_format_constants();
    printf("[TEST] memory primitives\n");   test_memory();
    printf("[TEST] crc32\n");               test_crc32();
    printf("[TEST] parser\n");              test_parse();
    printf("[TEST] validation\n");          test_validate();
    printf("[TEST] writer + round-trip\n"); test_write_roundtrip();

    printf("\n--------------------------------\n");
    printf(" %d checks, %d failures\n", g_checks, g_failures);
    printf("--------------------------------\n");

    if(g_failures != 0)
    {
        printf("FAILED: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }

    printf("ALL TESTS PASSED\n");
    return 0;
}
