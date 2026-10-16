/*
 * keygen.c - Ed25519 signing-key generation for the .nbm format.
 *
 * Lives under boot/key-management/security/nbm/, beside the keys it
 * produces: keys are managed per file format, so this folder owns the
 * one Ed25519 pair that every .nbm is signed with.  boot/nbm/tools
 * holds no key material and no keygen code - nbm-sign links this
 * object and exposes it as `-keygen`.
 *
 * The format-agnostic PEM pair writer lives once in
 * boot/key-management/security/common/tools/pem.c; this file is the
 * .nbm front end that names the .nbm trust anchor.
 */

#include "keygen.h"
#include "pem.h"

#include <stddef.h>     /* NULL */


/*
 * Generate <basename>.priv.pem (0600) + <basename>.pub.pem and print
 * the raw public key so it can be compared with the bootloader's
 * baked-in trust anchor (TRUSTED_PUBKEY).
 */
int
nbmsign_keygen(const char *basename)
{
    if (basename == NULL) {
        return 1;
    }

    return neb_pem_generate_keypair(
               basename,
               "boot/nbm/security/src/neb_verify.c (TRUSTED_PUBKEY)"
           ) == 0 ? 0 : 1;
}
