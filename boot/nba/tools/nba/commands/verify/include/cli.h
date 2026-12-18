/*
 * cli.h - command-line parsing for nba-verify.
 *
 * NBA-specific: the tool verifies .nba animations only.  There
 * is no format dispatch, and the default check is the exact routine
 * the bootloader runs (neb_verify_nba).
 */

#ifndef NBAVERIFY_CLI_H
#define NBAVERIFY_CLI_H

#define NBA_PARSE_OK    0
#define NBA_PARSE_HELP  1
#define NBA_PARSE_ERR   (-1)

typedef struct {
    const char *file;   /* .nba to verify                                 */
    const char *key;    /* explicit Ed25519 public key PEM (optional)     */
    int verbose;
} NBAVERIFY_ARGS;

int
nbaverify_parse(int argc, char **argv, NBAVERIFY_ARGS *args);

void
nbaverify_usage(const char *prog);

#endif /* NBAVERIFY_CLI_H */
