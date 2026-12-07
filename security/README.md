# Nebulon OS Security and Cryptography

This directory owns Nebulon's OS-side key lifecycle and provisioning material. Shared cryptographic implementation lives at the repository root in `crypto/`; boot-only policy and UEFI integration live in `boot/crypto/`. Format-specific host tools remain with their owning formats.

## 1. Source layout

```text
crypto/
├── verification/
│   ├── include/                 Ed25519 and SHA-256/SHA-512 APIs
│   └── src/                     Freestanding signature/hash primitives
├── encryption/
│   ├── include/                 AES-256, GCM, HKDF and NBEN APIs
│   ├── src/                     Freestanding encryption primitives
│   └── host/
│       ├── include/encryption/  Host encryption API
│       └── src/encryption/      OpenSSL-backed host encryption implementation
├── security/
│   └── host/
│       ├── include/             Shared host signing, PEM and file APIs
│       └── src/                 OpenSSL-backed host signing and file helpers
├── Makefile
└── specsheet.md

boot/crypto/
├── verification/
│   ├── include/                 Boot verification policy API
│   └── src/                     Embedded trust anchors and boot verification
├── encryption/
│   ├── include/                 Boot decryption integration API
│   └── src/                     NBEN validation and boot decryption integration
├── build/lib/libnebbootsec.a    Boot-only integration archive
├── Makefile
└── specsheet.md

security/
└── key-management/
    ├── security/                Per-format signing identities and keygen sources
    └── encryption/              NBKM material and TPM provisioning
```

## 2. Ownership boundaries

- `crypto/verification/`: reusable, freestanding digest and signature primitives. It does not select trusted Nebulon artifacts or own format policy.
- `crypto/encryption/`: reusable AES-256, GCM and HKDF primitives. The `host/` subfolder contains host-only encryption implementation; it is never linked into UEFI runtime binaries.
- `crypto/security/host/`: shared host-only signing, PEM-key and file helpers. Format-specific command-line tools compile/link these helpers but stay in their existing owning folders, such as `boot/nbm/tools/`, `boot/nbt/tools/`, `boot/ncfg/tools/`, `boot/nba/tools/`, `kernel/nkrn/tools/` and `drivers/nbdrv/tools/`.
- `crypto/build/lib/libnebcrypto.a`: shared freestanding cryptographic primitives. It contains no host OpenSSL helpers and is reused by OS components.
- `boot/crypto/`: boot-only verification policy, embedded boot trust anchors and NBEN decryption integration. It contains no standalone host tools or key-generation programs.
- `boot/crypto/build/lib/libnebbootsec.a`: boot-specific integration archive. It depends on `libnebcrypto.a` and does not duplicate its primitives.
- `security/key-management/`: signing identities, key-generation sources, NBKM key-file handling and TPM provisioning scripts. It is not a general-purpose crypto implementation directory.

## 3. Build and link flow

```text
crypto/Makefile
    └── crypto/build/lib/libnebcrypto.a
             │
             ├── OS components and format tools that need shared primitives
             │
             └── boot/crypto/Makefile
                    └── boot/crypto/build/lib/libnebbootsec.a

crypto/security/host + crypto/encryption/host
    └── compiled by the owning host-tool Makefile
        (no host helper archive is linked into UEFI runtime)
```

Build the shared primitives with `make -C crypto` and run their tests with `make -C crypto test`. Build boot integration with `make -C boot/crypto`. Each Makefile provides a `list` target. Format-specific Makefiles own their universal tool executable and link only the helper objects they need.

## 4. Cryptographic responsibilities

| Requirement | Mechanism |
|---|---|
| Publisher authenticity and integrity | Ed25519 detached NEB signature |
| Confidentiality and ciphertext integrity | AES-256-GCM |
| Per-file encryption key derivation | HKDF-SHA256 |
| Device-bound key wrapping | RSA-3072 OAEP-SHA256 to the TPM device wrapping key |
| Boot-time key release | TPM 2.0 device key identity checked against PCR-7-protected NV |
| Anti-rollback | TPM NV monotonic security-version state |
| Measured boot | TCG2 event extension and PCR measurement |

Encryption and signatures are complementary. A valid GCM tag does not establish publisher identity; a valid signature does not conceal a payload.

## 5. Current encrypted boot package flow

The current package flow is NBDE v1 wrapping an NBEN v2 encrypted payload. The per-artifact NBKM key material is wrapped to the device TPM public key using RSA-3072 OAEP-SHA256. The private wrapping key remains TPM-resident at persistent handle `0x81010002`; its public-key identity is checked against PCR-7-protected NV index `0x01800007`. The legacy shared-key NV-index route is not the active NBDE v1 flow.

The complete 64-byte NBEN v2 header is authenticated as GCM additional authenticated data. Boot-side GCM is decrypt-only, authenticates the complete ciphertext before accepting plaintext, enforces the boot payload limit, and fails closed on authentication errors.

## 6. Key-management rules

- Public trust anchors may be embedded in boot verification code.
- Private signing keys and master encryption keys must never be embedded in EFI or NBM runtime binaries.
- Host signing/encryption helpers are build-time components only.
- TPM-backed device wrapping is tested in CI with `swtpm`; physical TPM validation remains a separate hardware test.
- Development keys and repository-stored private keys are not production key custody. Production signing requires offline or HSM-backed custody and a documented rotation process.

## 7. Validation scope

The boot workflow exercises shared crypto tests, format signing and verification, NBEN round-trip and tamper rejection, NBDE v1 OAEP key binding, vTPM provisioning, UEFI boot and recovery behavior in QEMU. These tests do not replace independent cryptographic review or physical TPM testing.
