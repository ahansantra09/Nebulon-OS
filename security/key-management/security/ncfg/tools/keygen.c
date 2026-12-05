/*
 * keygen.c - Ed25519 signing-key generation for the .ncfg format.
 *
 * Lives under boot/key-management/security/ncfg/, beside the keys it
 * produces: keys are managed per file format, so this folder owns the
 * one Ed25519 pair that every .ncfg is signed with.  boot/ncfg/tools
 * holds no key material and no keygen code - ncfg-sign links this
 * object and exposes it as `-keygen`.
 *
 * The format-agnostic PEM pair writer lives once in
 * boot/key-management/security/common/tools/pem.c; this file is the
 * .ncfg front end that names the .ncfg trust anchor.
 */

#include "keygen.h"
#include "pem.h"

#include <stddef.h>     /* NULL */


/*
 * Generate <basename>.priv.pem (0600) + <basename>.pub.pem and print
 * the raw public key so it can be compared with the bootloader's
 * baked-in .ncfg trust anchor (NCFG_TRUSTED_PUBKEY).
 */
int
ncfgsign_keygen(const char *basename)
{
    if (basename == NULL) {
        return 1;
    }

    return neb_pem_generate_keypair(
               basename,
               "boot/nbm/security/src/neb_verify.c (NCFG_TRUSTED_PUBKEY)"
           ) == 0 ? 0 : 1;
}
