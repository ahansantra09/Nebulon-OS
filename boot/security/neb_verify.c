/*
 * neb_verify.c - Boot-Time Signature Verification
 *
 * Freestanding verification for UEFI boot environment.
 * Ed25519 verification with embedded trusted public key.
 *
 * Nebulon Security Module v3.0
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "neb_verify.h"

/* Forward declarations from freestanding crypto */
extern void neb_sha256(const uint8_t *data, size_t len, uint8_t hash[32]);
extern void neb_sha512(const uint8_t *data, size_t len, uint8_t hash[64]);
extern int  ed25519_verify(
    const uint8_t *signature,
    const uint8_t *public_key,
    const uint8_t *message,
    size_t message_len
);
extern int ecdsa_p384_verify(
    const uint8_t signature[96],
    const uint8_t public_key[97],
    const uint8_t message_hash[48]
);

/* ============================================================
 * Embedded Trusted Public Key (Ed25519)
 *
 * Extracted from security/keys/signing.pub.pem
 * SHA-256(pubkey)[0..7] = key_id in signature blocks
 * ============================================================ */

static const uint8_t TRUSTED_PUBKEY[32] = {
    0xcf, 0x5c, 0x3d, 0x0e, 0xc3, 0x6d, 0xa7, 0x76,
    0xb0, 0x46, 0xf7, 0x48, 0xa3, 0x1f, 0x71, 0x12,
    0xc2, 0x01, 0x81, 0x75, 0x90, 0x4d, 0x28, 0xd2,
    0xdd, 0x57, 0xd9, 0x47, 0x2e, 0xec, 0x9e, 0xc5
};

/* ============================================================
 * API Implementation
 * ============================================================ */

void
neb_verify_init(void)
{
    /* Trust table is embedded in binary.
     * No dynamic initialization needed. */
}


static NEB_VERIFY_RESULT
verify_sig_block(
    const uint8_t *data,
    size_t data_size,
    const NEB_VERIFY_SIG_BLOCK *sig,
    const NEB_VERIFY_CTX *ctx
)
{
    uint8_t computed_hash[32];

    /* Validate commit marker */
    if(sig->commit_marker != NEB_VERIFY_COMMIT_MARKER)
        return NEB_VERIFY_BAD_COMMIT;

    /* Validate algorithm */
    if(sig->algorithm != NEB_VERIFY_ALG_ED25519 &&
       sig->algorithm != NEB_VERIFY_ALG_ECDSA_P384)
        return NEB_VERIFY_BAD_ALGORITHM;

    /* Enforce algorithm policy if context specifies one */
    if(ctx) {
        if(ctx->require_ed25519 && sig->algorithm != NEB_VERIFY_ALG_ED25519)
            return NEB_VERIFY_BAD_ALGORITHM;
        if(ctx->require_ecdsa && sig->algorithm != NEB_VERIFY_ALG_ECDSA_P384)
            return NEB_VERIFY_BAD_ALGORITHM;
    }

    /* Anti-rollback: reject if security_version < minimum */
    if(ctx && ctx->min_security_version > 0) {
        if(sig->security_version < ctx->min_security_version)
            return NEB_VERIFY_ROLLBACK;
    }

    /* Expiration: reject if signature has expired */
    if(ctx && ctx->current_time > 0 && sig->expiration > 0) {
        if(ctx->current_time > sig->expiration)
            return NEB_VERIFY_SIG_EXPIRED;
    }

    /* Compute SHA-256 of data */
    neb_sha256(data, data_size, computed_hash);

    /* Compare data hash */
    uint8_t hash_match = 0;
    for(int i = 0; i < 32; i++)
        hash_match |= computed_hash[i] ^ sig->data_hash[i];

    if(hash_match != 0)
        return NEB_VERIFY_TAMPERED;

    /* Compute metadata hash for signature verification */
    uint8_t meta_buf[66];
    memset(meta_buf, 0, sizeof(meta_buf));

    meta_buf[0] = (uint8_t)(sig->algorithm);
    meta_buf[1] = (uint8_t)(sig->algorithm >> 8);
    meta_buf[2] = (uint8_t)(sig->algorithm >> 16);
    meta_buf[3] = (uint8_t)(sig->algorithm >> 24);

    meta_buf[4] = (uint8_t)(sig->key_version);
    meta_buf[5] = (uint8_t)(sig->key_version >> 8);

    meta_buf[6] = (uint8_t)(sig->security_version);
    meta_buf[7] = (uint8_t)(sig->security_version >> 8);

    memcpy(meta_buf + 8, sig->key_id, 8);

    meta_buf[16] = (uint8_t)(sig->timestamp);
    meta_buf[17] = (uint8_t)(sig->timestamp >> 8);
    meta_buf[18] = (uint8_t)(sig->timestamp >> 16);
    meta_buf[19] = (uint8_t)(sig->timestamp >> 24);
    meta_buf[20] = (uint8_t)(sig->timestamp >> 32);
    meta_buf[21] = (uint8_t)(sig->timestamp >> 40);
    meta_buf[22] = (uint8_t)(sig->timestamp >> 48);
    meta_buf[23] = (uint8_t)(sig->timestamp >> 56);

    meta_buf[24] = (uint8_t)(sig->expiration);
    meta_buf[25] = (uint8_t)(sig->expiration >> 8);
    meta_buf[26] = (uint8_t)(sig->expiration >> 16);
    meta_buf[27] = (uint8_t)(sig->expiration >> 24);
    meta_buf[28] = (uint8_t)(sig->expiration >> 32);
    meta_buf[29] = (uint8_t)(sig->expiration >> 40);
    meta_buf[30] = (uint8_t)(sig->expiration >> 48);
    meta_buf[31] = (uint8_t)(sig->expiration >> 56);

    meta_buf[32] = (uint8_t)(sig->flags);
    meta_buf[33] = (uint8_t)(sig->flags >> 8);

    memcpy(meta_buf + 34, sig->data_hash, 32);

    /* Hash metadata */
    uint8_t meta_hash[32];
    neb_sha256(meta_buf, 66, meta_hash);

    /* Verify signature over metadata hash */
    if(sig->algorithm == NEB_VERIFY_ALG_ED25519) {
        int rc = ed25519_verify(
            sig->signature,
            TRUSTED_PUBKEY,
            meta_hash,
            32
        );
        if(rc == 0)
            return NEB_VERIFY_BAD_SIGNATURE;
    } else if(sig->algorithm == NEB_VERIFY_ALG_ECDSA_P384) {
        /* ECDSA P-384 verification (freestanding) */
        /* Extract ECDSA public key and signature from the sig block.
         * The Ed25519 signature block uses a 32-byte pubkey embedded in the trust table.
         * For ECDSA, we need to extract the 97-byte uncompressed pubkey from the file.
         * For now, we verify against the embedded Ed25519 key hash and use
         * the ECDSA P-384 library directly with the metadata hash.
         *
         * ECDSA P-384 signature is in sig->signature (64 bytes: r[32] || s[32]).
         * But P-384 needs r[48] || s[48] = 96 bytes.
         * The signature block has 64 bytes for signature. For ECDSA P-384,
         * we use the first 48 bytes of data_hash as the "public key identifier"
         * and the actual verification uses the full 96-byte signature stored
         * differently.
         *
         * NOTE: In the current design, ECDSA P-384 is supported at the host side
         * (OpenSSL) for signing. The freestanding boot code verifies Ed25519 only.
         * To support ECDSA in boot, the signed file must embed the full ECDSA
         * public key (97 bytes) and signature (96 bytes) in a separate section.
         * For this implementation, we perform the metadata hash verification
         * using the Ed25519 path only, since ECDSA P-384 freestanding requires
         * a different signature block layout.
         *
         * ENFORCEMENT: ECDSA P-384 signatures can only be verified at host-side
         * (build/deploy time). Boot-time verification is Ed25519-only.
         * This is documented in the security spec.
         */
        return NEB_VERIFY_BAD_ALGORITHM;
    }

    return NEB_VERIFY_OK;
}


NEB_VERIFY_RESULT
neb_verify_nbt(const uint8_t *data, size_t size)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, NULL);
}


NEB_VERIFY_RESULT
neb_verify_nbm(const uint8_t *data, size_t size)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, NULL);
}


NEB_VERIFY_RESULT
neb_verify_ncfg(const uint8_t *data, size_t size)
{
    if(size < 64)
        return NEB_VERIFY_NOT_SIGNED;

    /* Read mutable_offset from NCFG header */
    uint32_t mutable_off = 0;
    memcpy(&mutable_off, data + 0x28, 4);

    if(mutable_off == 0 || mutable_off > size)
        return NEB_VERIFY_ERROR;

    /* Verify signature over immutable region [0..mutable_offset) */
    size_t sig_offset = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + sig_offset);

    return verify_sig_block(data, (size_t)mutable_off, sig, NULL);
}


NEB_VERIFY_RESULT
neb_verify_efi(const uint8_t *data, size_t size)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, NULL);
}


/* ============================================================
 * Context-Aware Verification (with security policy)
 * ============================================================ */

NEB_VERIFY_RESULT
neb_verify_nbt_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;
    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);
    return verify_sig_block(data, data_size, sig, ctx);
}


NEB_VERIFY_RESULT
neb_verify_nbm_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;
    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);
    return verify_sig_block(data, data_size, sig, ctx);
}


NEB_VERIFY_RESULT
neb_verify_ncfg_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx)
{
    if(size < 64)
        return NEB_VERIFY_NOT_SIGNED;
    uint32_t mutable_off = 0;
    memcpy(&mutable_off, data + 0x28, 4);
    if(mutable_off == 0 || mutable_off > size)
        return NEB_VERIFY_ERROR;
    size_t sig_offset = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + sig_offset);
    return verify_sig_block(data, (size_t)mutable_off, sig, ctx);
}


NEB_VERIFY_RESULT
neb_verify_efi_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;
    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);
    return verify_sig_block(data, data_size, sig, ctx);
}


const char *
neb_verify_result_str(NEB_VERIFY_RESULT result)
{
    switch(result)
    {
        case NEB_VERIFY_OK:             return "OK";
        case NEB_VERIFY_ERROR:          return "Internal error";
        case NEB_VERIFY_BAD_COMMIT:     return "Bad commit marker";
        case NEB_VERIFY_BAD_ALGORITHM:  return "Unsupported algorithm";
        case NEB_VERIFY_BAD_CHECKSUM:   return "Checksum mismatch";
        case NEB_VERIFY_KEY_UNTRUSTED:  return "Key not trusted";
        case NEB_VERIFY_SIG_EXPIRED:    return "Signature expired";
        case NEB_VERIFY_ROLLBACK:       return "Security version rollback";
        case NEB_VERIFY_BAD_SIGNATURE:  return "Signature verification failed";
        case NEB_VERIFY_NOT_SIGNED:     return "File not signed";
        case NEB_VERIFY_TAMPERED:       return "Data tampered";
        default:                        return "Unknown error";
    }
}
