# Nebulon OS Security Subsystem

This directory owns reusable cryptographic primitives and OS-side key-management components. It is not host security. Boot is the first consumer; later OS subsystems can use the same primitives without moving boot policy into the crypto library.

## 1. Source layout

```text
security/
├── crypto/
│   ├── verification/
│   │   ├── include/    Ed25519, SHA-256, SHA-512 and NEB verifier APIs
│   │   └── src/        freestanding signature/hash implementation
│   └── encryption/
│       ├── include/    AES-256, GCM, HKDF and NBEN boot API
│       └── src/        freestanding AES-256-GCM/HKDF implementation
└── key-management/
    ├── security/
    │   ├── common/     shared host signing/verification tools
    │   ├── nbm/        NBM signing identity and keygen
    │   ├── nbt/        NBT signing identity and keygen
    │   ├── ncfg/       NCFG signing identity and keygen
    │   ├── nba/        NBA signing identity and keygen
    │   ├── nbdrv/      NBDRV signing identity
    │   └── nkrn/       NKRN signing identity
    └── encryption/
        └── nbm/        NBKM key container, keygen and TPM provisioning
```

## 2. Ownership boundaries

- `security/crypto/verification/`: reusable digest and signature verification. It does not decide which artifact is trusted; callers select the format-specific trust anchor and policy.
- `security/crypto/encryption/`: reusable AES-256-GCM and HKDF implementation plus the freestanding NBEN decryption API.
- `security/key-management/`: format-specific key generation, NBKM key-file handling and target TPM provisioning tools.
- `boot/`: UEFI boot policy, trust-anchor selection, file-format sequencing, TPM access, rollback and recovery decisions.
- Host signing CLIs are build-time tools. They are not linked into the EFI runtime.

## 3. Cryptographic responsibilities

| Requirement | Mechanism |
|---|---|
| Publisher authenticity/integrity | Ed25519 detached NEB signature |
| Confidentiality and ciphertext integrity | AES-256-GCM |
| Per-file encryption key derivation | HKDF-SHA256 |
| Boot-time key release | TPM 2.0 NV read under SHA-256 PCR 7 policy |
| Anti-rollback | TPM NV monotonic counter |
| Measured boot | TCG2 event extension, PCR 4 |

Encryption and signatures are complementary. A valid GCM tag does not establish publisher identity; a valid signature does not conceal the payload.

The current NBEN header is 64 bytes. AES-GCM uses a 96-bit nonce and 128-bit tag. The boot decryptor derives a per-file key from the master key, salt, key identifier, file type and flags.

**Current design debt:** the GCM call currently supplies no associated data. The NBEN header is structurally validated but its immutable fields are not cryptographically bound as AAD. A versioned format revision should bind those fields before production.

## 4. Key release model

The UEFI implementation reads 64 bytes from TPM NV index `0x01800001`:

- bytes 0–31: AES-256 master key;
- bytes 32–63: HKDF salt.

The index is readable through a policy session bound to SHA-256 PCR 7. The companion index `0x01800002` stores the monotonic security-version counter. Provisioning is performed by `security/key-management/encryption/nbm/provision-tpm-key.sh`.

The public salt constant in `crypto/encryption/include/neb_enc_key.h` is not the master key. The runtime obtains the master key and paired salt from TPM NV.

The current NBKM key file is a shared development input used by packaging and provisioning. The TPM protects access to provisioned NV data under its PCR policy, but the shared input does not create a unique master key per installation. Per-device key provisioning/derivation and recovery need to be completed.

## 5. Trust anchors

The boot verifier contains distinct public anchors for NBM, NBT, NCFG and NBA. The current Stage-2 packer uses the NBM signing identity rather than a dedicated Stage-2 identity. NKRN and NBDRV have separate format signing identities used by the kernel/driver payload signing tools and boot-side verification.

Public trust anchors may be embedded. Private signing keys and master encryption keys must never be embedded in EFI or NBM runtime binaries.

## 6. Test expectations

Keep tests for:

- Known-answer vectors and cross-implementation compatibility.
- Invalid signatures, wrong trust anchors and revoked/unknown key identifiers.
- GCM tag tampering, wrong file type, malformed headers, truncation and oversized lengths.
- TPM missing-index, PCR-policy mismatch, invalid NV data and rollback.
- Recovery behavior when trust checks fail.
- Memory clearing and fail-closed behavior.

The current QEMU workflow validates several of these with OVMF+swtpm. It is not a replacement for physical TPM testing or independent cryptographic review.

## 7. Scope exclusions

This subsystem documentation concerns Nebulon's OS-side security. GitHub permissions, repository secrets, developer workstation protection, host OS security and hypervisor hardening are not part of this boot-security workstream.

See `boot/SECURITY-HARDENING-PLAN.md` for implementation status and remaining OS-side acceptance gates.
