/*
 * neb_enc_boot.c - Freestanding Boot-Time Decryption
 *
 * Decrypts encrypted NBM/EFI files during UEFI boot.
 * Uses AES-256-GCM + HKDF-SHA256 (freestanding, no OpenSSL).
 *
 * Nebulon Security Module v7.0
 */

#include "neb_enc_boot.h"
#include "neb_enc_key.h"
#include "gcm.h"
#include "hkdf.h"
#include <string.h>

/* ============================================================
 * Header Validation
 * ============================================================ */

int neb_enc_boot_validate_header(
    const NEB_ENC_BOOT_HEADER *header,
    uint32_t file_size)
{
    uint32_t i;

    /* Check magic */
    for(i = 0; i < 4; i++)
    {
        if(header->magic[i] != NEB_ENC_BOOT_MAGIC[i])
            return NEB_ENC_BAD_HEADER;
    }

    /* Check version */
    if(header->version != NEB_ENC_BOOT_VERSION)
        return NEB_ENC_BAD_HEADER;

    /* Check algorithm */
    if(header->algorithm != 1)  /* AES-256-GCM only */
        return NEB_ENC_BAD_HEADER;

    /* Check tag size */
    if(header->tag_size != NEB_ENC_BOOT_TAG_SIZE)
        return NEB_ENC_BAD_HEADER;

    /* Check sizes are consistent */
    if(header->ciphertext_size == 0)
        return NEB_ENC_BAD_HEADER;

    /* Total file = header (64) + ciphertext + tag (16) */
    uint32_t expected_size = NEB_ENC_BOOT_HEADER_SIZE +
                             header->ciphertext_size +
                             NEB_ENC_BOOT_TAG_SIZE;

    if(file_size != expected_size)
        return NEB_ENC_BAD_HEADER;

    /* Sanity: plaintext should be > 0 */
    if(header->plaintext_size == 0)
        return NEB_ENC_BAD_HEADER;

    return NEB_ENC_OK;
}

/* ============================================================
 * Key Derivation
 * ============================================================ */

void neb_enc_boot_derive_key(
    const uint8_t master_key[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t salt[32],
    uint16_t file_type,
    uint8_t file_key_out[NEB_ENC_BOOT_KEY_SIZE])
{
    /* Match host-side key derivation (neb_encryption.c):
     *   HKDF(salt=ctx->salt, ikm=ctx->master_key, info=file_id, okm=file_key)
     *
     * file_id = key_id(8) || file_type(2) || flags(2) = 12 bytes
     * salt = 32-byte HKDF salt from keyfile
     */
    uint8_t file_id[12];
    int i;

    /* salt here is the 32-byte HKDF salt from the keyfile */
    /* file_id: first 8 bytes from header key_id, then file_type, then flags=0 */
    for(i = 0; i < 8; i++)
        file_id[i] = salt[i];
    file_id[8] = (uint8_t)(file_type & 0xFF);
    file_id[9] = (uint8_t)((file_type >> 8) & 0xFF);
    file_id[10] = 0;  /* flags: not signed, not compressed */
    file_id[11] = 0;

    /* HKDF-SHA256: file_key = HKDF(salt=salt, ikm=master_key, info=file_id) */
    hkdf_sha256(salt, 32, master_key, NEB_ENC_BOOT_KEY_SIZE,
                file_id, 12, file_key_out, NEB_ENC_BOOT_KEY_SIZE);
}

/* ============================================================
 * Decryption
 * ============================================================ */

int neb_enc_boot_decrypt(
    const uint8_t master_key[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t *data, uint32_t data_size,
    uint8_t *out, uint32_t out_size,
    uint32_t *bytes_written)
{
    const NEB_ENC_BOOT_HEADER *header;
    uint8_t file_key[NEB_ENC_BOOT_KEY_SIZE];
    int rc;
    size_t i;

    *bytes_written = 0;

    /* Validate minimum size */
    if(data_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE)
        return NEB_ENC_BAD_HEADER;

    /* Parse header */
    header = (const NEB_ENC_BOOT_HEADER *)data;

    /* Validate header */
    rc = neb_enc_boot_validate_header(header, data_size);
    if(rc != NEB_ENC_OK)
        return rc;

    /* Check output buffer size */
    if(out_size < header->plaintext_size)
        return NEB_ENC_ALLOC_FAILED;

    /* Derive file key: HKDF(salt=keyfile_salt, ikm=master_key, info=file_id)
     * file_id = header->key_id(8) || file_type(2) || flags(2) = 12 bytes
     * This matches the host-side neb_encryption.c key derivation. */
    {
        uint8_t file_id[12];
        for(i = 0; i < 8; i++)
            file_id[i] = header->key_id[i];
        file_id[8] = (uint8_t)(header->file_type & 0xFF);
        file_id[9] = (uint8_t)((header->file_type >> 8) & 0xFF);
        file_id[10] = (uint8_t)(header->flags & 0xFF);
        file_id[11] = (uint8_t)((header->flags >> 8) & 0xFF);

        hkdf_sha256(neb_enc_salt, 32, master_key, NEB_ENC_BOOT_KEY_SIZE,
                    file_id, 12, file_key, NEB_ENC_BOOT_KEY_SIZE);
    }

    /* Decrypt: AES-256-GCM */
    {
        const uint8_t *ciphertext = data + NEB_ENC_BOOT_HEADER_SIZE;
        const uint8_t *tag = ciphertext + header->ciphertext_size;

        rc = gcm_decrypt_one_shot(
            file_key, header->nonce,
            NULL, 0,  /* No AAD */
            ciphertext, header->ciphertext_size,
            out, tag
        );
    }

    /* Zero file key */
    for(i = 0; i < NEB_ENC_BOOT_KEY_SIZE; i++)
        file_key[i] = 0;

    if(rc != 0)
    {
        /* Zero output on authentication failure */
        for(i = 0; i < out_size; i++)
            out[i] = 0;
        return NEB_ENC_AUTH_FAILED;
    }

    *bytes_written = header->plaintext_size;
    return NEB_ENC_OK;
}

/* ============================================================
 * Memory Zeroing
 * ============================================================ */

void neb_enc_boot_zero_keys(void)
{
    /* No keys are cached globally in this implementation.
     * Master key is passed on the stack and not persisted.
     * All temporary buffers in neb_enc_boot_decrypt_file()
     * are zeroed before return. */
}
