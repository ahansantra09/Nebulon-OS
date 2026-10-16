/*
 * cli.h - command-line parsing for nbt-sign.
 *
 * NBT-specific by design: there are deliberately no --nbm or region
 * flags. nbt-sign signs .nbt boot tables and nothing else - .nbm
 * images belong to nbm-sign.
 */

#ifndef NBTSIGN_CLI_H
#define NBTSIGN_CLI_H

#include <stdint.h>

/* Parse results */
#define NBT_PARSE_OK    0
#define NBT_PARSE_HELP  1
#define NBT_PARSE_ERR   (-1)

typedef struct {
    const char *in;              /* input .nbt (sign mode)             */
    const char *out;             /* output .nbt (NULL = sign in place) */
    const char *key;             /* Ed25519 private key, PKCS#8 PEM    */
    const char *keygen;          /* keygen mode: basename (exclusive)  */
    uint16_t key_version;        /* stamped into the block (default 1) */
    uint16_t security_version;   /* anti-rollback (default 1)          */
    int verbose;
} NBTSIGN_ARGS;

int
nbtsign_parse(int argc, char **argv, NBTSIGN_ARGS *args);

void
nbtsign_usage(const char *prog);

#endif /* NBTSIGN_CLI_H */
