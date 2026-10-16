/*
 * verify.h - verification checks for nbm-verify.
 */

#ifndef NBMVERIFY_VERIFY_H
#define NBMVERIFY_VERIFY_H

#include "cli.h"

/*
 * Run every check the arguments ask for.
 *
 * Returns 0 if all requested checks passed, 1 if any failed, 2 for
 * usage / I/O errors (message already on stderr).
 */
int
nbmverify_run(const NBMVERIFY_ARGS *args);

#endif /* NBMVERIFY_VERIFY_H */
