# Nebulon Security Module Specification v1.0

## 1. Overview

The Nebulon Security Module provides **generic, file-type-agnostic** cryptographic signing and verification for any arbitrary data. It is modeled after Windows EVTX security signing but exceeds it with additional protections.

**Key principle**: The security module never references NBT, NBM, NCFG, NVTX, or any other Nebulon file format. All operations work on raw byte buffers.

## 2. Architecture

```
security/
  include/         Public headers (neb_security.h, neb_sign.h, neb_key_table.h, ...)
  src/             Implementation (neb_sign.c, neb_key_table.c, ed25519.c, ...)
  tools/           CLI tools (neb_keygen, neb_sign_tool, neb_verify_tool, test_signing)
  spec/            This specification
  build/           Build artifacts
  Makefile         Build system
  VERSION          1.0.0.0
```

### 2.1 Library Components

| Component | Location | Description |
|-----------|----------|-------------|
| Freestanding | ed25519.c, sha256.c, sha512.c | Bootstrap-safe, no OpenSSL dependency |
| Host-side | neb_sign.c, neb_key_table.c, neb_aead.c, neb_tpm.c | OpenSSL 3.x required |

Both compile into `libnebcrypto.a`.

## 3. Signature Block (NEB_SIG_BLOCK)

160-byte packed on-disk structure appended to any data.

```
Offset  Size  Field
------  ----  -----
0x00    4     algorithm         (NEB_SIG_ALG_ED25519 = 1)
0x04    2     key_version       (rotation counter)
0x06    2     security_version  (anti-rollback counter)
0x08    8     key_id            (SHA-256(pubkey)[0..7])
0x10    8     timestamp         (unix epoch)
0x18    8     expiration        (unix epoch, 0 = no expiry)
0x20    32    data_hash         (SHA-256 of signed data)
0x40    64    signature         (Ed25519 over data_hash)
0x80    2     flags             (bitfield)
0x82    2     reserved          (must be zero)
0x84    24    reserved2         (must be zero)
0x9C    4     commit_marker     (0x4E454253 = "NEBS")
------  ----  -----
Total:  160 bytes
```

### 3.1 Signature Flags

| Bit | Name | Meaning |
|-----|------|---------|
| 0 | NEB_SIG_FLAG_FORWARD_SECURE | Signature is forward-secure |
| 1 | NEB_SIG_FLAG_REVOKED | Signature has been revoked |
| 2 | NEB_SIG_FLAG_KEY_ROTATED | Key has been rotated |

### 3.2 Algorithms

| ID | Name |
|----|------|
| 1 | NEB_SIG_ALG_ED25519 |

## 4. Signing Process

1. Compute SHA-256 of input data → `data_hash[32]`
2. Compute key_id = SHA-256(public_key)[0..7]
3. Create Ed25519 signature of `data_hash` using private key
4. Populate NEB_SIG_BLOCK fields (algorithm, key_version, security_version, key_id, timestamp, expiration, data_hash, signature, flags, commit_marker)
5. Return 160-byte block (caller appends to data)

**Signing binds**: data hash + timestamp + key_id + security_version + expiration

## 5. Verification Process

Verification proceeds in strict order:

1. **Commit marker check**: `commit_marker == 0x4E454253`
2. **Algorithm check**: `algorithm == NEB_SIG_ALG_ED25519`
3. **Data hash match**: Recompute SHA-256(data), compare with `sig.data_hash`
4. **Key ID match**: Verify `sig.key_id` matches expected key
5. **Revocation check**: Key must not be in revoked list
6. **Signature expiry**: `current_time <= sig.expiration` (if expiration != 0)
7. **Max lifetime check**: `current_time <= sig.timestamp + max_sig_lifetime`
8. **Anti-rollback**: `sig.security_version >= min_security_version`
9. **Ed25519 verify**: Cryptographic verification of signature

### 5.1 Result Codes

| Code | Name | Meaning |
|------|------|---------|
| 0 | NEB_SIG_OK | Verification passed |
| -1 | NEB_SIG_BAD_COMMIT | Commit marker invalid |
| -2 | NEB_SIG_BAD_ALGORITHM | Unknown algorithm |
| -3 | NEB_SIG_BAD_CHECKSUM | Data hash mismatch |
| -4 | NEB_SIG_KEY_UNTRUSTED | Key not in trusted table |
| -5 | NEB_SIG_KEY_REVOKED | Key is revoked |
| -6 | NEB_SIG_SIG_EXPIRED | Signature expired |
| -7 | NEB_SIG_MAX_LIFETIME | Exceeds max lifetime |
| -8 | NEB_SIG_ROLLBACK | Security version too low |
| -9 | NEB_SIG_BAD_SIGNATURE | Ed25519 verification failed |
| -10 | NEB_SIG_ERROR | Internal error |

## 6. Key Table

In-memory table of trusted Ed25519 public keys.

### 6.1 Limits

| Parameter | Value |
|-----------|-------|
| NEB_MAX_TRUSTED_KEYS | 16 |
| NEB_MAX_REVOKED_KEYS | 32 |
| NEB_MAX_AUDIT_ENTRIES | 64 |
| NEB_KEY_ID_SIZE | 8 |
| NEB_KEY_TABLE_MAGIC | 0x00544B4E ("NKT") |

### 6.2 Key Entry Fields

```c
typedef struct {
    uint8_t  pubkey[32];         // Ed25519 public key
    uint8_t  key_id[8];         // SHA-256(pubkey)[0..7]
    uint16_t key_version;        // Version for rotation tracking
    uint16_t security_version;   // Minimum security version
    uint64_t created_at;         // Creation timestamp
    uint64_t expires_at;         // Expiration (0 = no expiry)
    uint8_t  enabled;            // Key enabled flag
    uint8_t  revoked;            // Revocation status
    uint16_t policy_flags;       // Usage policy
} NEB_KEY_ENTRY;
```

### 6.3 Key Policy Flags

| Bit | Name | Meaning |
|-----|------|---------|
| 0 | NEB_KEY_POLICY_SIGNING | Key can be used for signing |
| 1 | NEB_KEY_POLICY_VERIFYING | Key can be used for verification |
| 2 | NEB_KEY_POLICY_ADMIN | Key has administrative privileges |
| 3 | NEB_KEY_POLICY_EMBEDDED | Key is embedded in firmware |

### 6.4 Revocation Reasons

| Code | Name |
|------|------|
| 1 | NEB_REVOK_KEY_COMPROMISE |
| 2 | NEB_REVOK_KEY_EXPIRED |
| 3 | NEB_REVOK_KEY_ROTATED |
| 4 | NEB_REVOK_POLICY_CHANGE |
| 5 | NEB_REVOK_ADMINISTRATIVE |

## 7. Key Management Operations

### 7.1 Add Key
```c
int neb_key_table_add(const uint8_t pubkey[32], uint16_t key_version,
                       uint16_t security_version, uint64_t expires_at,
                       uint16_t policy_flags);
```

### 7.2 Revoke Key
```c
int neb_key_table_revoke(const uint8_t key_id[NEB_KEY_ID_SIZE],
                          NEB_REVOK_REASON reason);
```

### 7.3 Rotate Key
Revoke old key, add new key with incremented version.
```c
int neb_key_table_rotate(const uint8_t old_key_id[NEB_KEY_ID_SIZE],
                          const uint8_t new_pubkey[32],
                          uint16_t new_key_version,
                          uint16_t new_security_version);
```

### 7.4 Export/Import
Binary serialization of the entire key table for persistence.
```c
int neb_key_table_export(uint8_t *out, size_t max_size);
int neb_key_table_import(const uint8_t *data, size_t len);
```

## 8. Tools

| Tool | Purpose |
|------|---------|
| neb_keygen | Generate Ed25519 keypairs (pub + priv PEM) |
| neb_sign_tool | Sign any file → data + 160-byte block |
| neb_verify_tool | Verify signed file against trusted key table |
| test_signing | End-to-end test suite (47 tests) |

## 9. Build

```bash
make clean && make all    # Builds libnebcrypto.a + tools
make test                 # Builds and runs test_signing
```

### 9.1 Dependencies

- OpenSSL 3.x (libssl, libcrypto) — for Ed25519, AEAD, key I/O
- GCC with `-std=gnu99` or later

## 10. Security Properties

1. **Forward-secure signing**: Compromised key cannot forge signatures for data signed before compromise
2. **Key revocation**: Revoked keys are immediately invalidated
3. **Key rotation**: Old key revoked, new key added atomically
4. **Anti-rollback**: Security version prevents downgrade attacks
5. **Maximum lifetime**: Signatures expire after configurable duration
6. **Tamper detection**: Any modification to signed data or signature block is detected
7. **512-bit flip resistance**: All single bit flips in signature are detected
8. **Private key never on disk image**: Only public keys stored on disk
