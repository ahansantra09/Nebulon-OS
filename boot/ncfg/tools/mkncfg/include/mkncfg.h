/*
 * mkncfg.h - private interface between mkncfg's cli.c and mkncfg.c.
 *
 * cli.c owns usage and argument parsing (including the repeatable
 * --mutable marks); mkncfg.c owns the INI->NCFG conversion, the
 * info/verify modes and main().
 */

#ifndef MKNCFG_H
#define MKNCFG_H

#include "ncfg.h"

/* Upper bound on --mutable marks on one command line */
#define MKNCFG_MAX_MUTABLE 32

typedef struct {

    /* input .ini and output .ncfg */
    const char *input;
    const char *output;

    /* --verify / --info modes */
    int verify;
    int info;

    /* "<section>.<key>" specs to flag NCFG_KEY_MUTABLE */
    const char *mutable_keys[MKNCFG_MAX_MUTABLE];
    int mutable_count;

} MKNCFG_ARGS;

void
mkncfg_usage(const char *prog);

/*
 * Returns 0 on success, 1 for --help, -1 for a usage error (message
 * already printed).
 */
int
mkncfg_parse(int argc, char **argv, MKNCFG_ARGS *args);

#endif /* MKNCFG_H */
