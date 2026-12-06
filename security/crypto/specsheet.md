# Shared Cryptography Library Specification

## Identity
- Library: `libnebcrypto.a`
- Owner: `security/crypto/`
- Build entry: `make -C security/crypto`
- Language: C17
- Class: freestanding boot-chain cryptography

## Contents
- Ed25519 verification
- SHA-256 and SHA-512
- Nebulon boot signature verification
- AES-256
- Galois/Counter Mode (GCM)
- HKDF
- Nebulon boot encryption helpers

## Consumers
NBM, NBT, NCFG, NBA and Nebuloader link the same archive when they need boot-chain cryptographic symbols. Format-specific runtime libraries remain separate and do not own crypto primitives.

## Output
`security/crypto/build/lib/libnebcrypto.a`

## Security boundary
Host-side signing and key-generation implementations remain outside this archive. Private signing keys are never included in the archive or boot image. This archive contains boot-time verification and encryption primitives only.

## Maintenance
The crypto Makefile owns the source list, compile flags, archive creation, and clean/list targets. No format Makefile may build or store a duplicate copy of the shared crypto archive.
