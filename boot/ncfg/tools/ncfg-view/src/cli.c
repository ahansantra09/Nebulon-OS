/*
 * cli.c - command-line surface for ncfg-view: usage and option
 * parsing.  The view formats live in ncfg_view.c.
 *
 * Both "-opt" and "--opt" spellings are accepted.  Unknown options
 * are rejected instead of being mistaken for a file name.
 */

#include "ncfg_view.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
ncfgview_usage(const char *prog)
{
    printf("Nebulon Configuration Viewer (ncfg-view) v" NCFG_TOOL_VERSION "\n\n");
    printf("Usage: %s <file.ncfg> [options]\n\n", prog);
    printf("Options:\n");
    printf("  --raw       Show raw binary layout\n");
    printf("  --strings   Show string blob contents\n");
    printf("  --crc       Verify CRC32 checksum\n");
    printf("  --json      Output in JSON format\n");
    printf("  --help      Show this help message\n");
    printf("\n");
    printf("The default view shows the layout plus the signature status\n");
    printf("(NEB_SIG_BLOCK trailer).  Use ncfg-verify to actually check\n");
    printf("the signature against the bootloader's trust anchor.\n");
}


static int
match_opt(const char *arg, const char *name)
{
    size_t len;

    if(arg[0] != '-')
    {
        return 0;
    }

    arg++;
    if(*arg == '-')
    {
        arg++;
    }

    if(*arg == '\0')
    {
        return 0;
    }

    len = strlen(name);
    return strncmp(arg, name, len) == 0 && arg[len] == '\0';
}


int
ncfgview_parse(int argc, char **argv, NCFGVIEW_ARGS *args)
{
    int i;

    if(args == NULL)
    {
        return -1;
    }

    memset(args, 0, sizeof(*args));

    for(i = 1; i < argc; i++)
    {
        const char *arg = argv[i];

        if(match_opt(arg, "help") || (arg[0] == '-' && arg[1] == 'h' &&
                                      arg[2] == '\0'))
        {
            return 1;
        }
        else if(match_opt(arg, "raw"))
        {
            args->raw = 1;
        }
        else if(match_opt(arg, "strings"))
        {
            args->strings = 1;
        }
        else if(match_opt(arg, "crc"))
        {
            args->crc = 1;
        }
        else if(match_opt(arg, "json"))
        {
            args->json = 1;
        }
        else if(arg[0] == '-')
        {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return -1;
        }
        else if(args->file == NULL)
        {
            args->file = arg;
        }
        else
        {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return -1;
        }
    }

    if(args->file == NULL)
    {
        fprintf(stderr, "error: no .ncfg file given\n");
        return -1;
    }

    return 0;
}
