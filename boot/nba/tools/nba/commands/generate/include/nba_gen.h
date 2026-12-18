/*
 * nba_gen.h - private interface between nba-gen's cli.c and
 * nba_gen.c.
 *
 * cli.c owns usage and option parsing; nba_gen.c owns the synthetic
 * frame generation and main().
 */

#ifndef NBAGEN_H
#define NBAGEN_H

#include <stdint.h>

/* Parse results */
#define NBAGEN_PARSE_OK    0
#define NBAGEN_PARSE_HELP  1
#define NBAGEN_PARSE_ERR   (-1)

typedef struct {
    const char *output;   /* .nba to write (default test.nba)        */
    uint32_t width;       /* pixels, 1..NBA_MAX_WIDTH (default 1920) */
    uint32_t height;      /* pixels, 1..NBA_MAX_HEIGHT (default 1080)*/
    uint32_t frames;      /* frame count >= 1 (default 300)          */
    uint32_t fps;         /* 1..65535 (default 60)                   */
} NBAGEN_ARGS;

void
nbagen_usage(const char *prog);

/*
 * Positional parsing: [output.nba] [width] [height] [frames] [fps].
 * Returns NBAGEN_PARSE_OK, NBAGEN_PARSE_HELP or NBAGEN_PARSE_ERR
 * (message on stderr).
 */
int
nbagen_parse(int argc, char **argv, NBAGEN_ARGS *args);

#endif /* NBAGEN_H */
