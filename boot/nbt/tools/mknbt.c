/*
 * ============================================================
 * Nebulon Boot Table Utility
 *
 * Tool:
 * mknbt
 *
 * Purpose:
 * Create and edit .nbt boot tables.
 *
 * Uses:
 * libnbt
 *
 * Specification:
 * Phase 2.1
 * Nebulon Boot Table
 * ============================================================
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/nbt.h"



/*
 * Maximum temporary file size.
 */
#define MKNBT_BUFFER_SIZE \
    (1024 * 1024)



#define MKNBT_STRING_SIZE \
    (4096)



static char g_string_buffer[
    MKNBT_STRING_SIZE
];



/*
 * ------------------------------------------------------------
 * Command identifiers
 * ------------------------------------------------------------
 */

typedef enum
{

    COMMAND_UNKNOWN = 0,

    COMMAND_CREATE,

    COMMAND_ADD,

    COMMAND_REMOVE,

    COMMAND_UPDATE,

    COMMAND_LIST

} COMMAND;



/*
 * ------------------------------------------------------------
 * CLI context
 * ------------------------------------------------------------
 */

typedef struct
{

    COMMAND command;

    const char *file;

    const char *name;

    const char *nbm;

    const char *disk;

    const char *guid;

    uint32_t partition_id;

    uint32_t index;

    uint32_t flags;

    int32_t priority;

    uint8_t has_priority;

    uint8_t has_partition_id;

    uint8_t has_guid;

} CLI_CONTEXT;



/*
 * ------------------------------------------------------------
 * Forward declarations
 * ------------------------------------------------------------
 */

static int
parse_arguments(
    int argc,
    char **argv,
    CLI_CONTEXT *context
);



static int
command_create(
    CLI_CONTEXT *context
);



static int
command_add(
    CLI_CONTEXT *context
);



static int
command_remove(
    CLI_CONTEXT *context
);



static int
command_update(
    CLI_CONTEXT *context
);



static int
command_list(
    CLI_CONTEXT *context
);



static int
load_table(
    const char *path,
    NBT_TABLE *table,
    STRING_TABLE *strings
);



static int
save_table(
    const char *path,
    NBT_TABLE *table,
    STRING_TABLE *strings
);



static void
print_usage(
    void
);



/*
 * Extract partition GUID from GPT disk image.
 * Reads directly from the disk image without external tools.
 */
static int
get_partition_guid(
    const char *disk_path,
    uint32_t partition_num,
    NBT_GUID *guid
)
{
    FILE *f = NULL;
    uint8_t header[512];
    uint8_t entry[128];
    uint64_t entry_start = 0;
    uint32_t entry_size = 0;
    long offset = 0;
    int i = 0;

    if(disk_path == NULL || guid == NULL || partition_num == 0)
    {
        return -1;
    }

    f = fopen(disk_path, "rb");
    if(f == NULL)
    {
        printf("Cannot open disk image: %s\n", disk_path);
        return -1;
    }

    /* Read GPT header from LBA 1 (offset 512) */
    if(fseek(f, 512, SEEK_SET) != 0)
    {
        fclose(f);
        return -1;
    }

    if(fread(header, 1, 512, f) != 512)
    {
        fclose(f);
        return -1;
    }

    /* Verify GPT signature "EFI PART" */
    if(memcmp(header, "EFI PART", 8) != 0)
    {
        printf("Not a valid GPT disk image\n");
        fclose(f);
        return -1;
    }

    /* Get partition entry LBA and size */
    entry_start = *(uint64_t *)&header[72];
    entry_size = *(uint32_t *)&header[84];

    if(entry_size != 128)
    {
        printf("Unexpected partition entry size: %u\n", entry_size);
        fclose(f);
        return -1;
    }

    /* Seek to the partition entry */
    offset = (long)(entry_start * 512) + (long)((partition_num - 1) * entry_size);

    if(fseek(f, offset, SEEK_SET) != 0)
    {
        fclose(f);
        return -1;
    }

    if(fread(entry, 1, 128, f) != 128)
    {
        fclose(f);
        return -1;
    }

    fclose(f);

    /* Check if partition type GUID is all zeros (unused entry) */
    {
        uint8_t zeros[16] = {0};
        if(memcmp(entry, zeros, 16) == 0)
        {
            printf("Partition %u does not exist\n", partition_num);
            return -1;
        }
    }

    /* Copy unique partition GUID (offset 16-31 in entry) */
    memcpy(guid->data, &entry[16], 16);

    return 0;
}



static int
check_priority(
    NBT_TABLE *table,
    int32_t priority,
    uint32_t skip_index
);



/*
 * ------------------------------------------------------------
 * Program entry
 * ------------------------------------------------------------
 */

int
main(
    int argc,
    char **argv
)
{

    CLI_CONTEXT context;



    memset(
        &context,
        0,
        sizeof(context)
    );



    if(parse_arguments(
            argc,
            argv,
            &context) != 0)
    {
        print_usage();
        return 1;
    }



    switch(context.command)
    {

        case COMMAND_CREATE:
            return command_create(
                &context
            );



        case COMMAND_ADD:
            return command_add(
                &context
            );



        case COMMAND_REMOVE:
            return command_remove(
                &context
            );



        case COMMAND_UPDATE:
            return command_update(
                &context
            );



        case COMMAND_LIST:
            return command_list(
                &context
            );



        default:

            print_usage();
            return 1;

    }

}

/*
 * ------------------------------------------------------------
 * Print command usage
 * ------------------------------------------------------------
 */

static void
print_usage(
    void
)
{

    printf("\n");
    printf("Nebulon Boot Table Utility\n");
    printf("==========================\n\n");

    printf("Usage:\n\n");

    printf("  mknbt create <file>\n");
    printf("  mknbt add <file> --name <name> --nbm <path> --priority <n> [--default] [--active] [--recovery]\n");
    printf("  mknbt update <file> --index <n> [--name <name>] [--nbm <path>] [--priority <n>] [--flags]\n");
    printf("  mknbt remove <file> --index <n>\n");
    printf("  mknbt list <file>\n");

    printf("\n");

}





/*
 * ------------------------------------------------------------
 * Validate priority against table
 * ------------------------------------------------------------
 */

static int
check_priority(
    NBT_TABLE *table,
    int32_t priority,
    uint32_t skip_index
)
{

    if(priority != -1 && priority < 1)
    {
        printf("Invalid priority. Use -1 (recovery) or >= 1.\n");
        return 1;
    }



    if(priority == -1)
    {
        return 0;
    }



    uint32_t max_p = 0;
    uint32_t count = 0;

    for(uint32_t i = 0;
        i < table->header.entry_count;
        i++)
    {

        if(i == skip_index)
        {
            continue;
        }

        int32_t p =
            table->entries[i].priority;

        if(p < 1)
        {
            continue;
        }

        if(p == priority)
        {
            printf("Priority %d already in use.\n", priority);
            return 1;
        }

        if((uint32_t)p > max_p)
        {
            max_p = (uint32_t)p;
        }

        count++;

    }

    if(count > 0 && (uint32_t)priority > max_p + 1)
    {
        printf("Priority gap: cannot skip from %u to %d.\n",
            max_p, priority);
        return 1;
    }



    return 0;

}



/*
 * ------------------------------------------------------------
 * Parse command-line arguments
 * ------------------------------------------------------------
 */

static int
parse_arguments(
    int argc,
    char **argv,
    CLI_CONTEXT *context
)
{

    if(argc < 3)
    {
        return -1;
    }



    /*
     * Determine command
     */

    if(strcmp(argv[1], "create") == 0)
    {
        context->command =
            COMMAND_CREATE;
    }
    else
    if(strcmp(argv[1], "add") == 0)
    {
        context->command =
            COMMAND_ADD;
    }
    else
    if(strcmp(argv[1], "remove") == 0)
    {
        context->command =
            COMMAND_REMOVE;
    }
    else
    if(strcmp(argv[1], "update") == 0)
    {
        context->command =
            COMMAND_UPDATE;
    }
    else
    if(strcmp(argv[1], "list") == 0)
    {
        context->command =
            COMMAND_LIST;
    }
    else
    {
        return -1;
    }



    /*
     * Boot table path
     */

    context->file =
        argv[2];



    /*
     * Parse remaining options
     */

    for(int i = 3;
        i < argc;
        i++)
    {

        if(strcmp(argv[i], "--name") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->name =
                argv[++i];

            continue;
        }



        if(strcmp(argv[i], "--nbm") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->nbm =
                argv[++i];

            continue;
        }



        if(strcmp(argv[i], "--index") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->index =
                (uint32_t)
                strtoul(
                    argv[++i],
                    NULL,
                    10
                );

            continue;
        }



        if(strcmp(argv[i], "--default") == 0)
        {
            context->flags |=
                NBT_ENTRY_DEFAULT;

            continue;
        }



        if(strcmp(argv[i], "--active") == 0)
        {
            context->flags |=
                NBT_ENTRY_ACTIVE;

            continue;
        }



        if(strcmp(argv[i], "--recovery") == 0)
        {
            context->flags |=
                NBT_ENTRY_RECOVERY;

            continue;
        }



        if(strcmp(argv[i], "--priority") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->priority =
                (int32_t)
                strtol(
                    argv[++i],
                    NULL,
                    10
                );

            context->has_priority = 1;

            continue;
        }



        if(strcmp(argv[i], "--id") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->partition_id =
                (uint32_t)
                strtol(
                    argv[++i],
                    NULL,
                    10
                );

            context->has_partition_id = 1;

            continue;
        }



        if(strcmp(argv[i], "--disk") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->disk = argv[++i];

            continue;
        }


        if(strcmp(argv[i], "--guid") == 0)
        {

            if(i + 1 >= argc)
            {
                return -1;
            }

            context->guid = argv[++i];
            context->has_guid = 1;

            continue;
        }

    }



    return 0;

}

/*
 * ------------------------------------------------------------
 * Load an existing NBT table
 * ------------------------------------------------------------
 */

static int
load_table(
    const char *path,
    NBT_TABLE *table,
    STRING_TABLE *strings
)
{

    FILE *file;

    file =
        fopen(
            path,
            "rb"
        );



    if(file == NULL)
    {
        return -1;
    }



    memset(
        table,
        0,
        sizeof(NBT_TABLE)
    );



    /*
     * Read header first to get layout info
     */
    if(fread(
            &table->header,
            sizeof(NBT_HEADER),
            1,
            file) != 1)
    {
        fclose(file);
        return -1;
    }



    /*
     * Read metadata
     */
    if(fread(
            &table->metadata,
            sizeof(NBT_METADATA),
            1,
            file) != 1)
    {
        fclose(file);
        return -1;
    }



    /*
     * Read entries
     */
    if(table->header.entry_count > 0)
    {

        if(fread(
                table->entries,
                sizeof(NBT_ENTRY),
                table->header.entry_count,
                file) != table->header.entry_count)
        {
            fclose(file);
            return -1;
        }

    }



    /*
     * Read string table
     */
    if(table->header.string_table_size > 0)
    {

        if(table->header.string_table_size >
           MKNBT_STRING_SIZE)
        {
            fclose(file);
            return -1;
        }


        if(fread(
                g_string_buffer,
                1,
                table->header.string_table_size,
                file) != table->header.string_table_size)
        {
            fclose(file);
            return -1;
        }


        string_table_load(
            strings,
            g_string_buffer,
            table->header.string_table_size
        );

    }



    fclose(file);



    return 0;

}





/*
 * ------------------------------------------------------------
 * Save an NBT table
 * ------------------------------------------------------------
 */

static int
save_table(
    const char *path,
    NBT_TABLE *table,
    STRING_TABLE *strings
)
{

    FILE *file;

    file =
        fopen(
            path,
            "wb"
        );



    if(file == NULL)
    {
        return -1;
    }



    NBT_HANDLE handle;

    handle.table =
        table;

    handle.size =
        sizeof(NBT_TABLE);

    handle.readonly =
        0;



    handle.strings.data =
        strings->data;

    handle.strings.size =
        strings->size;

    handle.strings.capacity =
        strings->capacity;



    uint8_t buffer[
        MKNBT_BUFFER_SIZE
    ];



    if(nbt_write(
            &handle,
            buffer,
            sizeof(buffer))
        != NBT_SUCCESS)
    {
        fclose(file);
        return -1;
    }



    fwrite(
        buffer,
        1,
        table->header.table_size,
        file
    );



    fclose(file);



    return 0;

}





/*
 * ------------------------------------------------------------
 * Create a new boot table
 * ------------------------------------------------------------
 */

static int
command_create(
    CLI_CONTEXT *context
)
{

    NBT_TABLE table;



    memset(
        &table,
        0,
        sizeof(NBT_TABLE)
    );



    table.header.magic =
        NBT_MAGIC;

    table.header.version_major =
        NBT_VERSION_MAJOR;

    table.header.version_minor =
        NBT_VERSION_MINOR;

    table.header.header_size =
        sizeof(NBT_HEADER);

    table.header.entry_count =
        0;

    table.header.table_size =
        nbt_calculate_size(0);



    STRING_TABLE strings;

    string_table_init(&strings, g_string_buffer, MKNBT_STRING_SIZE);



    if(save_table(
            context->file,
            &table,
            &strings) != 0)
    {
        printf(
            "Failed to create '%s'\n",
            context->file
        );

        string_table_free(&strings);
        return 1;
    }



    string_table_free(&strings);



    printf(
        "Created %s\n",
        context->file
    );



    return 0;

}

/*
 * ------------------------------------------------------------
 * Add boot entry
 * ------------------------------------------------------------
 */

static int
command_add(
    CLI_CONTEXT *context
)
{

    NBT_TABLE table;
    NBT_HANDLE handle;
    NBT_ENTRY entry;
    STRING_TABLE strings;

    memset(&table, 0, sizeof(table));
    memset(&entry, 0, sizeof(entry));
    string_table_init(&strings, g_string_buffer, MKNBT_STRING_SIZE);



    if(load_table(context->file, &table, &strings) != 0)
    {
        printf("Unable to load %s\n", context->file);
        string_table_free(&strings);
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    handle.strings.data = strings.data;
    handle.strings.size = strings.size;
    handle.strings.capacity = strings.capacity;



    if(context->name != NULL)
    {
        uint32_t offset, length;

        if(string_table_add(
                &handle.strings,
                context->name,
                &offset,
                &length) != NBT_SUCCESS)
        {
            printf("Failed to add name string.\n");
            string_table_free(&strings);
            return 1;
        }

        entry.name_offset = offset;
        entry.name_length = length;
    }



    if(context->nbm != NULL)
    {
        uint32_t offset, length;

        if(string_table_add(
                &handle.strings,
                context->nbm,
                &offset,
                &length) != NBT_SUCCESS)
        {
            printf("Failed to add path string.\n");
            string_table_free(&strings);
            return 1;
        }

        entry.path_offset = offset;
        entry.path_length = length;
    }



    entry.flags =
        context->flags;



    if(context->has_partition_id)
    {
        const char *disk_path = context->disk ? context->disk : "../../vm/nebulon.img";

        if(get_partition_guid(disk_path, context->partition_id, &entry.id) != 0)
        {
            printf("Failed to get partition %u GUID from %s\n",
                   context->partition_id, disk_path);
            string_table_free(&strings);
            return 1;
        }

        printf("Extracted GUID from partition %u: %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
               context->partition_id,
               entry.id.data[3], entry.id.data[2],
               entry.id.data[1], entry.id.data[0],
               entry.id.data[5], entry.id.data[4],
               entry.id.data[7], entry.id.data[6],
               entry.id.data[8], entry.id.data[9],
               entry.id.data[10], entry.id.data[11],
               entry.id.data[12], entry.id.data[13],
               entry.id.data[14], entry.id.data[15]);
    }


    if(context->has_guid && !context->has_partition_id)
    {
        /* Parse manual GUID: xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx */
        const char *g = context->guid;
        uint32_t vals[16];
        int idx = 0;

        while(*g && idx < 16)
        {
            if(*g == '-')
            {
                g++;
                continue;
            }

            uint32_t val = 0;
            for(int nibble = 0; nibble < 2 && *g; nibble++)
            {
                char c = *g++;
                if(c >= '0' && c <= '9')
                    val = (val << 4) | (c - '0');
                else if(c >= 'A' && c <= 'F')
                    val = (val << 4) | (c - 'A' + 10);
                else if(c >= 'a' && c <= 'f')
                    val = (val << 4) | (c - 'a' + 10);
                else
                    break;
            }

            if(idx < 16)
                vals[idx++] = val;
        }

        if(idx < 16)
        {
            printf("Invalid GUID format: %s\n", context->guid);
            string_table_free(&strings);
            return 1;
        }

        /* Convert mixed-endian GUID to raw bytes */
        entry.id.data[0] = (uint8_t)(vals[0] & 0xFF);
        entry.id.data[1] = (uint8_t)((vals[0] >> 8) & 0xFF);
        entry.id.data[2] = (uint8_t)((vals[0] >> 16) & 0xFF);
        entry.id.data[3] = (uint8_t)((vals[0] >> 24) & 0xFF);

        entry.id.data[4] = (uint8_t)(vals[1] & 0xFF);
        entry.id.data[5] = (uint8_t)((vals[1] >> 8) & 0xFF);

        entry.id.data[6] = (uint8_t)(vals[2] & 0xFF);
        entry.id.data[7] = (uint8_t)((vals[2] >> 8) & 0xFF);

        entry.id.data[8] = (uint8_t)vals[3];
        entry.id.data[9] = (uint8_t)vals[4];
        entry.id.data[10] = (uint8_t)vals[5];
        entry.id.data[11] = (uint8_t)vals[6];
        entry.id.data[12] = (uint8_t)vals[7];
        entry.id.data[13] = (uint8_t)vals[8];
        entry.id.data[14] = (uint8_t)vals[9];
        entry.id.data[15] = (uint8_t)vals[10];

        printf("Manual GUID set: %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
               entry.id.data[3], entry.id.data[2],
               entry.id.data[1], entry.id.data[0],
               entry.id.data[5], entry.id.data[4],
               entry.id.data[7], entry.id.data[6],
               entry.id.data[8], entry.id.data[9],
               entry.id.data[10], entry.id.data[11],
               entry.id.data[12], entry.id.data[13],
               entry.id.data[14], entry.id.data[15]);
    }



    if(context->has_priority)
    {
        entry.priority =
            context->priority;
    }
    else
    {
        entry.priority = -1;
    }



    if(entry.priority == -1 &&
       (entry.flags & NBT_ENTRY_ACTIVE))
    {
        printf("Priority -1 entries cannot be active.\n");
        string_table_free(&strings);
        return 1;
    }



    if(entry.priority == 0)
    {
        printf("Invalid priority. Use -1 (recovery) or >= 1.\n");
        string_table_free(&strings);
        return 1;
    }



    if(entry.priority >= 1)
    {
        if(check_priority(
                &table,
                entry.priority,
                0xFFFFFFFF))
        {
            string_table_free(&strings);
            return 1;
        }
    }



    if(nbt_add_entry(
            &handle,
            &entry)
        != NBT_SUCCESS)
    {
        printf("Failed to add entry.\n");
        string_table_free(&strings);
        return 1;
    }



    strings.data = handle.strings.data;
    strings.size = handle.strings.size;
    strings.capacity = handle.strings.capacity;



    save_table(
        context->file,
        &table,
        &strings
    );



    string_table_free(&strings);



    printf("Entry added.\n");

    return 0;

}





/*
 * ------------------------------------------------------------
 * Update boot entry
 * ------------------------------------------------------------
 */

static int
command_update(
    CLI_CONTEXT *context
)
{

    NBT_TABLE table;
    NBT_HANDLE handle;
    NBT_ENTRY entry;
    STRING_TABLE strings;



    memset(&table,0,sizeof(table));
    memset(&entry,0,sizeof(entry));
    string_table_init(&strings, g_string_buffer, MKNBT_STRING_SIZE);



    if(load_table(
            context->file,
            &table,
            &strings))
    {
        string_table_free(&strings);
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    handle.strings.data = strings.data;
    handle.strings.size = strings.size;
    handle.strings.capacity = strings.capacity;



    if(nbt_get_entry(
            &handle,
            context->index,
            &entry)
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    if(context->name)
    {
        uint32_t offset, length;

        if(string_table_add(
                &handle.strings,
                context->name,
                &offset,
                &length) != NBT_SUCCESS)
        {
            printf("Failed to add name string.\n");
            string_table_free(&strings);
            return 1;
        }

        entry.name_offset = offset;
        entry.name_length = length;
    }



    if(context->nbm)
    {
        uint32_t offset, length;

        if(string_table_add(
                &handle.strings,
                context->nbm,
                &offset,
                &length) != NBT_SUCCESS)
        {
            printf("Failed to add path string.\n");
            string_table_free(&strings);
            return 1;
        }

        entry.path_offset = offset;
        entry.path_length = length;
    }



    if(context->flags)
    {
        entry.flags =
            context->flags;
    }



    if(context->has_priority)
    {
        entry.priority =
            context->priority;
    }



    if(entry.priority == -1 &&
       (entry.flags & NBT_ENTRY_ACTIVE))
    {
        printf("Priority -1 entries cannot be active.\n");
        string_table_free(&strings);
        return 1;
    }



    if(entry.priority == 0)
    {
        printf("Invalid priority. Use -1 (recovery) or >= 1.\n");
        string_table_free(&strings);
        return 1;
    }



    if(entry.priority >= 1)
    {
        if(check_priority(
                &table,
                entry.priority,
                context->index))
        {
            string_table_free(&strings);
            return 1;
        }
    }



    if(context->has_partition_id)
    {
        const char *disk_path = context->disk ? context->disk : "../../vm/nebulon.img";

        if(get_partition_guid(disk_path, context->partition_id, &entry.id) != 0)
        {
            printf("Failed to get partition %u GUID from %s\n",
                   context->partition_id, disk_path);
            string_table_free(&strings);
            return 1;
        }

        printf("Updated GUID from partition %u: %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
               context->partition_id,
               entry.id.data[3], entry.id.data[2],
               entry.id.data[1], entry.id.data[0],
               entry.id.data[5], entry.id.data[4],
               entry.id.data[7], entry.id.data[6],
               entry.id.data[8], entry.id.data[9],
               entry.id.data[10], entry.id.data[11],
               entry.id.data[12], entry.id.data[13],
               entry.id.data[14], entry.id.data[15]);
    }


    if(context->has_guid && !context->has_partition_id)
    {
        const char *g = context->guid;
        uint32_t vals[16];
        int idx = 0;

        while(*g && idx < 16)
        {
            if(*g == '-')
            {
                g++;
                continue;
            }

            uint32_t val = 0;
            for(int nibble = 0; nibble < 2 && *g; nibble++)
            {
                char c = *g++;
                if(c >= '0' && c <= '9')
                    val = (val << 4) | (c - '0');
                else if(c >= 'A' && c <= 'F')
                    val = (val << 4) | (c - 'A' + 10);
                else if(c >= 'a' && c <= 'f')
                    val = (val << 4) | (c - 'a' + 10);
                else
                    break;
            }

            if(idx < 16)
                vals[idx++] = val;
        }

        if(idx < 16)
        {
            printf("Invalid GUID format: %s\n", context->guid);
            string_table_free(&strings);
            return 1;
        }

        entry.id.data[0] = (uint8_t)(vals[0] & 0xFF);
        entry.id.data[1] = (uint8_t)((vals[0] >> 8) & 0xFF);
        entry.id.data[2] = (uint8_t)((vals[0] >> 16) & 0xFF);
        entry.id.data[3] = (uint8_t)((vals[0] >> 24) & 0xFF);

        entry.id.data[4] = (uint8_t)(vals[1] & 0xFF);
        entry.id.data[5] = (uint8_t)((vals[1] >> 8) & 0xFF);

        entry.id.data[6] = (uint8_t)(vals[2] & 0xFF);
        entry.id.data[7] = (uint8_t)((vals[2] >> 8) & 0xFF);

        entry.id.data[8] = (uint8_t)vals[3];
        entry.id.data[9] = (uint8_t)vals[4];
        entry.id.data[10] = (uint8_t)vals[5];
        entry.id.data[11] = (uint8_t)((vals[6] >> 24) & 0xFF);
        entry.id.data[12] = (uint8_t)((vals[6] >> 16) & 0xFF);
        entry.id.data[13] = (uint8_t)((vals[6] >> 8) & 0xFF);
        entry.id.data[14] = (uint8_t)(vals[6] & 0xFF);
        entry.id.data[15] = (uint8_t)(vals[7] & 0xFF);

        printf("Manual GUID set: %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
               entry.id.data[3], entry.id.data[2],
               entry.id.data[1], entry.id.data[0],
               entry.id.data[5], entry.id.data[4],
               entry.id.data[7], entry.id.data[6],
               entry.id.data[8], entry.id.data[9],
               entry.id.data[10], entry.id.data[11],
               entry.id.data[12], entry.id.data[13],
               entry.id.data[14], entry.id.data[15]);
    }


    if(nbt_update_entry(
            &handle,
            context->index,
            &entry)
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    strings.data = handle.strings.data;
    strings.size = handle.strings.size;
    strings.capacity = handle.strings.capacity;



    save_table(
        context->file,
        &table,
        &strings
    );



    string_table_free(&strings);



    printf("Entry updated.\n");



    return 0;

}





/*
 * ------------------------------------------------------------
 * Remove boot entry
 * ------------------------------------------------------------
 */

static int
command_remove(
    CLI_CONTEXT *context
)
{

    NBT_TABLE table;
    NBT_HANDLE handle;
    STRING_TABLE strings;



    memset(&table,0,sizeof(table));
    string_table_init(&strings, g_string_buffer, MKNBT_STRING_SIZE);



    if(load_table(
            context->file,
            &table,
            &strings))
    {
        string_table_free(&strings);
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    handle.strings.data = strings.data;
    handle.strings.size = strings.size;
    handle.strings.capacity = strings.capacity;



    if(nbt_remove_entry(
            &handle,
            context->index)
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    strings.data = handle.strings.data;
    strings.size = handle.strings.size;
    strings.capacity = handle.strings.capacity;



    save_table(
        context->file,
        &table,
        &strings
    );



    string_table_free(&strings);



    printf("Entry removed.\n");



    return 0;

}





/*
 * ------------------------------------------------------------
 * List boot entries
 * ------------------------------------------------------------
 */

static int
command_list(
    CLI_CONTEXT *context
)
{

    NBT_TABLE table;
    NBT_HANDLE handle;
    STRING_TABLE strings;



    memset(
        &table,
        0,
        sizeof(table)
    );

    string_table_init(&strings, g_string_buffer, MKNBT_STRING_SIZE);



    if(load_table(
            context->file,
            &table,
            &strings))
    {
        string_table_free(&strings);
        return 1;
    }



    if(nbt_open(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    handle.strings.data = strings.data;
    handle.strings.size = strings.size;
    handle.strings.capacity = strings.capacity;



    printf("\n");
    printf("Boot Entries\n");
    printf("============\n\n");



    for(uint32_t i = 0;
        i < table.header.entry_count;
        i++)
    {

        NBT_ENTRY entry;



        if(nbt_get_entry(
                &handle,
                i,
                &entry)
            != NBT_SUCCESS)
        {
            continue;
        }



        printf(
            "[%u]\n",
            i
        );



        const char *name = NULL;

        string_table_get(
            &handle.strings,
            entry.name_offset,
            entry.name_length,
            &name
        );

        printf(
            "Name : %s\n",
            name ? name : ""
        );



        /* Display ID if set (non-zero) */
        {
            uint8_t zero_guid[16] = {0};
            if(memcmp(entry.id.data, zero_guid, 16) != 0)
            {
                printf(
                    "ID   : %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
                    entry.id.data[3], entry.id.data[2],
                    entry.id.data[1], entry.id.data[0],
                    entry.id.data[5], entry.id.data[4],
                    entry.id.data[7], entry.id.data[6],
                    entry.id.data[8], entry.id.data[9],
                    entry.id.data[10], entry.id.data[11],
                    entry.id.data[12], entry.id.data[13],
                    entry.id.data[14], entry.id.data[15]
                );
            }
        }



        const char *path = NULL;

        string_table_get(
            &handle.strings,
            entry.path_offset,
            entry.path_length,
            &path
        );

        printf(
            "NBM  : %s\n",
            path ? path : ""
        );



        printf(
            "Flags: 0x%08X\n",
            entry.flags
        );



        printf(
            "Prio : %d\n",
            entry.priority
        );



        printf("\n");

    }



    string_table_free(&strings);



    return 0;

}
