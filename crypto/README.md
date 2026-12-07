# Nebulon OS Cryptography and Key Management

The repository has one central cryptography and key-management root: `crypto/`. All Nebulon keys—including boot-chain keys—are owned and managed under `crypto/key-management/`. There is no separate root-level `security/` directory.

## Layout

```text
crypto/
├── verification/       Shared freestanding signature and hash primitives
├── encryption/         Shared freestanding encryption primitives
│   └── host/           Host-only encryption helpers
├── security/host/      Host-only signing, PEM and file helpers
├── key-management/     ALL Nebulon keys, keygen sources and TPM provisioning
├── build/lib/          Generated libnebcrypto.a
├── Makefile
├── README.md
└── specsheet.md

boot/crypto/
├── verification/       Boot trust policy and embedded public anchors
├── encryption/         Boot NBEN decrypt integration
└── build/lib/          Generated libnebbootsec.a
```

## Ownership

- `crypto/verification/` owns reusable freestanding digest and signature primitives; it does not select artifact trust policy.
- `crypto/encryption/` owns reusable AES-256, GCM and HKDF primitives. Host-only helpers stay under `host/` and are never linked into UEFI runtime binaries.
- `crypto/security/host/` owns shared host-only signing, PEM and file helpers.
- `crypto/key-management/` is the single source of truth for every Nebulon key and key-management asset: Stage-2, NBM, NBT, NCFG, NBA, NKRN and NBDRV signing identities; NBKM encryption material; key-generation sources; and TPM provisioning utilities.
- `boot/crypto/` owns boot-specific verification policy, embedded public trust anchors and NBEN decryption integration. It contains no host tools or key-generation programs.
- `crypto/build/lib/libnebcrypto.a` contains shared freestanding primitives.
- `boot/crypto/build/lib/libnebbootsec.a` contains boot-specific integration and links the shared archive without duplicating primitives.

## Build flow

```text
crypto/Makefile
  └── crypto/build/lib/libnebcrypto.a
       └── boot/crypto/Makefile
            └── boot/crypto/build/lib/libnebbootsec.a

crypto/key-management/
  ├── signing identities + public-key material
  ├── NBKM encryption key material + keygen sources
  └── TPM device-key and rollback-counter provisioning

Format Makefiles and boot workflow consume key assets from crypto/key-management/.
```

Run `make -C crypto` to build shared primitives and `make -C boot/crypto` to build boot integration. Both Makefiles provide a `list` target.

## Key custody rules

- Public trust anchors may be embedded in boot verification code.
- Private signing keys and master encryption keys must never be embedded in EFI or NBM runtime binaries.
- Repository-held keys are development/test material only. A private GitHub repository is not a production key vault.
- Production private keys must be held offline or in an HSM-backed signing service; they must not be committed to Git, included in CI artifacts, or copied into OS images.
- Key rotation must update trust anchors, re-sign affected artifacts, update revocation/version policy and validate recovery.
- CI uses `swtpm` for protocol testing; physical TPM validation remains a separate hardware test.

## Boot encryption and signature responsibilities

Signatures establish publisher authenticity and integrity; AES-256-GCM establishes confidentiality and ciphertext integrity. The current boot package design uses NBDE device-bound wrapping with TPM RSA-3072 OAEP-SHA256 and NBEN v2 AES-256-GCM payload encryption. Boot verification selects a distinct trust anchor for each artifact type. The Stage-2 identity is separate from NBM.

See `key-management/README.md`, `key-management/BOOT-KEY-MIGRATION.md` and `key-management/PRODUCTION-KEY-OPERATIONS.md` for key layout, boot migration status and production custody procedures.
