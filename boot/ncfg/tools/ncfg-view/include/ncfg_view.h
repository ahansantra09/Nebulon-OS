/*
 * ncfg_view.h - private interface between ncfg-view's cli.c and
 * ncfg_view.c.
 *
 * cli.c owns usage and option parsing; ncfg_view.c owns the view
 * formats and main().
 */

#ifndef NCFGVIEW_H
#define NCFGVIEW_H

typedef struct {

    /* .ncfg to display (required) */
    const char *file;

    /* View selector - at most one is used (default view otherwise) */
    int raw;
    int strings;
    int crc;
    int json;

} NCFGVIEW_ARGS;

void
ncfgview_usage(const char *prog);

/*
 * Returns 0 on success, 1 for --help, -1 for a usage error (message
 * already printed).
 */
int
ncfgview_parse(int argc, char **argv, NCFGVIEW_ARGS *args);

#endif /* NCFGVIEW_H */
