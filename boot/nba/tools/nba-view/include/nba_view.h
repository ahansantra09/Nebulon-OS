/*
 * nba_view.h - private interface between nba-view's cli.c and
 * nba_view.c.
 *
 * cli.c owns usage and option parsing; nba_view.c owns the view
 * formats and main().
 */

#ifndef NBAVIEW_H
#define NBAVIEW_H

typedef struct {

    /* .nba to display (required) */
    const char *file;

    /* View selector - at most one is used (default view otherwise) */
    int raw;
    int json;

} NBAVIEW_ARGS;

void
nbaview_usage(const char *prog);

/*
 * Returns 0 on success, 1 for --help, -1 for a usage error (message
 * already printed).
 */
int
nbaview_parse(int argc, char **argv, NBAVIEW_ARGS *args);

#endif /* NBAVIEW_H */
