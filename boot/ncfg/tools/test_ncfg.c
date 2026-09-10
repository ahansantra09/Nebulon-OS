/*
 * test_ncfg.c - NCFG Library Tests
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/ncfg.h"
#include "../include/ncfg_loader.h"

static int tests_run = 0;
static int tests_passed = 0;

#define ASSERT(cond, msg) do { \
    tests_run++; \
    if(!(cond)) { \
        printf("  FAIL: %s\n", msg); \
    } else { \
        printf("  PASS: %s\n", msg); \
        tests_passed++; \
    } \
} while(0)


/* ================================================================
 * TEST: Create and close handle
 * ================================================================ */
static void
test_create_close(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    printf("\nTest: Create and Close\n");
    printf("----------------------\n");

    result = ncfg_create(&handle);
    ASSERT(result == NCFG_SUCCESS, "ncfg_create returns success");
    ASSERT(handle != NULL, "handle is not NULL");
    ASSERT(handle->table != NULL, "table is not NULL");
    ASSERT(handle->table->header.magic == NCFG_MAGIC, "magic is correct");
    ASSERT(handle->table->section_count == 0, "section count is 0");

    result = ncfg_close(handle);
    ASSERT(result == NCFG_SUCCESS, "ncfg_close returns success");
}


/* ================================================================
 * TEST: Add sections
 * ================================================================ */
static void
test_add_sections(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    printf("\nTest: Add Sections\n");
    printf("------------------\n");

    result = ncfg_create(&handle);
    ASSERT(result == NCFG_SUCCESS, "create handle");

    result = ncfg_add_section(handle, "boot");
    ASSERT(result == NCFG_SUCCESS, "add section 'boot'");
    ASSERT(handle->table->section_count == 1, "section count is 1");

    result = ncfg_add_section(handle, "display");
    ASSERT(result == NCFG_SUCCESS, "add section 'display'");
    ASSERT(handle->table->section_count == 2, "section count is 2");

    result = ncfg_add_section(handle, "boot");
    ASSERT(result == NCFG_ERROR_ALREADY_EXISTS, "duplicate section rejected");

    ncfg_close(handle);
}


/* ================================================================
 * TEST: Set and get values
 * ================================================================ */
static void
test_set_get_values(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *value = NULL;

    printf("\nTest: Set and Get Values\n");
    printf("------------------------\n");

    result = ncfg_create(&handle);
    ASSERT(result == NCFG_SUCCESS, "create handle");

    result = ncfg_set_value(handle, "boot", "timeout", "5");
    ASSERT(result == NCFG_SUCCESS, "set boot/timeout=5");

    result = ncfg_set_value(handle, "boot", "debug", "true");
    ASSERT(result == NCFG_SUCCESS, "set boot/debug=true");

    result = ncfg_set_value(handle, "display", "resolution", "1920x1080");
    ASSERT(result == NCFG_SUCCESS, "set display/resolution");

    ASSERT(handle->table->key_count == 3, "total keys is 3");

    result = ncfg_get_value(handle, "boot", "timeout", &value);
    ASSERT(result == NCFG_SUCCESS, "get boot/timeout");
    ASSERT(value != NULL && strcmp(value, "5") == 0, "boot/timeout == '5'");

    result = ncfg_get_value(handle, "boot", "debug", &value);
    ASSERT(result == NCFG_SUCCESS, "get boot/debug");
    ASSERT(value != NULL && strcmp(value, "true") == 0, "boot/debug == 'true'");

    result = ncfg_get_value(handle, "display", "resolution", &value);
    ASSERT(result == NCFG_SUCCESS, "get display/resolution");
    ASSERT(value != NULL && strcmp(value, "1920x1080") == 0, "resolution correct");

    result = ncfg_get_value(handle, "boot", "nonexistent", &value);
    ASSERT(result == NCFG_ERROR_NOT_FOUND, "nonexistent key returns not found");

    ncfg_close(handle);
}


/* ================================================================
 * TEST: Update existing value
 * ================================================================ */
static void
test_update_value(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *value = NULL;

    printf("\nTest: Update Value\n");
    printf("------------------\n");

    result = ncfg_create(&handle);
    ASSERT(result == NCFG_SUCCESS, "create handle");

    result = ncfg_set_value(handle, "config", "key", "old");
    ASSERT(result == NCFG_SUCCESS, "set initial value");

    result = ncfg_get_value(handle, "config", "key", &value);
    ASSERT(strcmp(value, "old") == 0, "initial value is 'old'");

    result = ncfg_set_value(handle, "config", "key", "new");
    ASSERT(result == NCFG_SUCCESS, "update value");

    result = ncfg_get_value(handle, "config", "key", &value);
    ASSERT(strcmp(value, "new") == 0, "updated value is 'new'");

    ASSERT(handle->table->key_count == 1, "key count still 1");

    ncfg_close(handle);
}


/* ================================================================
 * TEST: Remove key
 * ================================================================ */
static void
test_remove_key(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    printf("\nTest: Remove Key\n");
    printf("----------------\n");

    result = ncfg_create(&handle);
    ASSERT(result == NCFG_SUCCESS, "create handle");

    ncfg_set_value(handle, "sec", "key1", "val1");
    ncfg_set_value(handle, "sec", "key2", "val2");
    ASSERT(handle->table->key_count == 2, "key count is 2");

    result = ncfg_remove_key(handle, "sec", "key1");
    ASSERT(result == NCFG_SUCCESS, "remove key1");
    ASSERT(handle->table->key_count == 1, "key count is 1");

    result = ncfg_remove_key(handle, "sec", "key2");
    ASSERT(result == NCFG_SUCCESS, "remove key2");
    ASSERT(handle->table->key_count == 0, "key count is 0");

    ncfg_close(handle);
}


/* ================================================================
 * TEST: INI roundtrip
 * ================================================================ */
static void
test_ini_roundtrip(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[boot]\n"
        "timeout = 5\n"
        "debug = true\n"
        "\n"
        "[display]\n"
        "resolution = 1920x1080\n"
        "fullscreen = yes\n"
        "\n";

    char output[4096];
    size_t bytes_written = 0;
    const char *value = NULL;

    printf("\nTest: INI Roundtrip\n");
    printf("-------------------\n");

    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    ASSERT(result == NCFG_SUCCESS, "parse INI");
    ASSERT(handle->table->section_count == 2, "2 sections");
    ASSERT(handle->table->key_count == 4, "4 keys");

    result = ncfg_get_value(handle, "boot", "timeout", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "5") == 0, "boot/timeout=5");

    result = ncfg_get_value(handle, "boot", "debug", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "true") == 0, "boot/debug=true");

    result = ncfg_get_value(handle, "display", "resolution", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "1920x1080") == 0, "resolution correct");

    result = ncfg_get_value(handle, "display", "fullscreen", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "yes") == 0, "fullscreen=yes");

    /* Export back to INI */
    result = ncfg_to_ini(handle, output, sizeof(output), &bytes_written);
    ASSERT(result == NCFG_SUCCESS, "export to INI");
    ASSERT(bytes_written > 0, "exported bytes > 0");

    printf("  Exported INI:\n");
    printf("  ---\n");
    printf("  %.*s\n", (int)bytes_written, output);
    printf("  ---\n");

    ncfg_close(handle);
}


/* ================================================================
 * TEST: Binary roundtrip
 * ================================================================ */
static void
test_binary_roundtrip(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_HANDLE *loaded = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[system]\n"
        "name = Nebulon OS\n"
        "version = 1.0\n";

    uint8_t buffer[4096];
    size_t bytes_written = 0;
    const char *value = NULL;

    printf("\nTest: Binary Roundtrip\n");
    printf("----------------------\n");

    /* Parse INI */
    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    ASSERT(result == NCFG_SUCCESS, "parse INI");

    /* Serialize to binary */
    uint32_t size = ncfg_calculate_size(handle);
    ASSERT(size > 0, "calculated size > 0");
    printf("  Binary size: %u bytes\n", size);

    result = ncfg_write(handle, buffer, sizeof(buffer), &bytes_written);
    ASSERT(result == NCFG_SUCCESS, "write binary");
    ASSERT(bytes_written == size, "written bytes match size");

    /* Parse binary back */
    result = ncfg_open(&loaded, buffer, bytes_written);
    ASSERT(result == NCFG_SUCCESS, "open binary");

    /* Verify magic */
    ASSERT(loaded->table->header.magic == NCFG_MAGIC, "magic correct");

    result = ncfg_get_value(loaded, "system", "name", &value);
    ASSERT(result == NCFG_SUCCESS && value != NULL && strcmp(value, "Nebulon OS") == 0, "name correct");

    result = ncfg_get_value(loaded, "system", "version", &value);
    ASSERT(result == NCFG_SUCCESS && value != NULL && strcmp(value, "1.0") == 0, "version correct");

    ncfg_close(loaded);
    ncfg_close(handle);
}


/* ================================================================
 * TEST: Loader API
 * ================================================================ */
static void
test_loader_api(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_LOADER_HANDLE loader;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[network]\n"
        "ip = 192.168.1.100\n"
        "port = 8080\n";

    uint8_t buffer[4096];
    size_t bytes_written = 0;
    const char *value = NULL;
    uint32_t section_index = 0;

    printf("\nTest: Loader API\n");
    printf("----------------\n");

    /* Build NCFG */
    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    ASSERT(result == NCFG_SUCCESS, "parse INI");

    result = ncfg_write(handle, buffer, sizeof(buffer), &bytes_written);
    ASSERT(result == NCFG_SUCCESS, "write binary");

    /* Open with loader */
    result = ncfg_loader_open(&loader, buffer, (uint32_t)bytes_written);
    ASSERT(result == NCFG_SUCCESS, "loader open");

    /* Find section */
    result = ncfg_loader_find_section(&loader, "network", &section_index);
    ASSERT(result == NCFG_SUCCESS, "find section 'network'");

    /* Get value */
    result = ncfg_loader_get_key(&loader, "network", "ip", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "192.168.1.100") == 0, "ip correct");

    result = ncfg_loader_get_key(&loader, "network", "port", &value);
    ASSERT(result == NCFG_SUCCESS && strcmp(value, "8080") == 0, "port correct");

    /* Verify checksum */
    result = ncfg_loader_verify_checksum(&loader);
    ASSERT(result == NCFG_SUCCESS, "checksum valid");

    ncfg_loader_close(&loader);
    ncfg_close(handle);
}


/* ================================================================
 * TEST: Value type detection
 * ================================================================ */
static void
test_value_types(void)
{
    uint16_t type = 0;

    printf("\nTest: Value Type Detection\n");
    printf("--------------------------\n");

    ncfg_get_value_type("hello", &type);
    ASSERT(type == NCFG_VALUE_STRING, "string type");

    ncfg_get_value_type("42", &type);
    ASSERT(type == NCFG_VALUE_INTEGER, "integer type");

    ncfg_get_value_type("-5", &type);
    ASSERT(type == NCFG_VALUE_INTEGER, "negative integer type");

    ncfg_get_value_type("3.14", &type);
    ASSERT(type == NCFG_VALUE_FLOAT, "float type");

    ncfg_get_value_type("true", &type);
    ASSERT(type == NCFG_VALUE_BOOLEAN, "boolean type (true)");

    ncfg_get_value_type("0", &type);
    ASSERT(type == NCFG_VALUE_BOOLEAN, "boolean type (0)");

    ncfg_get_value_type("0xFF", &type);
    ASSERT(type == NCFG_VALUE_HEX, "hex type");

    ncfg_get_value_type("/boot/kernel", &type);
    ASSERT(type == NCFG_VALUE_PATH, "path type");

    ncfg_get_value_type("C:\\Windows", &type);
    ASSERT(type == NCFG_VALUE_PATH, "Windows path type");
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(void)
{
    printf("Nebulon Configuration Library Tests\n");
    printf("Phase 1.60\n");
    printf("====================================\n");

    test_create_close();
    test_add_sections();
    test_set_get_values();
    test_update_value();
    test_remove_key();
    test_ini_roundtrip();
    test_binary_roundtrip();
    test_loader_api();
    test_value_types();

    printf("\n====================================\n");
    printf("Results: %d/%d tests passed\n", tests_passed, tests_run);
    printf("====================================\n");

    return (tests_passed == tests_run) ? 0 : 1;
}
