# Nebulon OS Security Subsystem

This directory owns cryptographic implementations and shared security primitives used by multiple Nebulon subsystems. It is deliberately outside `boot/`: boot is one consumer of OS-wide security, not its owner.

## Source layout

```text
security/
└── crypto/
    ├── verification/
    │   ├── include/   Ed25519 and digest/verification interfaces
    │   └── src/       Freestanding verification implementation
    └── encryption/
        ├── include/   AES-256, GCM and HKDF interfaces
        └── src/       Freestanding encryption implementation
```

## Ownership boundaries

- `security/crypto/`: shared primitive implementations. Keep these freestanding and independent of UEFI, NBM, the kernel and host tools.
- `boot/`: boot-chain policy, trust-anchor selection, format-specific verification sequencing, TPM boot integration and boot recovery behavior.
- `security/key-management/`: legacy development key-generation/provisioning integration. This remains separate during this migration because it contains format-specific material and tooling; do not copy private keys into this source tree.
- Host signing tools remain host-only and must never be linked into EFI runtime images.

## Security rules

1. A signature proves authenticity/integrity; encryption provides confidentiality. Require both where the artifact policy specifies both.
2. Public trust anchors may be embedded. Private signing keys and encryption master keys must never be embedded in boot artifacts.
3. Do not treat a private GitHub repository as secure key custody. The currently tracked development key material requires rotation and eventual offline/HSM or TPM-backed provisioning before production.
4. Cryptographic APIs must fail closed on malformed, truncated, wrong-type, unauthenticated or unsupported inputs.
5. TPM/vTPM is a key-release and measurement backend, not a substitute for signature verification.
6. Shared primitive code must not acquire boot-specific dependencies. Consumers provide platform I/O and policy.
7. Keep tests for known-answer vectors, tampering, truncation, invalid signatures, wrong keys and cross-implementation compatibility.

## Build ownership

The existing NBM Makefile currently creates the `libnbmcrypto.a` consumer archive from these shared sources. This is an intentional transitional arrangement: the source ownership is centralized first, while the boot build contract remains stable. A later change can move archive production into this directory once every consumer's link contract is audited.

## Migration status

- [x] Shared Ed25519/SHA verification sources moved from `boot/nbm/security/`.
- [x] Format-specific key management moved from `boot/key-management/`.
- [x] Shared AES-256-GCM/HKDF sources moved from `boot/nbm/encryption/`.
- [x] NBM, Nebuloader, shared verification-tool Makefile and CI paths updated.
- [ ] Centralize archive production and public API versioning.
- [ ] Rotate development keys and remove tracked private key material from active history/custody.
- [ ] Add independent cryptographic review and physical TPM/Secure Boot validation.

This migration does not claim production certification or a completed physical-hardware security audit.
