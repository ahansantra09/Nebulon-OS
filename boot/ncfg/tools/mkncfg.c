/*
 * mkncfg.c - NCFG Builder Tool
 *
 * Converts .ini files to .ncfg binary format.
 *
 * Usage: mkncfg <input.ini> <output.ncfg>
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/ncfg.h"
#include "../include/ncfg_loader.h"


/* ================================================================
 * HELP
 * ================================================================ */

static void
print_usage(const char *prog)
{
    printf("Nebulon Configuration Builder (mkncfg)\n");
    printf("Phase 1.60\n\n");
    printf("Usage: %s <input.ini> <output.ncfg>\n\n", prog);
    printf("Converts a .ini configuration file to binary .ncfg format.\n\n");
    printf("Options:\n");
    printf("  --verify    Verify the output file after writing\n");
    printf("  --info      Show information about the output file\n");
    printf("  --help      Show this help message\n");
}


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
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    const char *input_path = NULL;
    const char *output_path = NULL;
    int do_verify = 0;
    int do_info = 0;
    int do_help = 0;
    char *ini_content = NULL;
    size_t ini_size = 0;
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    uint32_t ncfg_size = 0;
    void *ncfg_buffer = NULL;
    size_t bytes_written = 0;
    int i = 0;

    /* Parse arguments */
    for(i = 1; i < argc; i++)
    {
        if(strcmp(argv[i], "--help") == 0)
        {
            do_help = 1;
        }
        else if(strcmp(argv[i], "--verify") == 0)
        {
            do_verify = 1;
        }
        else if(strcmp(argv[i], "--info") == 0)
        {
            do_info = 1;
        }
        else if(input_path == NULL)
        {
            input_path = argv[i];
        }
        else if(output_path == NULL)
        {
            output_path = argv[i];
        }
    }

    /* Show help */
    if(do_help)
    {
        print_usage(argv[0]);
        return 0;
    }

    /* Info mode */
    if(do_info && output_path != NULL)
    {
        print_info(output_path);
        return 0;
    }

    if(do_info && input_path != NULL)
    {
        print_info(input_path);
        return 0;
    }

    /* Require input and output */
    if(input_path == NULL || output_path == NULL)
    {
        print_usage(argv[0]);
        return 1;
    }

    /* Read input file */
    ini_content = read_file(input_path, &ini_size);
    if(ini_content == NULL)
    {
        return 1;
    }

    printf("Read %zu bytes from %s\n", ini_size, input_path);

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

    printf("Written %zu bytes to %s\n", bytes_written, output_path);

    /* Write to file */
    if(!write_file(output_path, ncfg_buffer, bytes_written))
    {
        free(ncfg_buffer);
        ncfg_close(handle);
        return 1;
    }

    free(ncfg_buffer);
    ncfg_close(handle);

    /* Verify if requested */
    if(do_verify)
    {
        verify_file(output_path);
    }

    return 0;
}
