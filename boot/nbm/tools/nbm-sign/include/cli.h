/*
 * cli.h - command-line parsing for nbm-sign.
 *
 * NBM-specific by design: there are deliberately no --nvtx/--ncfg/-raw
 * region flags. nbm-sign signs .nbm images and nothing else.
 */

#ifndef NBMSIGN_CLI_H
#define NBMSIGN_CLI_H

#include <stdint.h>

/* Parse results */
#define NBM_PARSE_OK    0
#define NBM_PARSE_HELP  1
#define NBM_PARSE_ERR   (-1)

typedef struct {
    const char *in;              /* input .nbm (sign mode)             */
    const char *out;             /* output .nbm (NULL = sign in place) */
    const char *key;             /* Ed25519 private key PEM            */
    const char *keygen;          /* -keygen basename (keygen mode)     */
    uint16_t    key_version;     /* stamped into NEB_SIG_BLOCK         */
    uint16_t    security_version;/* stamped into NEB_SIG_BLOCK         */
    int         verbose;
} NBMSIGN_ARGS;

/*
 * Parse argv into *args.  Returns NBM_PARSE_OK, NBM_PARSE_HELP (caller
 * prints usage and exits 0) or NBM_PARSE_ERR (caller prints usage and
 * exits 1).  On error the reason has already been printed to stderr.
 */
int
nbmsign_parse(int argc, char **argv, NBMSIGN_ARGS *args);

void
nbmsign_usage(const char *prog);

#endif /* NBMSIGN_CLI_H */
