# Boot Security Library

## Ownership
This directory contains boot-runtime security integration only. It contains no standalone tools, host utilities, key-generation programs, or host OpenSSL code.

## Output
- `build/lib/libnebbootsec.a`

## Sources
- `verification/src/neb_verify.c`: Nebulon boot-format signature policy and trusted-key verification.
- `encryption/src/neb_enc_boot.c`: boot-time NBEN validation and authenticated decryption integration.

## Dependency
The archive uses generic primitives from `crypto/` and is linked alongside `libnebcrypto.a`. It does not embed a second copy of those primitives.

## Build
Run `make -C boot/crypto`; use `make -C boot/crypto list` to inspect its source and output list.
