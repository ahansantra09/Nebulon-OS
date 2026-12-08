# Nebulon key-management architecture

## Ownership

All key lifecycle policy and operator-facing key generation is owned by
`crypto/key-management/`. Reusable algorithms remain owned by
`crypto/verification/` and `crypto/encryption/`. No format directory owns
a private implementation of Ed25519, RSA-OAEP, AES-GCM, HKDF, SHA-256,
random generation, PEM serialization, or TPM provisioning.

The canonical operator executable is `crypto/key-management/build/bin/nebkey`.
Build and test it with:

```sh
make -C crypto/key-management
make -C crypto/key-management test
```

## Key classes (not one key per extension)

| Class | Scope | Generation / custody |
|---|---|---|
| Publisher signing identity | One per trust role (NBM, NBT, NCFG, NBA, Stage-2, etc.) | Universal Ed25519 generator; private half held by release signer |
| Device wrapping identity | One per installed device | RSA-3072 pair generated inside that device's TPM 2.0; private half is non-exportable |
| Artifact data-encryption key | One per encrypted artifact | Universal NBKM generator; fresh 256-bit key and salt for every artifact |
| NVTX integrity key | One per installation/log identity | Device-bound secret; must be unwrapped only by the matching TPM |

A trust role is deliberately not the same thing as a key-generator implementation.
Separate publisher keys prevent an NBM signer from acquiring NBT or Stage-2
authority. They are selected by role policy, not by duplicated code.

## Canonical commands

```sh
nebkey signing generate nbm release/nbm-signing
nebkey signing generate nbt release/nbt-signing
nebkey signing generate stage2 release/stage2-signing
nebkey encryption nbkm-generate staging/artifact-001.nbkm
```

The `-keygen` switches retained by legacy format sign commands are compatibility
front ends only. They call the same shared PEM writer; new workflows should use
`nebkey`.

## NBDE device identity — no pre-existing host key pair

The target TPM creates its RSA-3072 wrapping identity during device provisioning.
The public key is exported as `device-wrapping-public.pem`; the private key
never leaves the TPM. A packaging host needs only that public key. It generates
a fresh NBKM key file per artifact and wraps that 114-byte key-material object
to the target's public key using RSA-OAEP-SHA256. The target TPM unwraps it.
QEMU CI uses `swtpm` to exercise exactly this lifecycle; a physical TPM is not
required for the agreed validation target.

Two independent swtpm instances must produce different public keys and device
IDs. A package wrapped for one must fail on the other.

## Filename invariant

Encryption changes bytes, never the artifact's native name or extension.
The final encrypted NBM remains `.nbm`; EFI Stage-2 remains `.efi`.
NBEN/NBDE are binary formats identified by magic, not appended filename
suffixes. Plain NBKM key material is transient packaging input and must not
be placed in a production image or public artifact.

## Security boundary

Development keys already present in Git history are compromised for production
purposes. Deleting them from the current tree cannot erase historical copies.
Before production, rotate them through an offline/HSM-backed ceremony, update
public trust anchors, re-sign artifacts, and revoke old identities. CI keys are
test/development identities only.
