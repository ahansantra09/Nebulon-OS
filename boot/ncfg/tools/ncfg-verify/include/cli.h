/*
 * cli.h - command-line parsing for ncfg-verify.
 *
 * NCFG-specific: the tool verifies .ncfg configurations only.  There
 * is no format dispatch, and the default check is the exact routine
 * the bootloader runs (neb_verify_ncfg).
 */

#ifndef NCFGVERIFY_CLI_H
#define NCFGVERIFY_CLI_H

#define NCFG_PARSE_OK    0
#define NCFG_PARSE_HELP  1
#define NCFG_PARSE_ERR   (-1)

typedef struct {
    const char *file;   /* .ncfg to verify                                 */
    const char *key;    /* explicit Ed25519 public key PEM (optional)     */
    int verbose;
} NCFGVERIFY_ARGS;

int
ncfgverify_parse(int argc, char **argv, NCFGVERIFY_ARGS *args);

void
ncfgverify_usage(const char *prog);

#endif /* NCFGVERIFY_CLI_H */
