/*
 * cli.h - command-line parsing for nbt-verify.
 *
 * NBT-specific: the tool verifies .nbt boot tables only.  There is no
 * format dispatch, and the default check is the exact routine the
 * bootloader runs (neb_verify_nbt).
 */

#ifndef NBTVERIFY_CLI_H
#define NBTVERIFY_CLI_H

#define NBT_PARSE_OK    0
#define NBT_PARSE_HELP  1
#define NBT_PARSE_ERR   (-1)

typedef struct {
    const char *file;   /* .nbt to verify                                 */
    const char *key;    /* explicit Ed25519 public key PEM (optional)     */
    int verbose;
} NBTVERIFY_ARGS;

int
nbtverify_parse(int argc, char **argv, NBTVERIFY_ARGS *args);

void
nbtverify_usage(const char *prog);

#endif /* NBTVERIFY_CLI_H */
