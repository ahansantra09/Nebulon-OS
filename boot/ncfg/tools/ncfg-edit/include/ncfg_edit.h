/*
 * ncfg_edit.h - private interface between ncfg-edit's cli.c and
 * ncfg_edit.c.
 *
 * The command language itself (list/get/set/...) is executed by
 * ncfg_edit.c both from argv and from the interactive loop; cli.c
 * only owns the command-line surface - usage and argv splitting.
 */

#ifndef NCFGEDIT_H
#define NCFGEDIT_H

#include "ncfg.h"

/*
 * ------------------------------------------------------------
 * Parsed command line
 * ------------------------------------------------------------
 */

typedef struct {

    /* .ncfg to edit (file must exist, or a new one is created) */
    const char *file;

    /* Remaining tokens: commands to run non-interactively.
     * 0 tokens = interactive mode. */
    int cmdc;

    const char **cmdv;

} NCFGEDIT_ARGS;

void
ncfgedit_usage(const char *prog);

/*
 * Returns 0 on success, 1 for --help, -1 for a usage error (message
 * already printed).
 */
int
ncfgedit_parse(int argc, char **argv, NCFGEDIT_ARGS *args);

#endif /* NCFGEDIT_H */
