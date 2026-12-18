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

The development private PEM files have been removed from the current main
working tree. Their historical Git objects and any prior clones remain
recoverable, so treat every former development identity as compromised.
The checked-in Ed25519 anchors are disabled zero placeholders, so an ordinary
build fails closed instead of trusting the exposed historical identities. QEMU
CI generates fresh role-separated Ed25519 keys in the runner's private
 temporary directory and rewrites only that disposable build's embedded trust
anchors. Those keys are discarded after the run and are not consumer
release credentials. This is test-key rotation, not a production key ceremony.

Production releases still require persistent public trust anchors backed by
offline/HSM-held private keys, a signed trust transition, re-signing, and a
revocation/recovery rollout. Never restore the removed private PEM files.

For detailed format layout and device provisioning, see
`encryption/nbm/NBDE-v1-SPEC.md` and `PRODUCTION-KEY-OPERATIONS.md`.
