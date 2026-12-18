/*
 * cli.c - command-line surface for mkncfg: usage and argument
 * parsing (including the repeatable --mutable marks).  The
 * INI -> NCFG conversion lives in mkncfg.c.
 *
 * Both "-opt" and "--opt" spellings are accepted.  Unknown options
 * are rejected instead of being mistaken for file names.
 */

#include "mkncfg.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
mkncfg_usage(const char *prog)
{
    printf("Nebulon Configuration Builder (mkncfg) v" NCFG_TOOL_VERSION "\n\n");
    printf("Usage: %s <input.ini> <output.ncfg> [options]\n"
           "       %s --info <file.ncfg>\n\n",
           prog, prog);
    printf("Converts a .ini configuration file to binary .ncfg format.\n\n");
    printf("Options:\n");
    printf("  --mutable <section>.<key>\n");
    printf("                   Mark a key as runtime-writable (NCFG_KEY_MUTABLE):\n");
    printf("                   its strings move into the mutable region so the\n");
    printf("                   loader can rewrite them (e.g. Boot.fail) without\n");
    printf("                   breaking the signature.  Repeatable.\n");
    printf("  --verify         Verify the output file after writing\n");
    printf("  --info           Show information about a .ncfg file\n");
    printf("  --help           Show this help message\n");
    printf("\n");
    printf("mkncfg writes the file UNSIGNED - run ncfg-sign on the output\n");
    printf("before deploying it (see boot/ncfg/Makefile: make sign).\n");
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
mkncfg_parse(int argc, char **argv, MKNCFG_ARGS *args)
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
        else if(match_opt(arg, "verify"))
        {
            args->verify = 1;
        }
        else if(match_opt(arg, "info"))
        {
            args->info = 1;
        }
        else if(match_opt(arg, "mutable"))
        {
            if(i + 1 >= argc)
            {
                fprintf(stderr, "error: --mutable requires "
                        "<section>.<key>\n");
                return -1;
            }

            if(args->mutable_count >= MKNCFG_MAX_MUTABLE)
            {
                fprintf(stderr, "error: too many --mutable marks "
                        "(max %d)\n", MKNCFG_MAX_MUTABLE);
                return -1;
            }

            args->mutable_keys[args->mutable_count++] = argv[++i];
        }
        else if(arg[0] == '-')
        {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return -1;
        }
        else if(args->input == NULL)
        {
            args->input = arg;
        }
        else if(args->output == NULL)
        {
            args->output = arg;
        }
        else
        {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return -1;
        }
    }

    if(args->info)
    {
        if(args->input == NULL && args->output == NULL)
        {
            fprintf(stderr, "error: --info needs a .ncfg file\n");
            return -1;
        }
        return 0;
    }

    if(args->input == NULL || args->output == NULL)
    {
        fprintf(stderr, "error: <input.ini> and <output.ncfg> are "
                "required\n");
        return -1;
    }

    return 0;
}
