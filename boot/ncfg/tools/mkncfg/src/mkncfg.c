/*
 * mkncfg.c - NCFG Builder implementation.
 *
 * Converts .ini configuration files to .ncfg binary format.
 * The command-line surface (usage, argument parsing, --mutable
 * marks) lives in cli.c; this file owns the conversion, the
 * info/verify modes and main().
 *
 * Output is UNSIGNED: ncfg-sign appends the NEB_SIG_BLOCK before
 * the file is deployed (see boot/ncfg/Makefile).
 */

#include "mkncfg.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ncfg.h"
#include "ncfg_loader.h"


static void
print_error(const char *msg, NCFG_ERROR_CODE code)
{
    printf("Error: %s: %s\n", msg, ncfg_error_string(code));
}


/* ================================================================
 * FILE I/O
 * ================================================================ */

static char *
read_file(const char *path, size_t *size)
{
    FILE *f = NULL;
    long length = 0;
    char *buffer = NULL;

    f = fopen(path, "rb");
    if(f == NULL)
    {
        printf("Error: Cannot open file: %s\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    length = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(length <= 0)
    {
        printf("Error: File is empty: %s\n", path);
        fclose(f);
        return NULL;
    }

    buffer = (char *)malloc((size_t)length + 1);
    if(buffer == NULL)
    {
        printf("Error: Out of memory\n");
        fclose(f);
        return NULL;
    }

    if(fread(buffer, 1, (size_t)length, f) != (size_t)length)
    {
        printf("Error: Failed to read file: %s\n", path);
        free(buffer);
        fclose(f);
        return NULL;
    }

    buffer[length] = '\0';
    *size = (size_t)length;

    fclose(f);

    return buffer;
}


static int
write_file(const char *path, const void *data, size_t size)
{
    FILE *f = NULL;

    f = fopen(path, "wb");
    if(f == NULL)
    {
        printf("Error: Cannot create file: %s\n", path);
        return 0;
    }

    if(fwrite(data, 1, size, f) != size)
    {
        printf("Error: Failed to write file: %s\n", path);
        fclose(f);
        return 0;
    }

    fclose(f);

    return 1;
}


/* ================================================================
 * INFO
 * ================================================================ */

static void
print_info(const char *path)
{
    FILE *f = NULL;
    NCFG_HEADER header;
    size_t read_count = 0;

    f = fopen(path, "rb");
    if(f == NULL)
    {
        printf("Error: Cannot open file: %s\n", path);
        return;
    }

    read_count = fread(&header, 1, sizeof(NCFG_HEADER), f);
    fclose(f);

    if(read_count != sizeof(NCFG_HEADER))
    {
        printf("Error: File too small for header\n");
        return;
    }

    if(header.magic != NCFG_MAGIC)
    {
        printf("Error: Not a valid NCFG file (bad magic)\n");
        return;
    }

    printf("NCFG File Information\n");
    printf("=====================\n");
    printf("File:           %s\n", path);
    printf("Magic:          0x%08X (NCFG)\n", header.magic);
    printf("Version:        %u.%u\n", header.version_major, header.version_minor);
    printf("File Size:      %u bytes\n", header.file_size);
    printf("Sections:       %u\n", header.section_count);
    printf("Total Keys:     %u\n", header.key_count);
    printf("String Blob:    %u bytes\n", header.string_size);
    printf("Flags:          0x%08X\n", header.flags);

    if(header.flags & NCFG_FLAG_READONLY)
        printf("  - READONLY\n");
    if(header.flags & NCFG_FLAG_ENCRYPTED)
        printf("  - ENCRYPTED\n");
    if(header.flags & NCFG_FLAG_SIGNED)
        printf("  - SIGNED\n");
    if(header.flags & NCFG_FLAG_DEFAULT)
        printf("  - DEFAULT\n");
}


/* ================================================================
 * VERIFY
 * ================================================================ */

static int
verify_file(const char *path)
{
    FILE *f = NULL;
    void *buffer = NULL;
    long file_size = 0;
    NCFG_LOADER_HANDLE loader;
    NCFG_ERROR_CODE result;

    f = fopen(path, "rb");
    if(f == NULL)
    {
        printf("Error: Cannot open file: %s\n", path);
        return 0;
    }

    fseek(f, 0, SEEK_END);
    file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    buffer = malloc((size_t)file_size);
    if(buffer == NULL)
    {
        printf("Error: Out of memory\n");
        fclose(f);
        return 0;
    }

    if(fread(buffer, 1, (size_t)file_size, f) != (size_t)file_size)
    {
        printf("Error: Failed to read file\n");
        free(buffer);
        fclose(f);
        return 0;
    }

    fclose(f);

    /* Open with loader */
    result = ncfg_loader_open(&loader, buffer, (uint32_t)file_size);
    if(result != NCFG_SUCCESS)
    {
        printf("Error: Failed to parse NCFG: %s\n", ncfg_error_string(result));
        free(buffer);
        return 0;
    }

    /* Verify checksum */
    result = ncfg_loader_verify_checksum(&loader);
    if(result != NCFG_SUCCESS)
    {
        printf("Error: Checksum verification failed: %s\n", ncfg_error_string(result));
        ncfg_loader_close(&loader);
        free(buffer);
        return 0;
    }

    printf("Verification passed: %s\n", path);
    printf("  Magic:    OK\n");
    printf("  Version:  OK\n");
    printf("  Checksum: OK\n");

    ncfg_loader_close(&loader);
    free(buffer);

    return 1;
}


/* ================================================================
 * MUTABLE MARKS
 * ================================================================ */

/*
 * Flag "<section>.<key>" specs (from --mutable) as NCFG_KEY_MUTABLE.
 * The writer then emits those keys' strings at the tail of the
 * string blob - the mutable region [mutable_offset..security_offset)
 * - which ncfg-sign leaves to the CRC32 only, so the loader can
 * rewrite the values (Boot.fail) without breaking the signature.
 *
 * Returns 0 on success, -1 when a spec names no such key (message on
 * stderr).
 */
static int
apply_mutable(NCFG_HANDLE *handle, const MKNCFG_ARGS *args)
{
    int n = 0;

    for(n = 0; n < args->mutable_count; n++)
    {
        const char *spec = args->mutable_keys[n];
        const char *dot = strchr(spec, '.');
        const char *key_name;
        size_t section_len;
        uint32_t s = 0;
        int found = 0;

        if(dot == NULL || dot == spec || dot[1] == '\0')
        {
            fprintf(stderr,
                    "error: --mutable expects <section>.<key>, got '%s'\n",
                    spec);
            return -1;
        }

        section_len = (size_t)(dot - spec);
        key_name = dot + 1;

        for(s = 0; s < handle->table->section_count && !found; s++)
        {
            NCFG_SECTION_DATA *section = &handle->table->sections[s];
            uint32_t e = 0;

            if(section->name_length != section_len ||
               memcmp(section->name, spec, section_len) != 0)
            {
                continue;
            }

            for(e = 0; e < section->entry_count; e++)
            {
                NCFG_ENTRY *entry = &section->entries[e];

                if(strcmp(entry->key, key_name) == 0)
                {
                    entry->flags |= NCFG_KEY_MUTABLE;
                    found = 1;
                    break;
                }
            }
        }

        if(!found)
        {
            fprintf(stderr,
                    "error: --mutable: no key '%s' in section '%.*s'\n",
                    key_name, (int)section_len, spec);
            return -1;
        }
    }

    return 0;
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    MKNCFG_ARGS args;
    char *ini_content = NULL;
    size_t ini_size = 0;
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    uint32_t ncfg_size = 0;
    void *ncfg_buffer = NULL;
    size_t bytes_written = 0;
    int parsed = 0;

    parsed = mkncfg_parse(argc, argv, &args);

    if(parsed == 1)
    {
        mkncfg_usage(argv[0]);
        return 0;
    }

    if(parsed != 0)
    {
        mkncfg_usage(argv[0]);
        return 1;
    }

    /* Info mode: --info <file.ncfg> (output wins if both given) */
    if(args.info)
    {
        const char *path = (args.output != NULL) ? args.output : args.input;

        print_info(path);
        return 0;
    }

    /* Read input file */
    ini_content = read_file(args.input, &ini_size);
    if(ini_content == NULL)
    {
        return 1;
    }

    printf("Read %zu bytes from %s\n", ini_size, args.input);

    /* Parse INI */
    result = ncfg_from_ini(&handle, ini_content, ini_size);
    free(ini_content);

    if(result != NCFG_SUCCESS)
    {
        print_error("Failed to parse INI file", result);
        return 1;
    }

    printf("Parsed INI: %u sections, %u keys\n",
           handle->table->section_count,
           handle->table->key_count);

    /* Mark runtime-writable keys before the layout is computed */
    if(args.mutable_count > 0)
    {
        if(apply_mutable(handle, &args) != 0)
        {
            ncfg_close(handle);
            return 1;
        }

        printf("Marked %d mutable key(s) -> mutable region at the tail "
               "of the string blob\n", args.mutable_count);
    }

    /* Calculate size */
    ncfg_size = ncfg_calculate_size(handle);

    printf("NCFG size: %u bytes\n", ncfg_size);

    /* Allocate buffer */
    ncfg_buffer = calloc(1, ncfg_size);
    if(ncfg_buffer == NULL)
    {
        print_error("Out of memory", NCFG_ERROR_OUT_OF_MEMORY);
        ncfg_close(handle);
        return 1;
    }

    /* Write */
    result = ncfg_write(handle, ncfg_buffer, ncfg_size, &bytes_written);
    if(result != NCFG_SUCCESS)
    {
        print_error("Failed to write NCFG", result);
        free(ncfg_buffer);
        ncfg_close(handle);
        return 1;
    }

    printf("Written %zu bytes to %s\n", bytes_written, args.output);

    /* Write to file */
    if(!write_file(args.output, ncfg_buffer, bytes_written))
    {
        free(ncfg_buffer);
        ncfg_close(handle);
        return 1;
    }

    free(ncfg_buffer);
    ncfg_close(handle);

    /* Verify if requested */
    if(args.verify)
    {
        verify_file(args.output);
    }

    return 0;
}
