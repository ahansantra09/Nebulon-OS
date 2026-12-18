# NBDE v1 — shared device-bound encryption envelope

NBDE is an encryption/container mechanism, not a boot subsystem and not an artifact file type. It is identified by its binary magic, never by a filename suffix.

- Freestanding header encoding and validation: `include/nbde.h`, `src/nbde.c`.
- Included in the existing `crypto/build/lib/libnebcrypto.a`.
- Host-only RSA-3072 OAEP-SHA256 key wrapping and atomic file packaging: `host/include/encryption/nbde_host.h`, `host/src/encryption/nbde_host.c`.
- No standalone NBDE executable.

The format tools call the shared host builder with a fixed expected artifact type. `nbm package` accepts NBM NBEN payloads only. `nebuloader package` accepts EFI NBEN payloads only. Both preserve the native artifact extension: `.nbm` remains `.nbm`, and `.efi` remains `.efi`. Cross-format inputs are rejected.

## Container layout

| Offset | Size | Field |
|---:|---:|---|
| 0 | 64 | NBDE v1 header |
| 64 | 384 | RSA-3072 OAEP-SHA256 wrapped NBKM v1 keyfile |
| 448 | variable | NBEN v2 authenticated ciphertext payload |

Header fields are little-endian: version 1, algorithm 1, artifact type (1=NBM, 2=EFI), header size 64, wrapped-key size 384, and 64-bit payload size. Device ID is the first 16 bytes of SHA-256 over DER SubjectPublicKeyInfo.

The core header validator checks magic, version, algorithm, expected artifact type, reserved bytes, wrapped-key size, and exact total container length. The host builder validates NBKM v1 and NBEN v2 before wrapping the complete 114-byte NBKM keyfile. The resulting NBDE bytes are written to the original artifact path/name; the loader detects NBDE from the header. Do not append `.nbde`, `.nben`, `.enc` or `.dec` to deployed artifact names.

## Ownership boundary

The archive contains format-level, freestanding code only. OpenSSL, RSA key parsing, file I/O, temporary-file creation and atomic rename remain in host-only code. No host dependency is linked into UEFI runtime images.
