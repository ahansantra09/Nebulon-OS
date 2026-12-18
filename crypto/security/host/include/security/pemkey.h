/*
 * pemkey.h - Ed25519 PEM key handling for the NBM host tools.
 *
 * HOST-ONLY, OpenSSL-backed.  The boot chain itself never parses PEM:
 * it verifies raw 32-byte Ed25519 keys, so the tools are the only
 * place where PEM files are converted to that raw form.
 *
 * Used by nbm-sign (private key) and nbm-verify (public key for
 * explicit-key verification).  Key *generation* is not here - it
 * lives beside the keys in boot/key-management/security/nbm/.
 */

#ifndef NEB_PEMKEY_H
#define NEB_PEMKEY_H

#include <stdint.h>

/*
 * Load an Ed25519 private key (PKCS#8 PEM) and extract its raw
 * 32-byte seed.  Returns 0 on success; -1 on any error (a message is
 * printed to stderr, including the OpenSSL error stack).
 */
int
neb_pem_load_privkey(const char *path, uint8_t raw_out[32]);

/*
 * Load an Ed25519 public key (SubjectPublicKeyInfo PEM) as its raw
 * 32-byte key.  Returns 0 on success; -1 on error.
 */
int
neb_pem_load_pubkey(const char *path, uint8_t raw_out[32]);

/*
 * Drain the current OpenSSL error stack to stderr, prefixed with what.
 * Call after a failed OpenSSL operation so failures are diagnosable.
 */
void
neb_pem_print_errors(const char *what);

#endif /* NEB_PEMKEY_H */
