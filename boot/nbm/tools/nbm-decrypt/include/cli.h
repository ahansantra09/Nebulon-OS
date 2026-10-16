/*
 * cli.h - command-line parsing for nbm-decrypt.
 *
 * NBM-specific: only *.nbm.enc inputs are accepted. The historical
 * .efi.enc mode is gone with .efi encryption.
 */

#ifndef NBMDECRYPT_CLI_H
#define NBMDECRYPT_CLI_H

#define NBM_PARSE_OK    0
#define NBM_PARSE_HELP  1
#define NBM_PARSE_ERR   (-1)

typedef struct {
    const char *keyfile;    /* AES-256-GCM master key (NBKM file)  */
    const char *batch_dir;  /* -dir <dir> (batch mode)             */
    const char *input;      /* single-file input .nbm.enc          */
    const char *output;     /* single-file output (NULL = strip .enc) */
    int recursive;
    int verbose;
    int dry_run;
} NBMDECRYPT_ARGS;

int
nbmdecrypt_parse(int argc, char **argv, NBMDECRYPT_ARGS *args);

void
nbmdecrypt_usage(const char *prog);

#endif /* NBMDECRYPT_CLI_H */
