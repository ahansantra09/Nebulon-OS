/*
 * keygen.h - master-key generation for the .nbm encryption format.
 *
 * Part of boot/key-management/encryption/nbm: the key material and
 * the code that produces it live together, keyed by file format.
 * Only nbm-encrypt's `-keygen` path sees this header.
 */

#ifndef KEYMGMT_ENC_NBM_KEYGEN_H
#define KEYMGMT_ENC_NBM_KEYGEN_H

/*
 * Key-generation mode of nbm-encrypt: write a fresh NBKM master key
 * file (112 bytes: magic, version, algorithm, key size, key id, HKDF
 * salt, master key, tag) and print its key id.  Returns 0 on success,
 * 1 on error.
 */
int
nbmencrypt_keygen(const char *keyfile);

#endif /* KEYMGMT_ENC_NBM_KEYGEN_H */
