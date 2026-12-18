/*
 * sign.h - NBT signing operations for nbt-sign.
 */

#ifndef NBTSIGN_SIGN_H
#define NBTSIGN_SIGN_H

#include "cli.h"

/*
 * Sign mode: validate the input as a real NBT image, sign the whole
 * file with Ed25519 and append a 160-byte NEB_SIG_BLOCK.
 *
 * Returns 0 on success, non-zero on failure (message on stderr).
 */
int
nbtsign_run(const NBTSIGN_ARGS *args);

#endif /* NBTSIGN_SIGN_H */
