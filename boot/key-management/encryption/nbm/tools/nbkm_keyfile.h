/*
 * nbkm_keyfile.h - the NBKM master key file format, management side.
 *
 * Generation half of the format: creating the 114-byte NBKM file.
 * The layout (NEB_ENC_KEYFILE, the NBKM magic/version) and the
 * run-time reader (neb_enc_keyfile_load) live in
 * boot/nbm/tools/common/include/encryption/neb_encryption.h - only
 * the reader belongs with the tools that open keys, the writer
 * belongs with boot/key-management, which owns the keys themselves.
 */

#ifndef KEYMGMT_ENC_NBM_NBKM_KEYFILE_H
#define KEYMGMT_ENC_NBM_NBKM_KEYFILE_H

#include <stdint.h>

/*
 * Fill master_key_out with 32 cryptographically random bytes.
 * Returns 0 on success, -1 on error.
 */
int neb_enc_keyfile_generate_random(
    uint8_t master_key_out[32]
);

/*
 * Write the plaintext NBKM file (mode 0600) holding master_key.
 * Returns 0 on success, -1 on error.
 */
int neb_enc_keyfile_generate(
    const char *keyfile_path,
    const uint8_t master_key[32]
);

#endif /* KEYMGMT_ENC_NBM_NBKM_KEYFILE_H */
