/*
 * keygen.h - Ed25519 signing-key generation for the .nbt format.
 *
 * Part of boot/key-management/security/nbt: the key material and the
 * code that produces it live together, keyed by file format.  The
 * loader and the runtime tools never see this header - only the
 * keygen path of nbt-sign does.
 *
 * NBT signs with its OWN Ed25519 pair (security/nbt/keys/), never the
 * .nbm pair: formats do not share keys.
 */

#ifndef KEYMGMT_SEC_NBT_KEYGEN_H
#define KEYMGMT_SEC_NBT_KEYGEN_H

/*
 * Key-generation mode of nbt-sign: generate <basename>.priv.pem
 * (mode 0600) + <basename>.pub.pem and print the raw public key.
 * Returns 0 on success, 1 on error.
 */
int
nbtsign_keygen(const char *basename);

#endif /* KEYMGMT_SEC_NBT_KEYGEN_H */
