# Shared Utility Library Specification

## Identity
- Library: `libutil.a`
- Owner: `libraries/util/`
- Language: C17
- Class: freestanding-compatible shared utility primitives

## Contents
The library provides the existing Nebulon utility API: CRC32, byte memory operations, string primitives, and byte-order conversion helpers.

## Build
Run `make -C libraries/util`.
- Output: `libraries/util/build/lib/libutil.a`
- `make -C libraries/util list` lists source and output paths.
- `make -C libraries/util test` performs the library build check.

## Linking
Consumers include `libraries/util/include/nebulon_util.h` and link `libutil.a` only when they call its exported symbols. It is intentionally not coupled to any file-format library or crypto implementation.

## Constraints
- C17 only.
- No dependency on host OpenSSL or other format libraries.
- Crypto primitives remain owned by `security/crypto/`.
