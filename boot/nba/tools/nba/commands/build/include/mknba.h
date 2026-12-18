/*
 * mknba.h - command-line surface shared by mknba's cli.c and
 * mknba.c.
 *
 * cli.c owns usage and option parsing; mknba.c owns the encoder
 * pipeline (PNG -> BGRA -> dirty rect -> RLE/DEFLATE -> NBA), the
 * structural validator, --info display and main().
 */

#ifndef MKNBA_H
#define MKNBA_H

#include <stddef.h>
#include <stdint.h>

/* Dispatch codes returned by mknba_parse() */
#define MKNBA_PARSE_ENCODE 0    /* encode input -> output           */
#define MKNBA_PARSE_HELP   1    /* --help: print usage, exit 0      */
#define MKNBA_PARSE_INFO   2    /* --info: display a file, exit 0   */
#define MKNBA_PARSE_VERIFY 3    /* --verify: validate a file        */

typedef struct {
    const char *input;          /* MP4 input (or file for --info/--verify) */
    const char *output;         /* output .nba                                */
    int do_verify;              /* --verify: validate --verify target         */
    int do_info;                /* --info: display a file                     */
    int do_obfuscate;           /* --obfuscate: XOR-scramble the output       */
    uint32_t target_fps;        /* --target-fps: 0 = keep every frame         */
    uint32_t keyframe_interval; /* --keyframe-interval (default 60)           */
    uint32_t tile_size;         /* --tile-size (default NBA_TILE_SIZE)        */
} MKNBA_ARGS;

void
mknba_usage(const char *prog);

/*
 * Parse argv into *args.  Returns one of the MKNBA_PARSE_* codes, or
 * MKNBA_PARSE_ENCODE (-1) on a usage error (message on stderr).
 */
#define MKNBA_PARSE_ERR (-1)

int
mknba_parse(int argc, char **argv, MKNBA_ARGS *args);

/* Validate/extract an MP4 source into its frames/<video>/ directory. */
int nba_prepare_video_source(const char *video, char *dir, size_t cap);

#endif /* MKNBA_H */
