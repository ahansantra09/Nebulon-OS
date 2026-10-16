/*
 * sign.h - NBM signing operations for nbm-sign.
 */

#ifndef NBMSIGN_SIGN_H
#define NBMSIGN_SIGN_H

#include "cli.h"

/*
 * Sign mode: validate the input as a real NBM image, sign the whole
 * image with Ed25519 and append a 160-byte NEB_SIG_BLOCK.
 *
 * Returns 0 on success, non-zero on failure (message on stderr).
 */
int
nbmsign_run(const NBMSIGN_ARGS *args);

#endif /* NBMSIGN_SIGN_H */
