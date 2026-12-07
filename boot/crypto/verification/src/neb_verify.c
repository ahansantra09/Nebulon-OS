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
 *                        from security/key-management/security/nbm/keys/
 *                        signing.pub.pem
 *   NBT_TRUSTED_PUBKEY   .nbt boot tables
 *                        from security/key-management/security/nbt/keys/
 *                        signing.pub.pem
 *   NCFG_TRUSTED_PUBKEY  .ncfg configurations
 *                       from security/key-management/security/ncfg/keys/
 *                       signing.pub.pem
 *   NBA_TRUSTED_PUBKEY   .nba boot animations
 *                       from security/key-management/security/nba/keys/
 *                       signing.pub.pem
 *
 * SHA-256(pubkey)[0..7] = key_id in signature blocks
 * ============================================================ */

static const uint8_t TRUSTED_PUBKEY[32] = {
    0x77, 0x50, 0x38, 0x27, 0x20, 0x93, 0x54, 0x4a, 0xaf, 0x38, 0xe7, 0x96, 0x39, 0x5d, 0x92, 0x36, 0x1b, 0x64, 0xe2, 0x4f, 0xdb, 0x2b, 0xf0, 0x44, 0xa2, 0xfb, 0x70, 0xb4, 0x17, 0xf1, 0xfe, 0xcf
};

/* Dedicated Stage-2 EFI publisher key; never reuse the NBM identity. */
static const uint8_t STAGE2_TRUSTED_PUBKEY[32] = {
    0x38, 0x96, 0x1e, 0x47, 0x81, 0x1e, 0xa9, 0xdc, 0xa4, 0xe5, 0xbf, 0xf4, 0x6f, 0x93, 0x21, 0x95, 0xc1, 0x84, 0x8a, 0x4d, 0x80, 0x1f, 0x79, 0xc4, 0xc7, 0x8e, 0x8d, 0x81, 0xc7, 0xfe, 0x16, 0xb9
};

static const uint8_t NBT_TRUSTED_PUBKEY[32] = {
    0x4d, 0x37, 0xb6, 0x39, 0xf7, 0x70, 0x46, 0xa4, 0x69, 0xfc, 0x66, 0x92, 0x37, 0xfc, 0x18, 0x0d, 0x57, 0x05, 0xfc, 0x54, 0x27, 0x1e, 0x5b, 0x52, 0x70, 0x84, 0x96, 0x9d, 0x74, 0xfa, 0xd2, 0x6f
};

static const uint8_t NCFG_TRUSTED_PUBKEY[32] = {
    0x28, 0x9e, 0x98, 0x8e, 0x1a, 0xb9, 0xce, 0xa9, 0x74, 0x87, 0x6d, 0xc9, 0x3c, 0x5b, 0x08, 0x5d, 0xe4, 0x00, 0xbd, 0x1b, 0xfb, 0x94, 0xa0, 0x4f, 0xb5, 0x67, 0xd3, 0x16, 0x3e, 0xa3, 0xb4, 0x82
};

static const uint8_t NBA_TRUSTED_PUBKEY[32] = {
    0x81, 0xe8, 0x72, 0x57, 0x08, 0xc1, 0x3d, 0x11, 0x0b, 0x61, 0x43, 0x96, 0x3c, 0x0d, 0x5c, 0x1d, 0x17, 0x13, 0xd4, 0x5e, 0x68, 0x2a, 0x15, 0x02, 0x03, 0xe6, 0x17, 0xd6, 0x21, 0xbe, 0x0a, 0xd2
};

static const uint8_t NKRN_TRUSTED_PUBKEY[32] = {
    0x8b, 0x50, 0x24, 0x58, 0x7e, 0xb2, 0x03, 0xe5,
    0x86, 0x1b, 0xa9, 0x91, 0x36, 0xe0, 0xa4, 0xdc,
    0x75, 0xe6, 0x3d, 0x18, 0x76, 0x30, 0xd6, 0xc6,
    0x94, 0xef, 0x7d, 0x00, 0xf1, 0x76, 0x15, 0x0f
};

static const uint8_t NBDRV_TRUSTED_PUBKEY[32] = {
    0x6f, 0x43, 0x48, 0x99, 0xf2, 0xf5, 0xe7, 0x3b,
    0x00, 0x41, 0xb5, 0x37, 0x74, 0xc2, 0x21, 0x43,
    0xfe, 0xda, 0xc0, 0x18, 0x32, 0x5e, 0x8b, 0xdc,
    0x6f, 0x0d, 0xda, 0xc7, 0xf5, 0xee, 0xa5, 0x93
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

    if(data == NULL || sig == NULL || pubkey == NULL || data_size == 0)
        return NEB_VERIFY_ERROR;

    /* This boot image currently trusts key generation 1 only. */
    if(sig->key_version != 1)
        return NEB_VERIFY_KEY_UNTRUSTED;

    if(sig->security_version == 0)
        return NEB_VERIFY_ROLLBACK;

    /* Only the defined, currently-unused flags are accepted as zero. */
    if(sig->flags != 0 || sig->reserved != 0)
        return NEB_VERIFY_TAMPERED;
    for(size_t i = 0; i < sizeof(sig->reserved2); i++) {
        if(sig->reserved2[i] != 0)
            return NEB_VERIFY_TAMPERED;
    }

    /* Validate algorithm */
    if(sig->algorithm != NEB_VERIFY_ALG_ED25519 &&
       sig->algorithm != NEB_VERIFY_ALG_ECDSA_P384)
        return NEB_VERIFY_BAD_ALGORITHM;

    /* Confirm key_id is the SHA-256 identifier of the selected trust anchor. */
    uint8_t key_hash[32];
    neb_sha256(pubkey, 32, key_hash);
    uint8_t key_id_diff = 0;
    for(size_t i = 0; i < sizeof(sig->key_id); i++)
        key_id_diff |= key_hash[i] ^ sig->key_id[i];
    memset(key_hash, 0, sizeof(key_hash));
    if(key_id_diff != 0)
        return NEB_VERIFY_BAD_SIGNATURE;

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
    if(data == NULL)
        return NEB_VERIFY_ERROR;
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
    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, TRUSTED_PUBKEY);
}

NEB_VERIFY_RESULT
neb_verify_nkrn(const uint8_t *data, size_t size)
{
    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;
    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);
    return verify_sig_block(data, data_size, sig, NKRN_TRUSTED_PUBKEY);
}

NEB_VERIFY_RESULT
neb_verify_nbdrv(const uint8_t *data, size_t size)
{
    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;
    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);
    return verify_sig_block(data, data_size, sig, NBDRV_TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_ncfg(const uint8_t *data, size_t size)
{
    uint32_t mutable_off = 0;
    uint32_t security_off = 0;
    size_t signed_len = 0;
    const NEB_VERIFY_SIG_BLOCK *sig = NULL;

    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < 64 + NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    /* Preserve the verifier contract: a missing trailer is BAD_COMMIT. */
    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + size - NEB_VERIFY_SIG_BLOCK_SIZE);
    if(sig->commit_marker != NEB_VERIFY_COMMIT_MARKER)
        return NEB_VERIFY_BAD_COMMIT;
    if(size < 64 + 256 + NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_BAD_COMMIT;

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

    if(security_off < 64U ||
       (size_t)security_off > size - NEB_VERIFY_SIG_BLOCK_SIZE - 256U)
        return NEB_VERIFY_ERROR;
    if(mutable_off != 0 &&
       (mutable_off < 64U || mutable_off > security_off))
        return NEB_VERIFY_ERROR;

    signed_len = (mutable_off != 0) ? (size_t)mutable_off
                                    : (size_t)security_off;

    if(signed_len == 0 || signed_len > (size_t)security_off)
        return NEB_VERIFY_ERROR;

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
    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < 48 + NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, NBA_TRUSTED_PUBKEY);
}


NEB_VERIFY_RESULT
neb_verify_efi(const uint8_t *data, size_t size)
{
    if(data == NULL)
        return NEB_VERIFY_ERROR;
    if(size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return NEB_VERIFY_NOT_SIGNED;

    size_t data_size = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    const NEB_VERIFY_SIG_BLOCK *sig =
        (const NEB_VERIFY_SIG_BLOCK *)(data + data_size);

    return verify_sig_block(data, data_size, sig, STAGE2_TRUSTED_PUBKEY);
}



uint16_t
neb_verify_security_version(const uint8_t *data, size_t size)
{
    const NEB_VERIFY_SIG_BLOCK *sig;

    if(data == NULL || size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return 0;

    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + size - NEB_VERIFY_SIG_BLOCK_SIZE);
    if(sig->commit_marker != NEB_VERIFY_COMMIT_MARKER)
        return 0;

    return sig->security_version;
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
