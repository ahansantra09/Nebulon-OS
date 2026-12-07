/*
 * keygen.c - Ed25519 signing-key generation for the .nba format.
 *
 * Lives under boot/key-management/security/nba/, beside the keys it
 * produces: keys are managed per file format, so this folder owns the
 * one Ed25519 pair that every .nba is signed with.  boot/nba/tools
 * holds no key material and no keygen code - nba-sign links this
 * object and exposes it as `-keygen`.
 *
 * The format-agnostic PEM pair writer lives once in
 * boot/key-management/security/common/tools/pem.c
 * (neb_pem_generate_keypair).
 */

#include "keygen.h"

#include "pem.h"        /* neb_pem_generate_keypair */

#include <stddef.h>     /* NULL */

/*
 * Generate <basename>.priv.pem (0600) + <basename>.pub.pem and print
 * the raw public key so it can be compared with the bootloader's
 * baked-in .nba trust anchor (NBA_TRUSTED_PUBKEY).
 */
int
nbasign_keygen(const char *basename)
{
    if (basename == NULL) {
        return 1;
    }

    return neb_pem_generate_keypair(
               basename,
               "boot/nbm/security/src/neb_verify.c (NBA_TRUSTED_PUBKEY)"
           ) == 0 ? 0 : 1;
}
