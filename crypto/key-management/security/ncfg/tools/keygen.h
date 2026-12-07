/*
 * keygen.h - Ed25519 signing-key generation for the .ncfg format.
 *
 * Part of boot/key-management/security/ncfg: the key material and the
 * code that produces it live together, keyed by file format.  The
 * loader and the runtime tools never see this header - only the
 * keygen path of ncfg-sign does.
 *
 * NCFG signs with its OWN Ed25519 pair (security/ncfg/keys/), never
 * the .nbm or .nbt pair: formats do not share keys.
 */

#ifndef KEYMGMT_SEC_NCFG_KEYGEN_H
#define KEYMGMT_SEC_NCFG_KEYGEN_H

/*
 * Key-generation mode of ncfg-sign: generate <basename>.priv.pem
 * (mode 0600) + <basename>.pub.pem and print the raw public key.
 * Returns 0 on success, 1 on error.
 */
int
ncfgsign_keygen(const char *basename);

#endif /* KEYMGMT_SEC_NCFG_KEYGEN_H */
