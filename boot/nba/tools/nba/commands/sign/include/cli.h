/*
 * cli.h - command-line parsing for nba-sign.
 *
 * NBA-specific by design: there are deliberately no .nbm or .nbt
 * flags. nba-sign signs .nba animations and nothing else.
 */

#ifndef NBASIGN_CLI_H
#define NBASIGN_CLI_H

#include <stdint.h>

/* Parse results */
#define NBA_PARSE_OK    0
#define NBA_PARSE_HELP  1
#define NBA_PARSE_ERR   (-1)

typedef struct {
    const char *in;              /* input .nba (sign mode)             */
    const char *out;             /* output .nba (NULL = sign in place) */
    const char *key;             /* Ed25519 private key, PKCS#8 PEM    */
    const char *keygen;          /* keygen mode: basename (exclusive)  */
    uint16_t key_version;        /* stamped into the block (default 1) */
    uint16_t security_version;   /* anti-rollback (default 1)          */
    int verbose;
} NBASIGN_ARGS;

int
nbasign_parse(int argc, char **argv, NBASIGN_ARGS *args);

void
nbasign_usage(const char *prog);

#endif /* NBASIGN_CLI_H */
