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

/* Forward declarations from freestanding crypto.
 *
 * Only SHA-256 is used here: it hashes the module payload for the
 * tamper check. SHA-512 is an Ed25519-internal primitive and is
 * consumed inside ed25519.c, not at this policy layer. */
extern void neb_sha256(const uint8_t *data, size_t len, uint8_t hash[32]);
extern int  ed25519_verify(
    const uint8_t *signature,
    const uint8_t *public_key,
    const uint8_t *message,
    size_t message_len
);
/*
 * No ECDSA P-384 freestanding entry point is declared here.  Boot-time
 * verification is Ed25519-only: the ECDSA branch below rejects the
 * algorithm outright (NEB_VERIFY_BAD_ALGORITHM) rather than attempting
 * a curve check the boot environment cannot support.  ECDSA P-384 is a
 * host-side facility, reached through neb_verify_signature_ecdsa_p384()
 * in libnebcrypto.  See spec.md §Security, "Algorithm Policy".
 */

/* ============================================================
 * Embedded Trust Anchors (Ed25519)
 *
 * One anchor PER FILE FORMAT - formats never share keys:
 *
 *   TRUSTED_PUBKEY       .nbm modules (and .efi)
 *                        from boot/key-management/security/nbm/keys/
 *                        signing.pub.pem
 *   NBT_TRUSTED_PUBKEY   .nbt boot tables
 *                        from boot/key-management/security/nbt/keys/
 *                        signing.pub.pem
 *   NCFG_TRUSTED_PUBKEY  .ncfg configurations
 *                       from boot/key-management/security/ncfg/keys/
 *                       signing.pub.pem
 *   NBA_TRUSTED_PUBKEY   .nba boot animations
 *                       from boot/key-management/security/nba/keys/
 *                       signing.pub.pem
 *
 * SHA-256(pubkey)[0..7] = key_id in signature blocks
 * ============================================================ */

static const uint8_t TRUSTED_PUBKEY[32] = {
    0xcf, 0x5c, 0x3d, 0x0e, 0xc3, 0x6d, 0xa7, 0x76,
    0xb0, 0x46, 0xf7, 0x48, 0xa3, 0x1f, 0x71, 0x12,
    0xc2, 0x01, 0x81, 0x75, 0x90, 0x4d, 0x28, 0xd2,
    0xdd, 0x57, 0xd9, 0x47, 0x2e, 0xec, 0x9e, 0xc5
};

static const uint8_t NBT_TRUSTED_PUBKEY[32] = {
    0xbc, 0xf5, 0xc9, 0x9c, 0x0d, 0xed, 0x0e, 0x48,
    0xfa, 0xc0, 0xba, 0xfc, 0x33, 0xf0, 0xd5, 0x54,
    0xcb, 0xac, 0xd7, 0xb9, 0x05, 0xfc, 0x25, 0xf9,
    0x3e, 0xaf, 0x36, 0xa1, 0x34, 0x1e, 0x40, 0xd3
};

static const uint8_t NCFG_TRUSTED_PUBKEY[32] = {
    0xdf, 0x80, 0xc3, 0xcd, 0x96, 0xe6, 0xd5, 0x6f,
    0x8e, 0xed, 0xa0, 0x4f, 0x71, 0x50, 0x24, 0xe9,
    0x6a, 0xc6, 0x08, 0x20, 0x25, 0x7b, 0x7a, 0x9f,
    0xb9, 0xae, 0x08, 0x97, 0x21, 0x1b, 0x27, 0x96
};

static const uint8_t NBA_TRUSTED_PUBKEY[32] = {
    0x63, 0x0b, 0xfc, 0x4c, 0x1f, 0x5e, 0x54, 0x3a,
    0xec, 0x9f, 0x9c, 0x04, 0xf5, 0x25, 0xe1, 0x0c,
    0x7c, 0x41, 0x5e, 0xb9, 0xb9, 0x39, 0x2b, 0x39,
    0xbc, 0x48, 0x9d, 0xc1, 0x6d, 0xcd, 0x81, 0x0e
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


const uint8_t *
neb_verify_trusted_pubkey(void)
{
    return TRUSTED_PUBKEY;
}


const uint8_t *
neb_verify_nbt_trusted_pubkey(void)
{
    return NBT_TRUSTED_PUBKEY;
}


const uint8_t *
neb_verify_ncfg_trusted_pubkey(void)
{
    return NCFG_TRUSTED_PUBKEY;
}


const uint8_t *
neb_verify_nba_trusted_pubkey(void)
{
    return NBA_TRUSTED_PUBKEY;
}


static NEB_VERIFY_RESULT
verify_sig_block(
    const uint8_t *data,
    size_t data_size,
    const NEB_VERIFY_SIG_BLOCK *sig,
    const uint8_t pubkey[32]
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
            pubkey,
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

    return verify_sig_block(data, data_size, sig, NBT_TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_nbm(const uint8_t *data, size_t size)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_ncfg(const uint8_t *data, size_t size)
{
    uint32_t mutable_off = 0;
    uint32_t security_off = 0;
    size_t signed_len = 0;
    const NEB_VERIFY_SIG_BLOCK *sig = NULL;

    if(size < 64 + NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    /*
     * NCFG_HEADER: security_offset @0x24, mutable_offset @0x28.
     *
     * Signed region: [0..mutable_offset) when a mutable region
     * exists.  mutable_offset == 0 means "no mutable region" - the
     * whole file up to the security block is signed (the header
     * contract), so the region ends at security_offset.
     */
    memcpy(&security_off, data + 0x24, 4);
    memcpy(&mutable_off,  data + 0x28, 4);

    signed_len = (mutable_off != 0) ? (size_t)mutable_off
                                    : (size_t)security_off;

    if(signed_len == 0 || signed_len + NEB_VERIFY_SIG_BLOCK_SIZE > size)
        return NEB_VERIFY_ERROR;

    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + size - NEB_VERIFY_SIG_BLOCK_SIZE);

    return verify_sig_block(data, signed_len, sig, NCFG_TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_nba(const uint8_t *data, size_t size)
{
    size_t data_size;
    const NEB_VERIFY_SIG_BLOCK *sig;

    /*
     * NBA (boot animation) has no mutable region and no in-file
     * signature state: the signed region is the whole image
     * [0..total_size), precisely the bytes before the trailing
     * 160-byte NEB_SIG_BLOCK - the same nbt-style rule, because the
     * header's total_size lives INSIDE the signed bytes and cannot
     * redirect the hash.
     *
     * nba-sign refuses anything where header.total_size does not
     * match the image, so on a valid file size - 160 == total_size
     * exactly.
     */
    if(size < 48 + NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, NBA_TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_efi(const uint8_t *data, size_t size)
{
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, TRUSTED_PUBKEY);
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
