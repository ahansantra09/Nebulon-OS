/*
 * cli.c - command-line parsing and dispatch for mknbt.
 *
 * mknbt creates and edits .nbt boot tables only; it links libnbt.a,
 * the same implementation nebuloader validates tables with.
 * Split out of the original single-file tool: the command
 * implementations live in mknbt.c.
 */

#include "mknbt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static int
parse_arguments(
    int argc,
    char **argv,
    CLI_CONTEXT *context
);



static void
print_usage(void);



int
main(
    int argc,
    char **argv
)
{

    CLI_CONTEXT context;

    if(argc == 4 && strcmp(argv[1], "import") == 0)
    {
        memset(&context, 0, sizeof(context));
        context.command = COMMAND_IMPORT;
        context.source = argv[2];
        context.file = argv[3];
        return command_import(&context);
    }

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
    printf("  nbt import <source.xml> <output.nbt>\n");

    printf("\n");

}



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

