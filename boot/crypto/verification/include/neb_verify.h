/*
 * neb_verify.h - Boot-Time Signature Verification API
 *
 * Freestanding verification for UEFI boot environment.
 * No OpenSSL dependency — uses embedded Ed25519 and SHA-256/512.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_VERIFY_H
#define NEB_VERIFY_H

#include <stdint.h>
#include <stddef.h>

/* ============================================================
 * Result Codes
 * ============================================================ */

typedef enum {
    NEB_VERIFY_OK               =  0,
    NEB_VERIFY_ERROR            = -1,
    NEB_VERIFY_BAD_COMMIT      = -2,
    NEB_VERIFY_BAD_ALGORITHM   = -3,
    NEB_VERIFY_BAD_CHECKSUM    = -4,
    NEB_VERIFY_KEY_UNTRUSTED   = -6,
    NEB_VERIFY_SIG_EXPIRED     = -7,
    NEB_VERIFY_ROLLBACK        = -8,
    NEB_VERIFY_BAD_SIGNATURE   = -10,
    NEB_VERIFY_NOT_SIGNED      = -11,
    NEB_VERIFY_TAMPERED        = -12
} NEB_VERIFY_RESULT;

/* ============================================================
 * Signature Block Layout (160 bytes, on-disk)
 * ============================================================ */

#define NEB_VERIFY_SIG_BLOCK_SIZE    160
#define NEB_VERIFY_COMMIT_MARKER     0x4E454253  /* "NEBS" */
#define NEB_VERIFY_ALG_ED25519       3
#define NEB_VERIFY_ALG_ECDSA_P384    4

/* Bump only with a signed trust-anchor/revocation-policy transition. */
#define NEB_VERIFY_TRUST_POLICY_VERSION 2U

#pragma pack(push, 1)
typedef struct {
    uint32_t algorithm;
    uint16_t key_version;
    uint16_t security_version;
    uint8_t  key_id[8];
    uint64_t timestamp;
    uint64_t expiration;
    uint8_t  data_hash[32];
    uint8_t  signature[64];
    uint16_t flags;
    uint16_t reserved;
    uint8_t  reserved2[24];
    uint32_t commit_marker;
} NEB_VERIFY_SIG_BLOCK;
#pragma pack(pop)

/* ============================================================
 * API
 * ============================================================ */

/* Initialize trust table (loads embedded public key) */
void neb_verify_init(void);
void neb_verify_set_time(uint64_t unix_time);

/* Verify full file (for NBT, NBM) */
NEB_VERIFY_RESULT
neb_verify_nbt(const uint8_t *data, size_t size);

NEB_VERIFY_RESULT
neb_verify_nbm(const uint8_t *data, size_t size);

NEB_VERIFY_RESULT
neb_verify_nkrn(const uint8_t *data, size_t size);

NEB_VERIFY_RESULT
neb_verify_nbdrv(const uint8_t *data, size_t size);

/* Verify NCFG (signed region [0..mutable_offset), or [0..security_offset)
 * when mutable_offset == 0; checked against NCFG_TRUSTED_PUBKEY) */
NEB_VERIFY_RESULT
neb_verify_ncfg(const uint8_t *data, size_t size);

/* Verify NBA (boot animation): whole image [0..total_size) - everything
 * before the trailing NEB_SIG_BLOCK - checked against
 * NBA_TRUSTED_PUBKEY */
NEB_VERIFY_RESULT
neb_verify_nba(const uint8_t *data, size_t size);

/* Verify EFI binary (embedded signature in last 160 bytes) */
NEB_VERIFY_RESULT
neb_verify_efi(const uint8_t *data, size_t size);

/* Read the signed anti-rollback version from the trailing block.
 * Call only after the corresponding neb_verify_* function succeeds. */
uint16_t neb_verify_security_version(const uint8_t *data, size_t size);

/* Result to string */
const char *neb_verify_result_str(NEB_VERIFY_RESULT result);

/* Trusted Ed25519 public key embedded in the boot chain (32 bytes).
 * Lets libnbm verify a module's INTERNAL NBM_SIGNATURE block against
 * the same anchor used for the external NEB_SIG_BLOCK. */
const uint8_t *neb_verify_trusted_pubkey(void);

/* The .nbt boot-table anchor (32 bytes): the key nbt-sign signs
 * boot tables with, embedded here so neb_verify_nbt() and the host
 * tools can be checked against one another.  One anchor per file
 * format - this one is NOT the .nbm key. */
const uint8_t *neb_verify_nbt_trusted_pubkey(void);

/* The .ncfg configuration anchor (32 bytes): the key ncfg-sign
 * signs configurations with, embedded here so neb_verify_ncfg() and
 * ncfg-verify can be checked against one another.  One anchor per
 * file format - this one is NOT the .nbm or .nbt key. */
const uint8_t *neb_verify_ncfg_trusted_pubkey(void);

/* The .nba boot-animation anchor (32 bytes): the key nba-sign signs
 * animations with, embedded here so neb_verify_nba() and nba-verify
 * can be checked against one another.  One anchor per file format -
 * this one is NOT the .nbm, .nbt or .ncfg key. */
const uint8_t *neb_verify_nba_trusted_pubkey(void);

#endif /* NEB_VERIFY_H */
