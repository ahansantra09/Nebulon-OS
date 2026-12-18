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

## Development-key policy

The `security/<role>/keys/` directories contain committed Ed25519 private and
public key pairs for **public development and CI testing only**. This is
intentional: GitHub Actions can use the same stable test identities without
depending on the repository's daily Actions secret allowance.

These keys are public test fixtures, not secrets. Anyone can read and use them.
They must never be used for production releases, distribution, firmware trust,
customer devices, or real installations. Production signing requires separate
identities generated and held offline or in an HSM, with separately provisioned
production trust anchors.

The workflow `.github/workflows/provision-development-keys.yml` generates
fresh role-separated test identities, updates the matching embedded public
trust anchors, and commits the key pairs to `main`. The file
`DEVELOPMENT-KEYS.txt` is the explicit warning shipped alongside them.

Historical private keys from earlier commits are not reused; this workflow
creates new development identities. These test keys may be rotated at any
time, with the matching embedded trust anchors updated in the same commit.

For detailed format layout and device provisioning, see
`encryption/nbm/NBDE-v1-SPEC.md` and `PRODUCTION-KEY-OPERATIONS.md`.
