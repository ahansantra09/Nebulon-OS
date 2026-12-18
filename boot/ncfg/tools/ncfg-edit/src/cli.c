/*
 * cli.c - command-line surface for ncfg-edit: usage and argv
 * splitting.  The command implementations live in ncfg_edit.c.
 */

#include "ncfg_edit.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
ncfgedit_usage(const char *prog)
{
    printf("Nebulon Configuration Editor (ncfg-edit) v" NCFG_TOOL_VERSION "\n\n");
    printf("Usage: %s <file.ncfg> [commands...]\n\n", prog);
    printf("Commands:\n");
    printf("  list                              List all sections and keys\n");
    printf("  get <section> <key>               Get a value\n");
    printf("  set <section> <key> <value>       Set a value\n");
    printf("  add-section <name>                Add a new section\n");
    printf("  remove-section <name>             Remove a section\n");
    printf("  remove-key <section> <key>        Remove a key\n");
    printf("  export <output.ini>               Export to .ini format\n");
    printf("  info                              Show file information\n");
    printf("  save                              Save changes\n");
    printf("  help                              Show this help\n");
    printf("  quit                              Exit\n");
    printf("\n");
    printf("Saving rewrites the file WITHOUT a signature - run ncfg-sign\n");
    printf("again before deploying the edited configuration.\n");
}


int
ncfgedit_parse(int argc, char **argv, NCFGEDIT_ARGS *args)
{
    if(args == NULL)
    {
        return -1;
    }

    memset(args, 0, sizeof(*args));

    if(argc < 2)
    {
        return -1;
    }

    args->file = argv[1];

    if(strcmp(args->file, "--help") == 0 ||
       strcmp(args->file, "-h") == 0)
    {
        return 1;
    }

    if(args->file[0] == '-')
    {
        fprintf(stderr, "error: unknown option '%s'\n", args->file);
        return -1;
    }

    if(argc > 2)
    {
        args->cmdc = argc - 2;
        args->cmdv = (const char **)&argv[2];
    }

    return 0;
}
