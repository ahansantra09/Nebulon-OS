/*
 * keygen.h - Ed25519 signing-key generation for the .nba format.
 *
 * Part of boot/key-management/security/nba: the key material and the
 * code that produces it live together, keyed by file format.  The
 * loader and the runtime tools never see this header - only the
 * keygen path of nba-sign does.
 *
 * NBA signs with its OWN Ed25519 pair (security/nba/keys/), never
 * the .nbm, .nbt or .ncfg pair: formats do not share keys.
 */

#ifndef KEYMGMT_SEC_NBA_KEYGEN_H
#define KEYMGMT_SEC_NBA_KEYGEN_H

/*
 * Key-generation mode of nba-sign: generate <basename>.priv.pem
 * (mode 0600) + <basename>.pub.pem and print the raw public key.
 * Returns 0 on success, 1 on error.
 */
int
nbasign_keygen(const char *basename);

#endif /* KEYMGMT_SEC_NBA_KEYGEN_H */
