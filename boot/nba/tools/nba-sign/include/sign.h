/*
 * sign.h - NBA signing operations for nba-sign.
 */

#ifndef NBASIGN_SIGN_H
#define NBASIGN_SIGN_H

#include "cli.h"

/*
 * Sign mode: validate the input as a real NBA image (header
 * total_size must equal the payload exactly), sign the whole image
 * with Ed25519 and append the 160-byte NEB_SIG_BLOCK.
 *
 * Returns 0 on success, non-zero on failure (message on stderr).
 */
int
nbasign_run(const NBASIGN_ARGS *args);

#endif /* NBASIGN_SIGN_H */
