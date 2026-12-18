/*
 * cli.c - command-line surface for nba generate: usage and option
 * parsing.  The generation work and main() live in nba_gen.c.
 *
 * Positional interface (unchanged from the original test_nba_gen):
 *   nba generate [output.nba] [width] [height] [frames] [fps]
 * plus -h/--help.  Values are sanity-checked against the format's
 * own limits so the tool can never emit an image that nba_validate
 * would reject.
 */

#include "nba_gen.h"
#include "nba.h"
#include "toolver.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


void
nbagen_usage(const char *prog)
{
    printf("Nebulon Synthetic Animation Generator (nba generate) v"
           NBA_TOOL_VERSION "\n\n");
    printf("Usage: %s [output.nba] [width] [height] [frames] [fps]\n\n",
           prog);
    printf("Generates a synthetic .nba animation (grid background with a\n");
    printf("moving spinner) without libpng - the PNG encoder is not needed.\n\n");
    printf("Defaults: test.nba 1920x1080 300 frames @ 60 fps\n");
    printf("Limits:   1 <= width/height <= %d, frames >= 1, 1 <= fps <= 65535\n",
           NBA_MAX_WIDTH);
    printf("\n");
    printf("The output is an UNSIGNED image: sign it with nba sign before\n");
    printf("deploying it to the bootloader.\n");
}


static uint32_t
parse_u32(const char *s, uint32_t *out)
{
    char *end = NULL;
    unsigned long v;

    errno = 0;
    v = strtoul(s, &end, 10);

    if(end == s || *end != '\0' || errno != 0 || v > 0xFFFFFFFFul)
    {
        return 0;
    }

    *out = (uint32_t)v;
    return 1;
}


int
nbagen_parse(int argc, char **argv, NBAGEN_ARGS *args)
{
    int i;
    const char *positional[5];
    int npos = 0;

    if(args == NULL)
    {
        return NBAGEN_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));

    for(i = 1; i < argc; i++)
    {
        if(strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0)
        {
            return NBAGEN_PARSE_HELP;
        }
        else if(argv[i][0] == '-' && argv[i][1] != '\0')
        {
            fprintf(stderr, "error: unknown option '%s'\n", argv[i]);
            return NBAGEN_PARSE_ERR;
        }
        else if(npos < 5)
        {
            positional[npos++] = argv[i];
        }
        else
        {
            fprintf(stderr, "error: unexpected argument '%s'\n", argv[i]);
            return NBAGEN_PARSE_ERR;
        }
    }

    /* Defaults, matching the original generator. */
    args->output = "test.nba";
    args->width = 1920;
    args->height = 1080;
    args->frames = 300;
    args->fps = 60;

    if(npos >= 1)
    {
        args->output = positional[0];
    }

    if(npos >= 2 && !parse_u32(positional[1], &args->width))
    {
        fprintf(stderr, "error: width '%s' is not a number\n", positional[1]);
        return NBAGEN_PARSE_ERR;
    }

    if(npos >= 3 && !parse_u32(positional[2], &args->height))
    {
        fprintf(stderr, "error: height '%s' is not a number\n", positional[2]);
        return NBAGEN_PARSE_ERR;
    }

    if(npos >= 4 && !parse_u32(positional[3], &args->frames))
    {
        fprintf(stderr, "error: frame count '%s' is not a number\n",
                positional[3]);
        return NBAGEN_PARSE_ERR;
    }

    if(npos >= 5 && !parse_u32(positional[4], &args->fps))
    {
        fprintf(stderr, "error: fps '%s' is not a number\n", positional[4]);
        return NBAGEN_PARSE_ERR;
    }

    if(args->width < 1 || args->width > NBA_MAX_WIDTH)
    {
        fprintf(stderr, "error: width must be 1..%d (got %u)\n",
                NBA_MAX_WIDTH, args->width);
        return NBAGEN_PARSE_ERR;
    }

    if(args->height < 1 || args->height > NBA_MAX_HEIGHT)
    {
        fprintf(stderr, "error: height must be 1..%d (got %u)\n",
                NBA_MAX_HEIGHT, args->height);
        return NBAGEN_PARSE_ERR;
    }

    if(args->frames < 1)
    {
        fprintf(stderr, "error: frame count must be >= 1 (got %u)\n",
                args->frames);
        return NBAGEN_PARSE_ERR;
    }

    if(args->fps < 1 || args->fps > 65535)
    {
        fprintf(stderr, "error: fps must be 1..65535 (got %u)\n", args->fps);
        return NBAGEN_PARSE_ERR;
    }

    return NBAGEN_PARSE_OK;
}
