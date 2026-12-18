/*
 * cli.h - command-line parsing for nbm-encrypt.
 *
 * NBM-specific: only .nbm inputs are accepted. The historical .efi
 * encryption mode is gone - nebuloader.efi is not an NBM and is out
 * of scope for this tool.
 */

#ifndef NBMENCRYPT_CLI_H
#define NBMENCRYPT_CLI_H

#define NBM_PARSE_OK    0
#define NBM_PARSE_HELP  1
#define NBM_PARSE_ERR   (-1)

typedef struct {
    const char *keyfile;    /* AES-256-GCM master key (NBKM file)   */
    const char *keygen;     /* -keygen <path> (keygen mode)         */
    const char *batch_dir;  /* -dir <dir> (batch mode)              */
    const char *input;      /* single-file input .nbm               */
    const char *output;     /* single-file output (NULL = <in>.enc) */
    int recursive;
    int verbose;
    int dry_run;
} NBMENCRYPT_ARGS;

int
nbmencrypt_parse(int argc, char **argv, NBMENCRYPT_ARGS *args);

void
nbmencrypt_usage(const char *prog);

#endif /* NBMENCRYPT_CLI_H */
