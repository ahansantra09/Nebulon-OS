/*
 * cli.h - command-line parsing for nbm-verify.
 *
 * NBM-specific: the tool verifies .nbm images only. There is no
 * --nvtx/--ncfg style dispatch, and the default check is the exact
 * routine the bootloader runs.
 */

#ifndef NBMVERIFY_CLI_H
#define NBMVERIFY_CLI_H

#define NBM_PARSE_OK    0
#define NBM_PARSE_HELP  1
#define NBM_PARSE_ERR   (-1)

typedef struct {
    const char *file;   /* .nbm to verify                                */
    const char *key;    /* explicit Ed25519 public key PEM (optional)    */
    int internal;       /* also verify the internal mknbm signature      */
    int verbose;
} NBMVERIFY_ARGS;

int
nbmverify_parse(int argc, char **argv, NBMVERIFY_ARGS *args);

void
nbmverify_usage(const char *prog);

#endif /* NBMVERIFY_CLI_H */
