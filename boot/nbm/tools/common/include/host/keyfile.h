/*
 * keyfile.h - shared master-key loading for nbm-encrypt / nbm-decrypt.
 *
 * HOST-ONLY. Both encryption tools open the AES-256-GCM master key the
 * same way, so that lives once here instead of being copied per tool.
 */

#ifndef NEB_HOST_KEYFILE_H
#define NEB_HOST_KEYFILE_H

#include "neb_encryption.h"

/*
 * Load <keyfile> (NBKM key file), derive the salted encryption context
 * and hand it back in *ctx.  The local copy of the master key is
 * zeroized before returning.  ctx->verbose / ctx->dry_run are set from
 * the caller.
 *
 * Returns 0 on success, -1 on failure (message printed to stderr).
 */
int
neb_host_key_open(NEB_ENC_CTX *ctx, const char *keyfile,
                  int verbose, int dry_run);

/*
 * Format ctx->key_id as 16 lowercase hex characters + NUL.
 * out must hold at least 17 bytes.
 */
void
neb_host_key_id_hex(const NEB_ENC_CTX *ctx, char *out);

#endif /* NEB_HOST_KEYFILE_H */
