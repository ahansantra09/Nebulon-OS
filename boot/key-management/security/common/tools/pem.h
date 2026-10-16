/*
 * pem.h - Ed25519 PEM key-pair writer shared by the per-format
 * keygens in boot/key-management/security/.
 *
 * The PEM pair encoding (PKCS#8 private / SubjectPublicKeyInfo
 * public) is format-agnostic, so the writer lives once here in
 * security/common/ while the key material and the -keygen front end
 * stay in their per-format folders (security/nbm/, security/nbt/, ...).
 */

#ifndef KEYMGMT_SEC_COMMON_PEM_H
#define KEYMGMT_SEC_COMMON_PEM_H

/*
 * Generate <basename>.priv.pem (mode 0600) + <basename>.pub.pem
 * (mode 0644) and print the raw public key to stdout so callers can
 * compare it with the anchor embedded in the boot chain.
 *
 * anchor_hint names the file/constant that must be re-anchored when
 * a fresh pair is generated (e.g. "boot/nbm/security/src/neb_verify.c
 * (TRUSTED_PUBKEY)").
 *
 * Returns 0 on success, -1 on error.
 */
int
neb_pem_generate_keypair(const char *basename, const char *anchor_hint);

#endif /* KEYMGMT_SEC_COMMON_PEM_H */
