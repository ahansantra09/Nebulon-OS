# Shared Cryptography Library Specification

## Identity
- Library: \`libnebcrypto.a\`
- Owner: \`security/crypto/\`
- Build: \`make -C security/crypto\`
- Tests: \`make -C security/crypto test\`
- Language: C17, freestanding boot primitives

## Contents
Ed25519 verification; SHA-256/SHA-512; Nebulon signature verification; AES-256; AES-256-GCM authenticated decryption; HKDF-SHA256; NBEN v2 boot decryption.

## Consumers and output
NBM, NBT, NCFG, NBA and Nebuloader link the shared archive when required.
Output: \`security/crypto/build/lib/libnebcrypto.a\`.

## Boot encryption boundary
- Host encryption and packaging are outside this archive.
- Boot-side GCM is decrypt-only.
- GCM uses a stack-owned context; it does not call malloc/free.
- The complete ciphertext is authenticated before plaintext is written.
- Authentication failure clears the output range and fails closed.
- The complete 64-byte NBEN v2 header is GCM additional authenticated data.
- GCM and NBEN enforce the 64 MiB boot payload limit.

## Active key flow
Current boot packages use NBDE v1 around NBEN v2. A per-artifact NBKM v1 key file is wrapped using RSA-3072 OAEP-SHA256 to the device TPM public key. The private wrapping key remains in the TPM at handle \`0x81010002\`; its public-key ID is checked against PCR-7-protected NV index \`0x01800007\`. The former shared-key/NV-index \`0x01800001\` route is legacy and is not used by the current NBDE boot path.

## Validation
\`make -C security/crypto test\` runs an independent NIST SP 800-38D AES-256-GCM known-answer test and negative tests for altered ciphertext, tag and AAD. The boot workflow executes this target before building boot consumers.

## Security boundary
Host-side signing and key generation remain outside this archive. Private signing keys are never included in the archive or boot image. The archive contains boot-time verification and decryption primitives only.

## Maintenance
The crypto Makefile owns sources, compile flags, archive creation, tests and clean/list targets. Format Makefiles must not create duplicate crypto archives.
