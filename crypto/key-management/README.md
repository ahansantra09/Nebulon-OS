# Nebulon OS — Central Key Management

Canonical key-management architecture: [ARCHITECTURE.md](ARCHITECTURE.md).

All key lifecycle policy and operator-facing generation belongs here. Shared
cryptographic primitives live in `crypto/verification/` and
`crypto/encryption/`; format-specific signing trust domains remain separate,
but their key-generation implementation is universal.

## Directory ownership

- `security/<role>/keys/`: role-specific publisher identities and public trust material.
- `security/common/tools/pem.c`: one shared Ed25519 PEM pair writer.
- `encryption/nbm/`: current NBDE/TPM provisioning compatibility location.
- `tools/nebkey.c`: canonical universal key-management command.
- `build/bin/nebkey`: generated host executable; never checked in.

## Commands

```sh
make -C crypto/key-management
make -C crypto/key-management test
crypto/key-management/build/bin/nebkey signing generate nbm release/nbm
crypto/key-management/build/bin/nebkey encryption nbkm-generate staging/artifact.nbkm
```

## Key model

- Separate publisher signing identities by trust role, not by separate generator implementations.
- One RSA-3072 device-wrapping identity per installation, generated inside its TPM.
- One fresh NBKM AES-256 key and salt per artifact.
- NVTX gets a separate device-bound integrity secret; it must not reuse an artifact encryption key.
- Public device wrapping keys are exportable; private wrapping keys remain inside the TPM.

The target device does not need a pre-existing key pair on the packaging PC.
The target TPM creates the pair; the packager receives only the exported public
key. QEMU `swtpm` provides the same device-unique lifecycle for CI.

## Development-key warning

The repository contains historical development private-key material. Treat
those identities as compromised for production. A private GitHub repository
does not make checked-in private keys safe, and deleting a current file does
not remove it from Git history. Production requires replacement identities,
public-anchor updates, re-signing, and revocation through an offline/HSM-backed
release process.

For detailed format layout and device provisioning, see
`encryption/nbm/NBDE-v1-SPEC.md` and `PRODUCTION-KEY-OPERATIONS.md`.
