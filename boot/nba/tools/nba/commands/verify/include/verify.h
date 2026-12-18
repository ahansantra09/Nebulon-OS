/*
 * verify.h - verification checks for nba-verify.
 */

#ifndef NBAVERIFY_VERIFY_H
#define NBAVERIFY_VERIFY_H

#include "cli.h"

/*
 * Run every check the arguments ask for.
 *
 * Returns 0 if all requested checks passed, 1 if any failed, 2 for
 * usage / I/O errors (message already on stderr).
 */
int
nbaverify_run(const NBAVERIFY_ARGS *args);

#endif /* NBAVERIFY_VERIFY_H */
