/*
 * cli.c - command-line surface for mknba: usage and option parsing.
 * The encoder pipeline, validator, --info display and main() live in
 * mknba.c.
 *
 * Both "-opt" and "--opt" spellings are accepted; unknown "-..." is
 * silently treated as a positional (historical behaviour of mknba's
 * original parse loop - an unknown word before the two positionals
 * would be taken as the input video).
 */

#include "mknba.h"
#include "nba.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


void
mknba_usage(const char *prog)
{
    printf("Nebulon Boot Animation Builder v" NBA_TOOL_VERSION " (nba build)\n\n");
    printf("Usage: %s <input.mp4> <output.nba> [options]\n\n", prog);
    printf("Extracts MP4 frames and converts them into an optimized .nba file.\n\n");
    printf("Per-video source structure (created beside the MP4):\n");
    printf("  <video-parent>/frames/<video-name>/metadata.ini\n");
    printf("  <video-parent>/frames/<video-name>/frame_*.png\n\n");
    printf("The metadata frame_count and fps, PNG count and probed MP4 properties\n");
    printf("must agree. Missing metadata is generated from the video; missing frames\n");
    printf("are extracted with ffmpeg.\n\n");
    printf("Options:\n");
    printf("  --verify            Verify the output file after writing\n");
    printf("  --info              Show information about an .nba file\n");
    printf("  --obfuscate         XOR-scramble output (for EFI embedding)\n");
    printf("  --target-fps N      Store only every Nth frame for target FPS\n");
    printf("  --keyframe-interval N  Frames between keyframes (default: 60)\n");
    printf("  --tile-size N       Tile size for dirty rect detection (default: 32)\n");
    printf("  --help              Show this help message\n");
    printf("\n");
    printf("Sign the finished file with 'nba sign' before deploying: the\n");
    printf("bootloader verifies the NEB_SIG_BLOCK trailer (neb_verify_nba)\n");
    printf("before playback.\n");
}


int
mknba_parse(int argc, char **argv, MKNBA_ARGS *args)
{
    int i;

    if(args == NULL)
    {
        return MKNBA_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));
    args->tile_size = NBA_TILE_SIZE;

    for(i = 1; i < argc; i++)
    {
        if(strcmp(argv[i], "--help") == 0)
        {
            return MKNBA_PARSE_HELP;
        }
        else if(strcmp(argv[i], "--verify") == 0)
        {
            args->do_verify = 1;
        }
        else if(strcmp(argv[i], "--info") == 0)
        {
            args->do_info = 1;
        }
        else if(strcmp(argv[i], "--obfuscate") == 0)
        {
            args->do_obfuscate = 1;
        }
        else if(strcmp(argv[i], "--target-fps") == 0 && i + 1 < argc)
        {
            args->target_fps = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
        else if(strcmp(argv[i], "--keyframe-interval") == 0 && i + 1 < argc)
        {
            args->keyframe_interval = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
        else if(strcmp(argv[i], "--tile-size") == 0 && i + 1 < argc)
        {
            args->tile_size = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
        else if(args->input == NULL)
        {
            args->input = argv[i];
        }
        else if(args->output == NULL)
        {
            args->output = argv[i];
        }
    }

    if(args->keyframe_interval == 0)
    {
        args->keyframe_interval = 60;
    }

    /* Dispatch order mirrors the original build command: help, info,
     * file-mode verify, then encode. */
    if(args->do_info)
    {
        return MKNBA_PARSE_INFO;
    }

    /*
     * --verify with a single file argument validates that file
     * (nba build --verify <file.nba>); with two arguments it validates
     * the output after encoding - that is decided in main().
     */
    if(args->do_verify && args->input != NULL && args->output == NULL)
    {
        return MKNBA_PARSE_VERIFY;
    }

    if(args->input == NULL || args->output == NULL)
    {
        fprintf(stderr, "error: <input.mp4> and <output.nba> are required\n");
        return MKNBA_PARSE_ERR;
    }

    return MKNBA_PARSE_ENCODE;
}
