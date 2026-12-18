/*
 * verify.h - verification checks for ncfg-verify.
 */

#ifndef NCFGVERIFY_VERIFY_H
#define NCFGVERIFY_VERIFY_H

#include "cli.h"

/*
 * Run every check the arguments ask for.
 *
 * Returns 0 if all requested checks passed, 1 if any failed, 2 for
 * usage / I/O errors (message already on stderr).
 */
int
ncfgverify_run(const NCFGVERIFY_ARGS *args);

#endif /* NCFGVERIFY_VERIFY_H */
