/*
 * keygen.h - Ed25519 signing-key generation for the .nbm format.
 *
 * Part of boot/key-management/security/nbm: the key material and the
 * code that produces it live together, keyed by file format.  The
 * loader and the runtime tools never see this header - only the
 * keygen path of nbm-sign does.
 */

#ifndef KEYMGMT_SEC_NBM_KEYGEN_H
#define KEYMGMT_SEC_NBM_KEYGEN_H

/*
 * Key-generation mode of nbm-sign: generate <basename>.priv.pem
 * (mode 0600) + <basename>.pub.pem and print the raw public key.
 * Returns 0 on success, 1 on error.
 */
int
nbmsign_keygen(const char *basename);

/*
 * Low-level key pair writer shared by the key-management tree:
 *
 *   <basename>.priv.pem   private key, mode 0600
 *   <basename>.pub.pem    public key,  mode 0644
 *
 * The public key is printed to stdout so callers can compare it with
 * the trust anchor baked into the bootloader (TRUSTED_PUBKEY).
 * Returns 0 on success; -1 on error.
 */
int
neb_pem_generate_keypair(const char *basename);

#endif /* KEYMGMT_SEC_NBM_KEYGEN_H */
