# Nebulon Security Specification

**Version:** 7.0  
**Date:** 2026-09-12  
**Classification:** INTERNAL

---

## 1. Overview

This document specifies the security architecture for Nebulon-OS, covering
signature verification, key management, anti-rollback, and memory protection.

## 2. Security Architecture

### 2.1 Trust Chain

```
UEFI Firmware (ROM)
  └─ BOOTX64.EFI (Transferer) — Root of trust, NOT signed
       └─ nebuloader.efi — Ed25519 signed
            ├─ nebulon.nbt — Ed25519 signed
            ├─ {GUID}.ncfg — Ed25519 signed, mutable region
            └─ {GUID}.nbm — Ed25519 signed, AES-256-GCM encrypted
```

### 2.2 Signature Block (NEB_SIG_BLOCK)

All signed files end with a 160-byte signature block:

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | 3=Ed25519, 4=ECDSA P-384 |
| 0x04 | 2 | key_version | Key rotation version |
| 0x06 | 2 | security_version | Anti-rollback counter |
| 0x08 | 8 | key_id | SHA-256(pubkey)[0..7] |
| 0x10 | 8 | timestamp | Signing time (epoch) |
| 0x18 | 8 | expiration | Expiry (0 = no expiry) |
| 0x20 | 32 | data_hash | SHA-256(signed_data) |
| 0x40 | 64 | signature | Ed25519 / ECDSA P-384 |
| 0x80 | 2 | flags | Bit flags |
| 0x82 | 2 | reserved | Zero |
| 0x84 | 24 | reserved2 | Zero |
| 0x9C | 4 | commit_marker | 0x4E454253 ("NEBS") |

### 2.3 Ed25519 Verification (Freestanding)

The boot-time verification uses ref10/SUPERCOP Ed25519 implementation:
- Field arithmetic: 10 × int32 ( radix-2^25.5 )
- Point operations: Extended coordinates (ge_scalarmult_base, ge_double_scalarmult_vartime)
- Precomputed base table for generator point
- Streaming SHA-512 for message hashing (no size limit)
- Constant-time operations throughout

**Verification equation:**
```
pack(-[h]A + [s]B) == R
where h = SHA-512(R ‖ pubkey ‖ metadata_hash)
```

### 2.4 ECDSA P-384 (Host-Side)

ECDSA P-384 verification is available at build/deploy time via OpenSSL:
- P-384 prime field arithmetic (6 × uint64 limbs)
- Jacobian point operations
- Scalar arithmetic mod n (curve order)
- Full ECDSA verify algorithm

**Note:** ECDSA P-384 is NOT supported in freestanding boot code because the
160-byte signature block cannot accommodate the 96-byte ECDSA signature plus
97-byte public key. ECDSA is enforced only at build/deploy time.

### 2.5 Anti-Rollback

`security_version` is a monotonic 16-bit counter in each signature block.
Verification rejects any file whose `security_version < min_security_version`
configured in `NEB_VERIFY_CTX`.

### 2.6 Expiration

`expiration` is a 64-bit Unix epoch timestamp. If non-zero, verification
rejects the file when `current_time > expiration`.

### 2.7 Algorithm Policy

`NEB_VERIFY_CTX` enforces algorithm policy:
- `require_ed25519`: Only Ed25519 signatures accepted
- `require_ecdsa`: Only ECDSA P-384 signatures accepted
- Both zero: Either algorithm accepted

### 2.8 Key Management

#### Trusted Key Table
- 16 slots for trusted public keys
- 32 slots for revoked keys
- Key rotation via `key_version` field
- Revocation checked against `NEB_KEY_TABLE`

#### Embedded Trusted Key
The boot-time verification uses a single embedded Ed25519 public key:
```c
static const uint8_t TRUSTED_PUBKEY[32] = {
    0xcf, 0x5c, 0x3d, 0x0e, 0xc3, 0x6d, 0xa7, 0x76,
    0xb0, 0x46, 0xf7, 0x48, 0xa3, 0x1f, 0x71, 0x12,
    0xc2, 0x01, 0x81, 0x75, 0x90, 0x4d, 0x28, 0xd2,
    0xdd, 0x57, 0xd9, 0x47, 0x2e, 0xec, 0x9e, 0xc5
};
```

### 2.9 TPM Integration

Minimal TPM 2.0 backend via TIS (TPM Interface Specification):
- `TPM2_Startup` (TPM_SU_CLEAR)
- `TPM2_PCR_Extend` (SHA-256 digests)
- `TPM2_PCR_Read`
- NV storage for security version counter

PCR measurements:
- PCR[0]: NBT hash
- PCR[1]: NCFG hash
- PCR[2]: NBM hash
- PCR[3]: nebuloader.efi hash

### 2.10 Memory Protection

- All cryptographic keys zeroed after use
- Constant-time comparisons for all security-critical operations
- No heap allocation in freestanding code
- Stack-based buffers only (no global mutable state)

## 3. API

### 3.1 Verification API

```c
/* Initialize trust table */
void neb_verify_init(void);

/* Simple verification (backward-compatible) */
NEB_VERIFY_RESULT neb_verify_nbt(const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_nbm(const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_ncfg(const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_efi(const uint8_t *data, size_t size);

/* Context-aware verification (with security policy) */
NEB_VERIFY_RESULT neb_verify_nbt_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);
NEB_VERIFY_RESULT neb_verify_nbm_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);
NEB_VERIFY_RESULT neb_verify_ncfg_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);
NEB_VERIFY_RESULT neb_verify_efi_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);
```

### 3.2 Result Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NEB_VERIFY_OK | Verification passed |
| -1 | NEB_VERIFY_ERROR | Internal error |
| -2 | NEB_VERIFY_BAD_COMMIT | Commit marker missing |
| -3 | NEB_VERIFY_BAD_ALGORITHM | Unsupported algorithm |
| -4 | NEB_VERIFY_BAD_CHECKSUM | Checksum mismatch |
| -6 | NEB_VERIFY_KEY_UNTRUSTED | Key not in trust table |
| -7 | NEB_VERIFY_SIG_EXPIRED | Signature has expired |
| -8 | NEB_VERIFY_ROLLBACK | Security version downgrade |
| -10 | NEB_VERIFY_BAD_SIGNATURE | Signature verification failed |
| -11 | NEB_VERIFY_NOT_SIGNED | File has no signature block |
| -12 | NEB_VERIFY_TAMPERED | Data hash mismatch |

## 4. Build Tools

| Tool | Description |
|------|-------------|
| `security/build/tools/sign` | Ed25519/ECDSA signing |
| `security/build/tools/verify` | Signature verification |
| `security/build/tools/keygen` | Ed25519 keypair generation |

## 5. Constraints

| Parameter | Limit |
|-----------|-------|
| Max signature block size | 160 bytes |
| Max key name | 63 chars |
| Ed25519 message size | Unlimited (streaming SHA-512) |
| ECDSA P-384 message size | Unlimited (streaming SHA-384) |
| Anti-rollback max version | 65535 |
| Trusted keys | 16 |
| Revoked keys | 32 |

---

*End of security specification.*
