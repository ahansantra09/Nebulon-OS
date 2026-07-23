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
 *
 * Only used by this host utility.
 */
#define MKNBT_BUFFER_SIZE \
    (1024 * 1024)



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

    uint32_t index;

    uint32_t flags;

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
    NBT_TABLE *table
);



static int
save_table(
    const char *path,
    NBT_TABLE *table
);



static void
print_usage(
    void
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
    printf("  mknbt add <file> --name <name> --nbm <path>\n");
    printf("  mknbt update <file> --index <n> --name <name> --nbm <path>\n");
    printf("  mknbt remove <file> --index <n>\n");
    printf("  mknbt list <file>\n");

    printf("\n");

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



        if(strcmp(argv[i], "--debug") == 0)
        {
            context->flags |=
                NBT_ENTRY_DEBUG;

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
    NBT_TABLE *table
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



    if(fread(
            table,
            1,
            sizeof(NBT_TABLE),
            file) == 0)
    {
        fclose(file);
        return -1;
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
    NBT_TABLE *table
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



    if(save_table(
            context->file,
            &table) != 0)
    {
        printf(
            "Failed to create '%s'\n",
            context->file
        );

        return 1;
    }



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

    memset(&table, 0, sizeof(table));
    memset(&entry, 0, sizeof(entry));



    if(load_table(context->file, &table) != 0)
    {
        printf("Unable to load %s\n", context->file);
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        return 1;
    }



    if(context->name != NULL)
    {
        strncpy(
            entry.name,
            context->name,
            NBT_NAME_LENGTH - 1
        );
    }



    if(context->nbm != NULL)
    {
        strncpy(
            entry.nbm_path,
            context->nbm,
            NBT_PATH_LENGTH - 1
        );
    }



    entry.flags =
        context->flags;



    if(nbt_add_entry(
            &handle,
            &entry)
        != NBT_SUCCESS)
    {
        printf("Failed to add entry.\n");
        return 1;
    }



    save_table(
        context->file,
        &table
    );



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



    memset(&table,0,sizeof(table));



    if(load_table(
            context->file,
            &table))
    {
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        return 1;
    }



    if(nbt_get_entry(
            &handle,
            context->index,
            &entry)
        != NBT_SUCCESS)
    {
        return 1;
    }



    if(context->name)
    {
        strncpy(
            entry.name,
            context->name,
            NBT_NAME_LENGTH-1
        );
    }



    if(context->nbm)
    {
        strncpy(
            entry.nbm_path,
            context->nbm,
            NBT_PATH_LENGTH-1
        );
    }



    if(context->flags)
    {
        entry.flags =
            context->flags;
    }



    if(nbt_update_entry(
            &handle,
            context->index,
            &entry)
        != NBT_SUCCESS)
    {
        return 1;
    }



    save_table(
        context->file,
        &table
    );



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



    memset(&table,0,sizeof(table));



    if(load_table(
            context->file,
            &table))
    {
        return 1;
    }



    if(nbt_open_rw(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        return 1;
    }



    if(nbt_remove_entry(
            &handle,
            context->index)
        != NBT_SUCCESS)
    {
        return 1;
    }



    save_table(
        context->file,
        &table
    );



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



    memset(
        &table,
        0,
        sizeof(table)
    );



    if(load_table(
            context->file,
            &table))
    {
        return 1;
    }



    if(nbt_open(
            &handle,
            &table,
            sizeof(table))
        != NBT_SUCCESS)
    {
        return 1;
    }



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



        printf(
            "Name : %s\n",
            entry.name
        );



        printf(
            "NBM  : %s\n",
            entry.nbm_path
        );



        printf(
            "Flags: 0x%08X\n",
            entry.flags
        );



        printf("\n");

    }



    return 0;

}
