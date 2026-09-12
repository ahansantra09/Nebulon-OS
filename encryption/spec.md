# Nebulon Encryption Specification

**Version:** 7.0  
**Date:** 2026-09-12  
**Classification:** INTERNAL

---

## 1. Overview

This document specifies the encryption architecture for Nebulon-OS,
covering AES-256-GCM authenticated encryption, key derivation, and
keyfile management.

## 2. Encryption Architecture

### 2.1 Key Hierarchy

```
Master Key (32 bytes, random)
  │
  ├─ HKDF-SHA256(salt, key_id ‖ file_type ‖ flags)
  │   = File Key (32 bytes, per-file)
  │
  └─ AES-256-GCM(nonce, File Key, plaintext)
      = Ciphertext + 16-byte GCM Tag
```

### 2.2 File Encryption

Files are encrypted as a whole (including internal signatures):

```
+---------------------------+
| NEB_ENC_HEADER (64 B)     |
+---------------------------+
| Ciphertext (variable)     |
+---------------------------+
| GCM Tag (16 B)            |
+---------------------------+
```

### 2.3 NEB_ENC_HEADER (64 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | "NBEN" |
| 0x04 | 2 | version | Format version (1) |
| 0x06 | 2 | algorithm | 1=AES-256-GCM |
| 0x08 | 8 | key_id | SHA-256(master_key)[0..7] |
| 0x10 | 12 | nonce | Random GCM nonce |
| 0x1C | 4 | plaintext_size | Original file size |
| 0x20 | 4 | ciphertext_size | Encrypted data size |
| 0x24 | 2 | tag_size | 16 |
| 0x26 | 2 | file_type | 1=NBM 2=EFI 3=KERNEL |
| 0x28 | 2 | flags | Signed, compressed flags |
| 0x2A | 2 | reserved | Zero |
| 0x2C | 16 | reserved2 | Future use |

### 2.4 File Type Isolation

Different file types derive different keys from the same master key:

| File Type | HKDF Info String | Description |
|-----------|-----------------|-------------|
| NBM (0x01) | "Nebulon-NBM-FileKey" | Boot modules |
| EFI (0x02) | "Nebulon-EFI-FileKey" | nebuloader.efi |
| KERNEL (0x03) | "Nebulon-KRN-FileKey" | Kernel |

### 2.5 HKDF-SHA256 (RFC 5869)

Key derivation uses HKDF-SHA256:
1. Extract: `PRK = HMAC-SHA256(salt, master_key)`
2. Expand: `FileKey = HMAC-SHA256(PRK, info ‖ counter)`

### 2.6 AES-256-GCM (NIST SP 800-38D)

Authenticated encryption:
- 256-bit key (from HKDF)
- 96-bit nonce (random per file)
- 128-bit authentication tag
- No associated data (AAD)

### 2.7 Boot-Time Decryption

During UEFI boot, the bootloader decrypts files:

```
1. Read encrypted file from ESP
2. Validate NEB_ENC_HEADER (magic, version, sizes)
3. Derive file key: HKDF(master_key, key_id, file_type)
4. Decrypt: AES-256-GCM(file_key, nonce, ciphertext, tag)
5. Verify tag (constant-time comparison)
6. Return plaintext
```

**Security guarantee:** Without the master key, encrypted files cannot be
read, modified, or extracted from the disk image.

## 3. Keyfile Management

### 3.1 NEB_ENC_KEYFILE (112 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | "NBKM" |
| 0x04 | 2 | version | Key file version (1) |
| 0x06 | 2 | algorithm | Key derivation algorithm |
| 0x08 | 2 | key_size | 32 |
| 0x0A | 8 | key_id | Key identifier |
| 0x12 | 32 | salt | HKDF salt |
| 0x32 | 32 | master_key | Encrypted master key |
| 0x52 | 16 | tag | GCM tag |
| 0x62 | 16 | reserved | [15]=1 if passphrase-encrypted |

### 3.2 Passphrase Key Wrapping

100,000 iterations of PBKDF2-HMAC-SHA256:
1. `wrapping_key = PBKDF2(passphrase, salt, 100000, SHA-256)`
2. `encrypted_key = AES-256-GCM(wrapping_key, nonce, master_key)`
3. Store: encrypted_key + tag + nonce in keyfile

### 3.3 Legacy Mode

If passphrase is NULL, master key is stored in plaintext (backward-compatible).

## 4. Freestanding Encryption (Boot)

### 4.1 AES-256 Core

Pure C implementation (boot/encryption/aes256.c):
- S-box lookup table
- Key expansion (14 rounds, 240-byte expanded key)
- CTR mode for GCM
- No heap, no stdlib

### 4.2 GCM Mode

Galois/Counter Mode (boot/encryption/gcm.c):
- GHASH polynomial multiplication over GF(2^128)
- Bit-by-bit multiplication (correctness, not speed)
- Constant-time tag verification
- One-shot and streaming APIs

### 4.3 HKDF-SHA256

Freestanding HKDF (boot/encryption/hkdf.c):
- HMAC-SHA256 using streaming SHA-256
- Extract and Expand phases
- Uses boot/security/sha256.c for SHA-256

## 5. Host-Side Encryption (Build Tools)

### 5.1 Tools

| Tool | Description |
|------|-------------|
| `encryption/build/tools/encrypt` | Encrypt files |
| `encryption/build/tools/decrypt` | Decrypt files |
| `encryption/build/tools/test_encryption` | Test suite (18 tests) |

### 5.2 CLI Usage

```bash
# Generate random master key
encrypt --keygen master.key

# Encrypt all .nbm files in a directory
encrypt --key master.key -dir /path/to/nbm/

# Decrypt a single file
decrypt --key master.key file.nbm.enc

# Generate passphrase-encrypted keyfile
encrypt --keygen --passphrase "secret" master.key
```

## 6. Security Properties

| Property | Mechanism |
|----------|-----------|
| Confidentiality | AES-256-GCM encryption |
| Integrity | GCM authentication tag |
| Key isolation | Per-file keys via HKDF |
| Passphrase protection | PBKDF2-HMAC-SHA256 (100K iterations) |
| Anti-tampering | Constant-time tag verification |
| Memory safety | Keys zeroed after use |
| Boot security | Freestanding decryption (no OS dependency) |

## 7. Constraints

| Parameter | Limit |
|-----------|-------|
| Max file size | 4 GB |
| Max master key size | 32 bytes |
| HKDF max output | 8160 bytes |
| PBKDF2 iterations | 100,000 |
| GCM tag size | 16 bytes |
| GCM nonce size | 12 bytes |
| Keyfile size | 112 bytes |

---

*End of encryption specification.*
