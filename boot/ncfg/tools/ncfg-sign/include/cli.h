/*
 * cli.h - command-line parsing for ncfg-sign.
 *
 * NCFG-specific by design: there are deliberately no .nbm or .nbt
 * flags. ncfg-sign signs .ncfg configurations and nothing else.
 */

#ifndef NCFGSIGN_CLI_H
#define NCFGSIGN_CLI_H

#include <stdint.h>

/* Parse results */
#define NCFG_PARSE_OK    0
#define NCFG_PARSE_HELP  1
#define NCFG_PARSE_ERR   (-1)

typedef struct {
    const char *in;              /* input .ncfg (sign mode)             */
    const char *out;             /* output .ncfg (NULL = sign in place) */
    const char *key;             /* Ed25519 private key, PKCS#8 PEM    */
    const char *keygen;          /* keygen mode: basename (exclusive)  */
    uint16_t key_version;        /* stamped into the block (default 1) */
    uint16_t security_version;   /* anti-rollback (default 1)          */
    int verbose;
} NCFGSIGN_ARGS;

int
ncfgsign_parse(int argc, char **argv, NCFGSIGN_ARGS *args);

void
ncfgsign_usage(const char *prog);

#endif /* NCFGSIGN_CLI_H */
