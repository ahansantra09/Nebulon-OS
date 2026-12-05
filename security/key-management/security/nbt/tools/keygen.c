/*
 * keygen.c - Ed25519 signing-key generation for the .nbt format.
 *
 * Lives under boot/key-management/security/nbt/, beside the keys it
 * produces: keys are managed per file format, so this folder owns the
 * one Ed25519 pair that every .nbt is signed with.  boot/nbt/tools
 * holds no key material and no keygen code - nbt-sign links this
 * object and exposes it as `-keygen`.
 *
 * The format-agnostic PEM pair writer lives once in
 * boot/key-management/security/common/tools/pem.c; this file is the
 * .nbt front end that names the .nbt trust anchor.
 */

#include "keygen.h"
#include "pem.h"

#include <stddef.h>     /* NULL */


/*
 * Generate <basename>.priv.pem (0600) + <basename>.pub.pem and print
 * the raw public key so it can be compared with the bootloader's
 * baked-in .nbt trust anchor (NBT_TRUSTED_PUBKEY).
 */
int
nbtsign_keygen(const char *basename)
{
    if (basename == NULL) {
        return 1;
    }

    return neb_pem_generate_keypair(
               basename,
               "boot/nbm/security/src/neb_verify.c (NBT_TRUSTED_PUBKEY)"
           ) == 0 ? 0 : 1;
}
