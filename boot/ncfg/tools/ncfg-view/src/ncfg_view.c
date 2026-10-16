/*
 * ncfg_view.c - NCFG Viewer implementation.
 *
 * Displays .ncfg configuration files in human-readable format.
 * The command-line surface (usage, option parsing) lives in cli.c;
 * this file owns the view formats and main().
 *
 * Views: default (layout + signature status), --raw, --strings,
 * --crc, --json.
 */

#include "ncfg_view.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ncfg.h"
#include "ncfg_loader.h"
#include "neb_sign.h"     /* NEB_SIG_BLOCK trailer constants only */


/* ================================================================
 * FILE I/O
 * ================================================================ */

static void *
read_file(const char *path, size_t *size)
{
    FILE *f = NULL;
    long length = 0;
    void *buffer = NULL;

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

    buffer = malloc((size_t)length);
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

    *size = (size_t)length;
    fclose(f);

    return buffer;
}


/* ================================================================
 * VIEW FORMATS
 * ================================================================ */

static void
view_default(NCFG_LOADER_HANDLE *loader)
{
    uint32_t i = 0;
    uint32_t j = 0;

    printf("Nebulon Configuration File\n");
    printf("==========================\n");
    printf("Version:    %u.%u\n",
           loader->header->version_major,
           loader->header->version_minor);
    printf("Sections:   %u\n", loader->header->section_count);
    printf("Keys:       %u\n", loader->header->key_count);
    printf("Strings:    %u bytes\n", loader->header->string_size);
    printf("File Size:  %u bytes\n", loader->header->file_size);
    printf("Mutable:    %s\n",
           loader->header->mutable_offset != 0
               ? "yes (tail of the string blob is CRC32-only)"
               : "no (whole file before the security block)");

    if(loader->header->flags & NCFG_FLAG_READONLY)
        printf("Flags:      READONLY\n");

    /* Signature status: a NEB_SIG_BLOCK trailer rides on the file. */
    {
        int trailer = 0;

        if(loader->size >= (uint32_t)loader->header->file_size +
                           NEB_SIG_BLOCK_SIZE)
        {
            const NEB_SIG_BLOCK *blk =
                (const NEB_SIG_BLOCK *)((const uint8_t *)loader->data +
                                        loader->size - NEB_SIG_BLOCK_SIZE);

            if(blk->commit_marker == NEB_SIG_COMMIT_MARKER)
            {
                int b;

                printf("Signed:     NEB_SIG_BLOCK key_id=");
                for(b = 0; b < 8; b++)
                {
                    printf("%02x", blk->key_id[b]);
                }
                printf("%s\n",
                       (loader->header->flags & NCFG_FLAG_SIGNED)
                           ? "" : " (header SIGNED flag NOT set!)");
                trailer = 1;
            }
        }

        if(!trailer)
        {
            printf("Signed:     no - run ncfg-sign before deploying%s\n",
                   (loader->header->flags & NCFG_FLAG_SIGNED)
                       ? " (header SIGNED flag set but no trailer!)"
                       : "");
        }
    }

    printf("\n");

    for(i = 0; i < loader->header->section_count; i++)
    {
        const NCFG_SECTION *section = &loader->sections[i];
        const char *name = ncfg_loader_get_string(
            loader,
            section->name_offset,
            section->name_length
        );

        printf("[%s]\n", name ? name : "(unknown)");

        for(j = 0; j < section->key_count; j++)
        {
            uint32_t key_idx = section->key_start_index + j;
            const char *key_name = ncfg_loader_get_string(
                loader,
                loader->keys[key_idx].key_offset,
                loader->keys[key_idx].key_length
            );
            const char *value = ncfg_loader_get_string(
                loader,
                loader->keys[key_idx].value_offset,
                loader->keys[key_idx].value_length
            );

            printf("  %s = %s\n",
                   key_name ? key_name : "?",
                   value ? value : "(null)");
        }

        printf("\n");
    }
}


static void
view_raw(NCFG_LOADER_HANDLE *loader)
{
    uint32_t i = 0;

    printf("NCFG Raw Layout\n");
    printf("===============\n\n");

    printf("HEADER (offset 0x0000, size %u)\n", NCFG_HEADER_SIZE);
    printf("  magic:          0x%08X\n", loader->header->magic);
    printf("  version:        %u.%u\n",
           loader->header->version_major,
           loader->header->version_minor);
    printf("  file_size:      %u\n", loader->header->file_size);
    printf("  section_count:  %u\n", loader->header->section_count);
    printf("  key_count:      %u\n", loader->header->key_count);
    printf("  section_offset: 0x%08X\n", loader->header->section_offset);
    printf("  key_offset:     0x%08X\n", loader->header->key_offset);
    printf("  string_offset:  0x%08X\n", loader->header->string_offset);
    printf("  string_size:    %u\n", loader->header->string_size);
    printf("  security_offset:0x%08X\n", loader->header->security_offset);
    printf("  mutable_offset: 0x%08X\n", loader->header->mutable_offset);
    printf("  flags:          0x%08X%s%s\n", loader->header->flags,
           (loader->header->flags & NCFG_FLAG_SIGNED) ? " SIGNED" : "",
           (loader->header->flags & NCFG_FLAG_READONLY) ? " READONLY" : "");

    printf("\nSECTIONS (offset 0x%08X, %u entries)\n",
           loader->header->section_offset,
           loader->header->section_count);

    for(i = 0; i < loader->header->section_count; i++)
    {
        const NCFG_SECTION *sec = &loader->sections[i];
        const char *name = ncfg_loader_get_string(
            loader, sec->name_offset, sec->name_length
        );

        printf("  [%u] name_offset=%u name_length=%u key_count=%u key_start=%u name=\"%s\"\n",
               i, sec->name_offset, sec->name_length,
               sec->key_count, sec->key_start_index,
               name ? name : "?");
    }

    printf("\nKEYS (offset 0x%08X, %u entries)\n",
           loader->header->key_offset,
           loader->header->key_count);

    for(i = 0; i < loader->header->key_count; i++)
    {
        const NCFG_KEY *key = &loader->keys[i];
        const char *kname = ncfg_loader_get_string(
            loader, key->key_offset, key->key_length
        );
        const char *value = ncfg_loader_get_string(
            loader, key->value_offset, key->value_length
        );

        printf("  [%u] key_off=%u key_len=%u val_type=%u val_off=%u val_len=%u flags=0x%04X%s key=\"%s\" val=\"%s\"\n",
               i, key->key_offset, key->key_length,
               key->value_type, key->value_offset, key->value_length,
               key->flags,
               (key->flags & NCFG_KEY_MUTABLE) ? " MUTABLE" : "",
               kname ? kname : "?",
               value ? value : "?");
    }

    printf("\nSTRING BLOB (offset 0x%08X, %u bytes)\n",
           loader->header->string_offset,
           loader->header->string_size);

    printf("\nSECURITY (offset 0x%08X)\n", loader->header->security_offset);
    printf("  checksum: 0x%08X\n", loader->security->checksum);
    printf("  algorithm: %u\n", loader->security->signature_algorithm);
}


static void
view_strings(NCFG_LOADER_HANDLE *loader)
{
    uint32_t offset = 0;
    uint32_t i = 0;

    printf("String Blob (%u bytes)\n", loader->header->string_size);
    printf("======================\n\n");

    for(i = 0; i < loader->header->string_size; i++)
    {
        char c = loader->strings[i];

        if(c == '\0')
        {
            printf("  [0x%04X] (null)\n", offset);
            offset++;
        }
        else
        {
            /* Find the end of this string */
            uint32_t start = i;
            while(i < loader->header->string_size && loader->strings[i] != '\0')
            {
                i++;
            }

            printf("  [0x%04X] \"%.*s\"\n",
                   offset,
                   (int)(i - start),
                   &loader->strings[start]);

            offset += (i - start) + 1;
        }
    }
}


static void
view_crc(NCFG_LOADER_HANDLE *loader)
{
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    printf("CRC32 Checksum Verification\n");
    printf("===========================\n\n");

    printf("Stored checksum:    0x%08X\n", loader->security->checksum);

    result = ncfg_loader_verify_checksum(loader);
    if(result == NCFG_SUCCESS)
    {
        printf("Verification:       PASSED\n");
    }
    else
    {
        printf("Verification:       FAILED (%s)\n", ncfg_error_string(result));
    }
}


static void
view_json(NCFG_LOADER_HANDLE *loader)
{
    uint32_t i = 0;
    uint32_t j = 0;

    printf("{\n");
    printf("  \"version\": \"%u.%u\",\n",
           loader->header->version_major,
           loader->header->version_minor);
    printf("  \"sections\": {\n");

    for(i = 0; i < loader->header->section_count; i++)
    {
        const NCFG_SECTION *section = &loader->sections[i];
        const char *name = ncfg_loader_get_string(
            loader,
            section->name_offset,
            section->name_length
        );

        printf("    \"%s\": {\n", name ? name : "unknown");

        for(j = 0; j < section->key_count; j++)
        {
            uint32_t key_idx = section->key_start_index + j;
            const char *key_name = ncfg_loader_get_string(
                loader,
                loader->keys[key_idx].key_offset,
                loader->keys[key_idx].key_length
            );
            const char *value = ncfg_loader_get_string(
                loader,
                loader->keys[key_idx].value_offset,
                loader->keys[key_idx].value_length
            );

            printf("      \"%s\": \"%s\"%s\n",
                   key_name ? key_name : "?",
                   value ? value : "",
                   j + 1 < (uint32_t)section->key_count ? "," : "");
        }

        printf("    }%s\n", i < loader->header->section_count - 1 ? "," : "");
    }

    printf("  }\n");
    printf("}\n");
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    NCFGVIEW_ARGS args;
    void *buffer = NULL;
    size_t file_size = 0;
    NCFG_LOADER_HANDLE loader;
    NCFG_ERROR_CODE result;
    int parsed = 0;

    parsed = ncfgview_parse(argc, argv, &args);

    if(parsed == 1)
    {
        ncfgview_usage(argv[0]);
        return 0;
    }

    if(parsed != 0)
    {
        ncfgview_usage(argv[0]);
        return 1;
    }

    /* Read file */
    buffer = read_file(args.file, &file_size);
    if(buffer == NULL)
    {
        return 1;
    }

    /* Open with loader */
    result = ncfg_loader_open(&loader, buffer, (uint32_t)file_size);
    if(result != NCFG_SUCCESS)
    {
        printf("Error: Cannot parse NCFG: %s\n", ncfg_error_string(result));
        free(buffer);
        return 1;
    }

    /* Display */
    if(args.raw)
    {
        view_raw(&loader);
    }
    else if(args.strings)
    {
        view_strings(&loader);
    }
    else if(args.crc)
    {
        view_crc(&loader);
    }
    else if(args.json)
    {
        view_json(&loader);
    }
    else
    {
        view_default(&loader);
    }

    ncfg_loader_close(&loader);
    free(buffer);

    return 0;
}
