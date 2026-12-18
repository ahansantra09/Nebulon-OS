/*
 * ncfg_edit.c - NCFG Editor implementation.
 *
 * Interactive / scripted editor for .ncfg configuration files.
 * The command-line surface (usage, argv splitting) lives in cli.c;
 * this file owns the command implementations, the interactive loop
 * and main().
 *
 * Saving rewrites the file WITHOUT a signature (the trailer is
 * dropped by construction), so the save path reminds the operator to
 * run ncfg-sign before deploying.
 */

#include "ncfg_edit.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Set once main() sees that the file on disk carried a
 * NEB_SIG_BLOCK trailer: save then warns that it was dropped. */
static int g_had_signature = 0;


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
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    length = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(length <= 0)
    {
        fclose(f);
        return NULL;
    }

    buffer = (char *)malloc((size_t)length + 1);
    if(buffer == NULL)
    {
        fclose(f);
        return NULL;
    }

    if(fread(buffer, 1, (size_t)length, f) != (size_t)length)
    {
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
        return 0;
    }

    if(fwrite(data, 1, size, f) != size)
    {
        fclose(f);
        return 0;
    }

    fclose(f);

    return 1;
}


/* ================================================================
 * COMMANDS
 * ================================================================ */

static void
cmd_list(NCFG_HANDLE *handle)
{
    uint32_t i = 0;
    uint32_t j = 0;

    if(handle == NULL || handle->table == NULL)
    {
        printf("No configuration loaded\n");
        return;
    }

    printf("Configuration (%u sections, %u keys)\n",
           handle->table->section_count,
           handle->table->key_count);
    printf("====================\n");

    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        printf("\n[%s]\n", section->name);

        for(j = 0; j < section->entry_count; j++)
        {
            printf("  %s = %s\n",
                   section->entries[j].key,
                   section->entries[j].value);
        }
    }

    printf("\n");
}


static void
cmd_get(NCFG_HANDLE *handle, const char *section, const char *key)
{
    const char *value = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || section == NULL || key == NULL)
    {
        printf("Usage: get <section> <key>\n");
        return;
    }

    result = ncfg_get_value(handle, section, key, &value);
    if(result != NCFG_SUCCESS)
    {
        print_error("Get failed", result);
        return;
    }

    printf("[%s] %s = %s\n", section, key, value);
}


static void
cmd_set(NCFG_HANDLE *handle, const char *section,
        const char *key, const char *value)
{
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        printf("Usage: set <section> <key> <value>\n");
        return;
    }

    result = ncfg_set_value(handle, section, key, value);
    if(result != NCFG_SUCCESS)
    {
        print_error("Set failed", result);
        return;
    }

    printf("[%s] %s = %s\n", section, key, value);
}


static void
cmd_add_section(NCFG_HANDLE *handle, const char *name)
{
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || name == NULL)
    {
        printf("Usage: add-section <name>\n");
        return;
    }

    result = ncfg_add_section(handle, name);
    if(result != NCFG_SUCCESS)
    {
        print_error("Add section failed", result);
        return;
    }

    printf("Section [%s] added\n", name);
}


static void
cmd_remove_section(NCFG_HANDLE *handle, const char *name)
{
    uint32_t index = 0;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || name == NULL)
    {
        printf("Usage: remove-section <name>\n");
        return;
    }

    result = ncfg_find_section(handle, name, &index);
    if(result != NCFG_SUCCESS)
    {
        print_error("Section not found", result);
        return;
    }

    result = ncfg_remove_section(handle, index);
    if(result != NCFG_SUCCESS)
    {
        print_error("Remove section failed", result);
        return;
    }

    printf("Section [%s] removed\n", name);
}


static void
cmd_remove_key(NCFG_HANDLE *handle, const char *section, const char *key)
{
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || section == NULL || key == NULL)
    {
        printf("Usage: remove-key <section> <key>\n");
        return;
    }

    result = ncfg_remove_key(handle, section, key);
    if(result != NCFG_SUCCESS)
    {
        print_error("Remove key failed", result);
        return;
    }

    printf("[%s] %s removed\n", section, key);
}


static void
cmd_export(NCFG_HANDLE *handle, const char *output_path)
{
    size_t buffer_size = 64 * 1024;
    char *buffer = NULL;
    size_t bytes_written = 0;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || output_path == NULL)
    {
        printf("Usage: export <output.ini>\n");
        return;
    }

    buffer = (char *)malloc(buffer_size);
    if(buffer == NULL)
    {
        printf("Error: Out of memory\n");
        return;
    }

    result = ncfg_to_ini(handle, buffer, buffer_size, &bytes_written);
    if(result != NCFG_SUCCESS)
    {
        print_error("Export failed", result);
        free(buffer);
        return;
    }

    if(!write_file(output_path, buffer, bytes_written))
    {
        printf("Error: Failed to write %s\n", output_path);
        free(buffer);
        return;
    }

    printf("Exported %zu bytes to %s\n", bytes_written, output_path);

    free(buffer);
}


static void
cmd_info(NCFG_HANDLE *handle)
{
    if(handle == NULL || handle->table == NULL)
    {
        printf("No configuration loaded\n");
        return;
    }

    printf("NCFG Information\n");
    printf("================\n");
    printf("Magic:          0x%08X (NCFG)\n", handle->table->header.magic);
    printf("Version:        %u.%u\n",
           handle->table->header.version_major,
           handle->table->header.version_minor);
    printf("Sections:       %u\n", handle->table->section_count);
    printf("Total Keys:     %u\n", handle->table->key_count);
    printf("String Blob:    %u bytes\n", handle->table->header.string_size);
    printf("File Size:      %u bytes\n", ncfg_calculate_size(handle));
}


static void
cmd_save(NCFG_HANDLE *handle, const char *file_path)
{
    uint32_t ncfg_size = 0;
    void *ncfg_buffer = NULL;
    size_t bytes_written = 0;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    if(handle == NULL || file_path == NULL)
    {
        printf("Usage: save\n");
        return;
    }

    ncfg_size = ncfg_calculate_size(handle);

    ncfg_buffer = calloc(1, ncfg_size);
    if(ncfg_buffer == NULL)
    {
        printf("Error: Out of memory\n");
        return;
    }

    result = ncfg_write(handle, ncfg_buffer, ncfg_size, &bytes_written);
    if(result != NCFG_SUCCESS)
    {
        print_error("Save failed", result);
        free(ncfg_buffer);
        return;
    }

    if(!write_file(file_path, ncfg_buffer, bytes_written))
    {
        printf("Error: Failed to write %s\n", file_path);
        free(ncfg_buffer);
        return;
    }

    printf("Saved %zu bytes to %s\n", bytes_written, file_path);

    if(g_had_signature)
    {
        printf("note: the previous NEB_SIG_BLOCK was dropped by this "
               "save - run ncfg-sign before deploying\n");
        g_had_signature = 0;
    }

    free(ncfg_buffer);
}


/* ================================================================
 * INTERACTIVE LOOP
 * ================================================================ */

static void
interactive_loop(NCFG_HANDLE *handle, const char *file_path)
{
    char line[1024];
    char cmd[256];
    char arg1[256];
    char arg2[256];
    char arg3[512];

    printf("Nebulon Configuration Editor\n");
    printf("Type 'help' for commands, 'quit' to exit\n\n");

    while(1)
    {
        printf("ncfg> ");
        fflush(stdout);

        if(fgets(line, sizeof(line), stdin) == NULL)
        {
            break;
        }

        /* Remove newline */
        {
            size_t len = strlen(line);
            if(len > 0 && line[len - 1] == '\n')
            {
                line[len - 1] = '\0';
            }
        }

        /* Skip empty lines */
        if(strlen(line) == 0)
        {
            continue;
        }

        /* Parse command */
        arg1[0] = '\0';
        arg2[0] = '\0';
        arg3[0] = '\0';

        {
            int count = sscanf(line, "%255s %255s %255[^\n]", cmd, arg1, arg2);
            /* For set command, get the rest */
            if(count == 3 && strcmp(cmd, "set") == 0)
            {
                char *eq = strchr(line, '=');
                if(eq != NULL)
                {
                    eq++;
                    while(*eq == ' ') eq++;
                    strncpy(arg3, eq, sizeof(arg3) - 1);
                    arg3[sizeof(arg3) - 1] = '\0';
                    /* Trim trailing spaces */
                    {
                        size_t len = strlen(arg3);
                        while(len > 0 && arg3[len - 1] == ' ')
                        {
                            arg3[len - 1] = '\0';
                            len--;
                        }
                    }
                }
            }
        }

        if(strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0)
        {
            ncfgedit_usage("ncfg-edit");
        }
        else if(strcmp(cmd, "list") == 0 || strcmp(cmd, "ls") == 0)
        {
            cmd_list(handle);
        }
        else if(strcmp(cmd, "get") == 0)
        {
            if(arg1[0] == '\0' || arg2[0] == '\0')
            {
                printf("Usage: get <section> <key>\n");
            }
            else
            {
                cmd_get(handle, arg1, arg2);
            }
        }
        else if(strcmp(cmd, "set") == 0)
        {
            if(arg1[0] == '\0' || arg2[0] == '\0' || arg3[0] == '\0')
            {
                printf("Usage: set <section> <key> = <value>\n");
            }
            else
            {
                cmd_set(handle, arg1, arg2, arg3);
            }
        }
        else if(strcmp(cmd, "add-section") == 0)
        {
            if(arg1[0] == '\0')
            {
                printf("Usage: add-section <name>\n");
            }
            else
            {
                cmd_add_section(handle, arg1);
            }
        }
        else if(strcmp(cmd, "remove-section") == 0)
        {
            if(arg1[0] == '\0')
            {
                printf("Usage: remove-section <name>\n");
            }
            else
            {
                cmd_remove_section(handle, arg1);
            }
        }
        else if(strcmp(cmd, "remove-key") == 0)
        {
            if(arg1[0] == '\0' || arg2[0] == '\0')
            {
                printf("Usage: remove-key <section> <key>\n");
            }
            else
            {
                cmd_remove_key(handle, arg1, arg2);
            }
        }
        else if(strcmp(cmd, "export") == 0)
        {
            if(arg1[0] == '\0')
            {
                printf("Usage: export <output.ini>\n");
            }
            else
            {
                cmd_export(handle, arg1);
            }
        }
        else if(strcmp(cmd, "info") == 0)
        {
            cmd_info(handle);
        }
        else if(strcmp(cmd, "save") == 0)
        {
            cmd_save(handle, file_path);
        }
        else if(strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0)
        {
            printf("Goodbye.\n");
            break;
        }
        else
        {
            printf("Unknown command: %s (type 'help' for commands)\n", cmd);
        }
    }
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    NCFGEDIT_ARGS args;
    const char *file_path = NULL;
    int parsed = 0;
    int i = 0;
    char *file_content = NULL;
    size_t file_size = 0;
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    parsed = ncfgedit_parse(argc, argv, &args);

    if(parsed == 1)
    {
        ncfgedit_usage(argv[0]);
        return 0;
    }

    if(parsed != 0)
    {
        ncfgedit_usage(argv[0]);
        return 1;
    }

    file_path = args.file;

    /* Try to read existing file */
    file_content = read_file(file_path, &file_size);

    if(file_content != NULL)
    {
        /* Parse existing NCFG file */
        void *buffer = malloc(file_size);
        if(buffer == NULL)
        {
            printf("Error: Out of memory\n");
            free(file_content);
            return 1;
        }

        memcpy(buffer, file_content, file_size);
        free(file_content);

        result = ncfg_open(&handle, buffer, file_size);
        if(result != NCFG_SUCCESS)
        {
            printf("Error: Cannot parse %s: %s\n",
                   file_path, ncfg_error_string(result));
            free(buffer);
            return 1;
        }

        /* Allow modifications */
        handle->readonly = 0;

        /* On-disk file larger than the format's own file_size means a
         * NEB_SIG_BLOCK trailer rides on the file: the next save
         * rewrites without it (see cmd_save's warning). */
        if(file_size > (size_t)handle->table->header.file_size)
        {
            g_had_signature = 1;
        }

        printf("Loaded %s (%u sections, %u keys)\n",
               file_path,
               handle->table->section_count,
               handle->table->key_count);
    }
    else
    {
        /* Create new configuration */
        printf("Creating new configuration: %s\n", file_path);

        result = ncfg_create(&handle);
        if(result != NCFG_SUCCESS)
        {
            printf("Error: Cannot create configuration: %s\n",
                   ncfg_error_string(result));
            return 1;
        }
    }

    /* Execute commands or enter interactive mode */
    if(args.cmdc > 0)
    {
        /* Execute command-line commands - same command set as the
         * interactive loop. */
        for(i = 0; i < args.cmdc; i++)
        {
            if(strcmp(args.cmdv[i], "list") == 0)
            {
                cmd_list(handle);
            }
            else if(strcmp(args.cmdv[i], "info") == 0)
            {
                cmd_info(handle);
            }
            else if(strcmp(args.cmdv[i], "save") == 0)
            {
                cmd_save(handle, file_path);
            }
            else if(strcmp(args.cmdv[i], "help") == 0)
            {
                ncfgedit_usage(argv[0]);
            }
            else if(strcmp(args.cmdv[i], "get") == 0 && i + 2 < args.cmdc)
            {
                cmd_get(handle, args.cmdv[i + 1], args.cmdv[i + 2]);
                i += 2;
            }
            else if(strcmp(args.cmdv[i], "set") == 0 && i + 3 < args.cmdc)
            {
                cmd_set(handle, args.cmdv[i + 1], args.cmdv[i + 2],
                        args.cmdv[i + 3]);
                i += 3;
            }
            else if(strcmp(args.cmdv[i], "add-section") == 0 &&
                    i + 1 < args.cmdc)
            {
                cmd_add_section(handle, args.cmdv[i + 1]);
                i += 1;
            }
            else if(strcmp(args.cmdv[i], "remove-section") == 0 &&
                    i + 1 < args.cmdc)
            {
                cmd_remove_section(handle, args.cmdv[i + 1]);
                i += 1;
            }
            else if(strcmp(args.cmdv[i], "remove-key") == 0 &&
                    i + 2 < args.cmdc)
            {
                cmd_remove_key(handle, args.cmdv[i + 1], args.cmdv[i + 2]);
                i += 2;
            }
            else if(strcmp(args.cmdv[i], "export") == 0 && i + 1 < args.cmdc)
            {
                cmd_export(handle, args.cmdv[i + 1]);
                i += 1;
            }
            else
            {
                printf("Unknown command: %s\n", args.cmdv[i]);
            }
        }
    }
    else
    {
        /* Interactive mode */
        interactive_loop(handle, file_path);
    }

    ncfg_close(handle);

    return 0;
}
