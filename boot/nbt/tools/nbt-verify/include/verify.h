/*
 * verify.h - verification checks for nbt-verify.
 */

#ifndef NBTVERIFY_VERIFY_H
#define NBTVERIFY_VERIFY_H

#include "cli.h"

/*
 * Run every check the arguments ask for.
 *
 * Returns 0 if all requested checks passed, 1 if any failed, 2 for
 * usage / I/O errors (message already on stderr).
 */
int
nbtverify_run(const NBTVERIFY_ARGS *args);

#endif /* NBTVERIFY_VERIFY_H */
