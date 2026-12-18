/*
 * sign.h - NCFG signing operations for ncfg-sign.
 */

#ifndef NCFGSIGN_SIGN_H
#define NCFGSIGN_SIGN_H

#include "cli.h"

/*
 * Sign mode: validate the input as a real NCFG image, set the SIGNED
 * header flag, refresh the CRC, sign the signed region with Ed25519
 * and append the 160-byte NEB_SIG_BLOCK.
 *
 * Returns 0 on success, non-zero on failure (message on stderr).
 */
int
ncfgsign_run(const NCFGSIGN_ARGS *args);

#endif /* NCFGSIGN_SIGN_H */
