# Security Module - Status & Roadmap

## Current Security Features (Implemented & Tested)

### Core Signing (neb_sign)
- **Ed25519** signing/verification — host-side via OpenSSL
- **Ed25519** freestanding verification — ref10/SUPERCOP field arithmetic (10×int32), ge_double_scalarmult_vartime, no heap
- **ECDSA P-384** signing/verification — FIPS-approved curve
- **NEB_SIG_BLOCK** (160 bytes) — per-file, appended at end
- **Metadata-covered signatures** — timestamp, expiration, security_version, flags, key_id all signed
- **Forward-secure signing** — HKDF-derived per-signature key, master_key evolution, erasure
- **Constant-time verification** — `neb_consttime_memcmp()`
- **Secure zeroization** — `neb_secure_zeroize()` (explicit_bzero)

### Boot-Time Verification (neb_verify)
- **Ed25519 verification** — ref10 field/group arithmetic, streaming SHA-512 (arbitrary message size)
- **ECDSA P-384 verification** — dual-key support (stub in freestanding, full in OpenSSL builds)
- **Signature expiration** — checked via `NEB_VERIFY_CTX.current_time`
- **Security version anti-rollback** — `NEB_VERIFY_CTX.min_security_version` enforced
- **Algorithm policy** — require Ed25519-only or ECDSA P-384-only via context flags
- **Format-aware verification** — NBT, NBM, NCFG (mutable region), EFI binary

### SHA-2/SHA-512 (freestanding)
- **SHA-256** — FIPS 180-4, verified against RFC 6234 test vectors
- **SHA-512** — FIPS 180-4, streaming API (`sha512_init/update/final`), verified against RFC 6234 test vectors
- **Ed25519 hash** — SHA-512 streaming used for `H(R || pk || msg)` (no message size limit)

### Key Management (neb_key_table)
- **Trusted key table** — loaded from `security/keys/signing.{priv,pub}.pem`
- **Key revocation** — revoked key_ids rejected on every verify
- **Key expiration** — `key_expiration` field checked
- **Signature expiration** — `expiration` field checked
- **Security version anti-rollback** — prevents version downgrade attacks
- **Forward-secure bounds** — `max_signing_count` enforced

### X.509 PKI (neb_x509)
- **CA certificate generation** — self-signed, P-384, SHA-384
- **End-entity cert generation** — signed by CA
- **Chain validation** — trust anchor verification
- **Cert info parsing** — subject, issuer, serial, validity, purpose, CA flag
- **Validity checking** — time-based notBefore/notAfter

### Certificate Revocation (neb_crl)
- **CRL creation** — signed by CA key
- **Certificate revocation** — with reason codes (RFC 5280)
- **Certificate unrevoke** — remove from CRL
- **Revocation checking** — serial-based lookup
- **CRL signature verification** — against CA cert
- **CRL info parsing** — issuer, timestamps, entry list

### Trusted Timestamps (neb_timestamp)
- **Timestamp creation** — TSA cert-based, SHA-256 imprint
- **Timestamp verification** — cert hash match, signature check
- **RFC 3161 compatible** — TSA cert with timeStamping EKU
- **Binary serialization** — variable-length token format
- **Policy enforcement** — max data size, token lifetime, clock skew

### Proprietary Code Encryption (encryption/)
- **AES-256-GCM authenticated encryption** — government-grade (NIST SP 800-38D)
- **HKDF-SHA256 key derivation** — master key → per-file keys
- **Encrypts .nbm files** — Nebulon Binary Modules (boot code)
- **Encrypts nebuloader.efi** — UEFI boot manager
- **Random nonces** — 12-byte per-encryption, never reused
- **Key file management** — generate, load, store master keys
- **Batch encryption** — recursive directory scan
- **Tamper detection** — GCM tag verification rejects corrupted files
- **64-byte encrypted header** — magic, version, algorithm, key_id, nonce, sizes

### Audit Trail (neb_audit)
- **Hash-chained entries** — each entry's prev_hash = previous entry's entry_hash
- **Tamper-evident** — any modification breaks the chain
- **Event types** — SIGN, VERIFY, KEY_GENERATED, etc.
- **Binary log format** — fixed-size entries (368 bytes)
- **Text export** — human-readable audit log
- **Entry count/verification** — chain integrity checks

### TPM Interface (neb_tpm)
- **Null backend** — for host-side development
- **Pluggable driver interface** — kernel registers own backend
- **TPM hash extend** — available when backend loaded
- **TPM sign/verify** — available when backend loaded

### FIPS Compliance (neb_sign)
- **FIPS 140 self-tests (KAT)** — SHA-256 vectors, HKDF RFC 5869 Test Case 1
- **OpenSSL FIPS provider** — `neb_fips_init()` attempts FIPS mode
- **Fallback KAT** — runs own tests if FIPS provider unavailable

### Build & Deploy
- **`libnebcrypto.a`** — static library, 8 modules, ~5000 lines
- **Tools** — `sign`, `verify`, `keygen` (auto-discover keys)
- **Tests** — `test_signing` (512+ tests), `test_gov` (36 tests), `test_encryption` (18 tests)
- **`make deploy`** — signs .nvtx files on EFI partition
- **`make install`** — copies to `tools/` and `tests/`

---

## What's Missing (Future Implementation)

### Priority 1 — Operational Tools
| Feature | Description | Effort |
|---------|-------------|--------|
| **Key rotation CLI** | `keygen --rotate` — generate new keypair, update key table | Low |
| **CRL distribution** | Publish CRL to EFI partition, auto-refresh | Medium |
| **Audit log encryption** | Wrap audit entries with AES-256-GCM | Low |

### Priority 2 — PKI Infrastructure
| Feature | Description | Effort |
|---------|-------------|--------|
| **Multi-level PKI** | Root CA → Intermediate CA → EE certs | Medium |
| **OCSP responder** | Online certificate status checking | Medium |
| **Certificate renewal** | Auto-renew before expiry | Medium |
| **Key escrow** | Split-key recovery (Shamir's Secret Sharing) | High |

### Priority 3 — Hardware Integration
| Feature | Description | Effort |
|---------|-------------|--------|
| **PKCS#11 backend** | HSM token support via neb_tpm interface | High |
| **TPM 2.0 backend** | Full TPM2 TSS integration | High |
| **Secure Boot chain** | UEFI Secure Boot integration | Very High |

### Priority 4 — Formal Verification
| Feature | Description | Effort |
|---------|-------------|--------|
| **Tamarin model** | Prove signature security properties | Very High |
| **FIPS 140-3 cert** | Formal certification process | Very High |
| **Common Criteria** | EAL4+ evaluation | Very High |

---

## File Format Security Summary

| Format | Signature Location | Signed Region | Algorithm | Status |
|--------|-------------------|---------------|-----------|--------|
| **NVTX** | First 4096 bytes (header) | Header only (runtime appends events) | Ed25519 / ECDSA P-384 | ✅ Implemented |
| **NBM** | NBM_SIGNATURE (520 bytes) at end | Full image (CRC64 before sign) | Ed25519 / ECDSA P-384 | ⚠️ Deploy not signing |
| **NBT** | NBT_SECURITY (512 bytes) at end | Header + entries + strings | Ed25519 | ⚠️ Deploy not signing |
| **NCFG** | NCFG_SECURITY (256 bytes) at end | Header + sections + keys + strings | Ed25519 | ⚠️ Deploy not signing |

**All four formats use the same NEB_SIG_BLOCK structure.** The `sign` and `verify` tools are format-agnostic — they sign arbitrary buffers. The `--nvtx` flag in the tools signs only the first 4096 bytes (for mutable files like NVTX). For NBM/NBT/NCFG (immutable after creation), the full file should be signed.

---

## Key Files

| Path | Description |
|------|-------------|
| `encryption/include/neb_encryption.h` | Encryption API — AES-256-GCM, key management |
| `encryption/src/neb_encryption.c` | Encryption implementation |
| `encryption/tools/encrypt` | Encryption CLI tool |
| `encryption/tools/decrypt` | Decryption CLI tool |
| `encryption/tools/test_encryption` | Encryption test suite (18 tests) |
| `encryption/Makefile` | Encryption build system |
|------|-------------|
| `security/include/neb_sign.h` | Signing API — NEB_SIG_BLOCK, Ed25519, ECDSA P-384 |
| `security/include/neb_x509.h` | X.509 certificate management |
| `security/include/neb_crl.h` | CRL management |
| `security/include/neb_timestamp.h` | Trusted timestamping |
| `security/include/neb_audit.h` | Hash-chained audit trail |
| `security/include/neb_key_table.h` | Trusted key table, revocation |
| `security/include/neb_tpm.h` | TPM interface (pluggable) |
| `security/include/neb_aead.h` | AES-256-GCM with HKDF |
| `security/ed25519.c` | Freestanding Ed25519 verification (ref10, no heap) |
| `security/sha512.h` | Freestanding SHA-512 API (streaming + one-shot) |
| `security/sha512.c` | Freestanding SHA-512 implementation |
| `security/sha256.c` | Freestanding SHA-256 implementation |
| `security/neb_verify.c` | Boot-time verification (Ed25519, anti-rollback, expiration) |
| `security/neb_verify.h` | Boot-time verification API |
| `security/precomp_data.h` | Ed25519 precomputed base point table |
| `security/src/neb_sign.c` | Core signing implementation |
| `security/src/neb_x509.c` | X.509 implementation |
| `security/src/neb_crl.c` | CRL implementation |
| `security/src/neb_timestamp.c` | Timestamp implementation |
| `security/src/neb_audit.c` | Audit trail implementation |
| `security/src/neb_key_table.c` | Key table implementation |
| `security/src/neb_tpm.c` | TPM backend |
| `security/src/neb_aead.c` | AEAD implementation |
| `security/tools/sign` | Signing tool (format-agnostic) |
| `security/tools/verify` | Verification tool (format-agnostic) |
| `security/tools/keygen` | Key generation tool |
| `security/tools/test_signing` | Core signing tests (512+) |
| `security/tools/test_gov` | Gov-grade module tests (36) |
| `security/Makefile` | Build system, deploy, install |
| `security/spec/SECURITY-SPEC.md` | Full specification |
