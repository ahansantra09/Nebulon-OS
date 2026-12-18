# Nebulon Configuration (NCFG) Specification


> **Implementation alignment note (2026-12-06):** This document remains the binary-format reference. Current boot flow, trust policy, key-management paths, build order and deployment status are maintained in `boot/README.md`, `boot/Boot-flow.md`, `boot/guidelines.md` and `boot/SECURITY-HARDENING-PLAN.md`. Shared cryptographic source is under `security/crypto/`; key-management source is under `security/key-management/`. Current runtime policy requires encrypted NBEN containers for Stage-2 and NBM; plaintext fallback is rejected. The convenience deploy targets currently copy plaintext outputs and are not secure deployment paths.

## Overview

Nebulon Configuration (NCFG) defines the binary `.ncfg` file format
for storing key-value configuration data. Converts from human-readable
`.ini` format to a compact binary layout.

`.ncfg` files are **signed, not encrypted**: a detached 160-byte
Ed25519 `NEB_SIG_BLOCK` trailer authenticates the signed region while
the configuration stays readable. See [Signing](#signing).

## File Format

```
+---------------------------+
| NCFG_HEADER               |  64 bytes
+---------------------------+
| NCFG_SECTION[section_cnt] |  16 bytes each
+---------------------------+
| NCFG_KEY[key_count]       |  16 bytes each
+---------------------------+
| String Blob               |  variable
|   [0 .. mutable_offset)   |    signed region (covered by NEB_SIG_BLOCK)
|   [mutable_offset ..      |    mutable region: keys flagged
|    security_offset)       |    NCFG_KEY_MUTABLE (CRC32-only)
+---------------------------+
| NCFG_SECURITY             |  256 bytes  (reserved; CRC32 lives at its
+---------------------------+              start)
| NEB_SIG_BLOCK (optional)  |  160 bytes  (appended by ncfg-sign)
+---------------------------+
```

`file_size` in the header covers everything up to (but excluding) a
`NEB_SIG_BLOCK` trailer; the file on disk may be `file_size + 160`
bytes after signing.

## NCFG_HEADER

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x4647434E` ("NCFG") |
| 0x04 | 2 | version_major | Format major (1) |
| 0x06 | 2 | version_minor | Format minor (1) |
| 0x08 | 4 | file_size | Total file size |
| 0x0C | 4 | section_count | Number of sections |
| 0x10 | 4 | key_count | Total keys across all sections |
| 0x14 | 4 | section_offset | Offset to section table |
| 0x18 | 4 | key_offset | Offset to key table |
| 0x1C | 4 | string_offset | Offset to string blob |
| 0x20 | 4 | string_size | Size of string blob |
| 0x24 | 4 | security_offset | Offset to security block |
| 0x28 | 4 | mutable_offset | Offset to mutable region (0 = entire file signed) |
| 0x2C | 4 | flags | File-level flags |
| 0x30 | 16 | reserved | Reserved |

### File Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | READONLY | File is read-only |
| 1 | ENCRYPTED | Reserved (NCFG has no encryption) |
| 2 | SIGNED | Set by ncfg-sign when the NEB_SIG_BLOCK trailer is appended |
| 3 | DEFAULT | Default configuration |

## NCFG_SECTION

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | name_offset | Section name offset into string blob |
| 0x04 | 2 | name_length | Name length in bytes |
| 0x06 | 2 | key_count | Number of keys in this section |
| 0x08 | 4 | key_start_index | Index of first key in global key table |
| 0x0C | 4 | reserved | Reserved |

## NCFG_KEY

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | key_offset | Key name offset into string blob |
| 0x04 | 2 | key_length | Key name length |
| 0x06 | 2 | value_type | Value type (see below) |
| 0x08 | 4 | value_offset | Value offset into string blob |
| 0x0C | 2 | value_length | Value length |
| 0x0E | 2 | flags | Key flags (see below) |

### Key Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0x0001 | NCFG_KEY_REQUIRED | Key must be present (reserved for validators) |
| 0x0002 | NCFG_KEY_MUTABLE | Key is runtime-writable: its strings live in the mutable region |
| 0x0004 | NCFG_KEY_ENCRYPTED | Reserved (NCFG has no encryption) |

`NCFG_KEY_MUTABLE` is the only flag the tooling sets today. `mkncfg
--mutable <section>.<key>` flags a key; the writer then emits that
key's strings at the tail of the string blob (the mutable region),
and `NcfgSetFailCount` refuses to patch any key that does not carry
the flag.

The in-memory `NCFG_ENTRY.flags` mirrors this field across
write -> open round trips; `ncfg_set_value` assigns `0` when it
creates a brand-new key slot.

### Value Types

| Value | Name | Description |
|-------|------|-------------|
| 0 | STRING | Null-terminated string |
| 1 | INTEGER | Integer value |
| 2 | BOOLEAN | Boolean (true/false) |
| 3 | FLOAT | Floating-point |
| 4 | HEX | Hexadecimal value |
| 5 | PATH | Filesystem path |

## String Blob

All strings stored contiguously. Sections and keys reference strings
by `(offset, length)` pairs. Every string is written
NUL-terminated in the blob (the length excludes the terminator), so a
`const char *` handed out by the loader reads as a plain C string
even though offsets are range-checked against `string_size`.

Blob order (written by the two-pass writer):

1. section names,
2. strings of immutable keys,
3. at the tail - strings of keys flagged `NCFG_KEY_MUTABLE`.

Everything from `mutable_offset` up to `security_offset` is the
**mutable region**. The boot loader rewrites mutable values in place
(e.g. increments `Boot.fail` after a failed boot attempt) and
recomputes the CRC32; the region is deliberately outside the signed
region, so such patches never break the signature. Files without
mutable keys have `mutable_offset == 0` and are signed from the
start of the file to the security block.

Maximum string length: 1024 bytes.

## NCFG_SECURITY

Total size: 256 bytes. Reserved for in-file signature fields (never
populated - the external `NEB_SIG_BLOCK` trailer is authoritative);
its first 4 bytes hold the file CRC32.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | checksum | CRC32 over `[0 .. security_offset)` |
| 0x04 | 4 | signature_algorithm | Reserved (3=Ed25519) |
| 0x08 | 64 | signature | Reserved |
| 0x48 | 8 | key_id | Reserved |
| 0x50 | 2 | security_version | Anti-rollback version |
| 0x52 | 174 | reserved | Reserved |

The CRC32 is an integrity check only; it authenticates nothing.
`ncfg-sign` refreshes it (over `[0 .. security_offset)`, which
includes `NCFG_FLAG_SIGNED`) immediately before hashing the signed
region.

## Signing

`.ncfg` files are signed with the one Ed25519 key pair that belongs
to the NCFG format:

```
security/key-management/security/ncfg/keys/signing.priv.pem   (0600)
security/key-management/security/ncfg/keys/signing.pub.pem
```

The matching raw public key is embedded in the bootloader as
`NCFG_TRUSTED_PUBKEY` (`security/crypto/verification/src/neb_verify.c`),
accessed through `neb_verify_ncfg_trusted_pubkey()` - distinct from
the `.nbm` and `.nbt` anchors, so a signature for one format is
never accepted for another.

### NEB_SIG_BLOCK (160 bytes, appended at EOF)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | 3 = Ed25519 |
| 0x04 | 2 | key_version | Key version (1) |
| 0x06 | 2 | security_version | Security version (1) |
| 0x08 | 8 | key_id | First 8 bytes of SHA-256(raw public key) |
| 0x10 | 8 | timestamp | Signing time (UTC) |
| 0x18 | 8 | expiration | 0 = never expires |
| 0x20 | 32 | data_hash | SHA-256 of the signed region |
| 0x40 | 64 | signature | Ed25519 over (metadata hash ‖ data hash) |
| 0x80 | 2 | flags | Block flags |
| 0x82 | 30 | reserved | Reserved |
| 0x9C | 4 | commit_marker | `0x4E454253` ("NEBS") |

### Signed region

```
signed_len = mutable_offset ? mutable_offset : security_offset
```

Both `ncfg-sign` and `neb_verify_ncfg()` derive the region from the
header fields (string 0x1C, security 0x24, mutable 0x28) - the
region length is never stored in the block itself.

### Boot-time verification (fail-closed)

`nebuloader` runs `neb_verify_ncfg()` while loading a boot entry:

- structurally sound but unsigned / tampered / foreign-key config ->
  `EFI_SECURITY_VIOLATION`, the boot stops (BOOT0017/BOOT0018 in the
  log);
- a missing or unparseable configuration stays soft
  (`EFI_SUCCESS`) so firmware paths without a config still boot.

`NcfgSetFailCount` increments `Boot.fail` in place - only inside the
mutable region, only on `NCFG_KEY_MUTABLE` keys, never changing
`value_length` (the key table is signed). The patch plus a CRC
refresh leaves the signature valid.

### Re-signing rules

- editing a signed file with `ncfg-edit` rewrites it without the
  trailer (the save prints a reminder) -> run `ncfg-sign` again;
- `ncfg-sign` is idempotent: an existing valid trailer is replaced
  silently (`re-sign: replacing`);
- a trailer whose `data_hash` no longer matches the file is refused
  with `modified after signing` - fix the edit, don't bypass it;
- a fresh `mkncfg` output is always unsigned (`NCFG_FLAG_SIGNED`
  cleared).

## In-Memory Representation

Used by the library for manipulation. NOT the on-disk format.

```c
typedef struct {
    char    *key;           // Key name (dynamically allocated)
    char    *value;         // Value (dynamically allocated)
    uint16_t value_type;    // Value type
    uint16_t key_length;    // Key length
    uint16_t value_length;  // Value length
} NCFG_ENTRY;

typedef struct {
    char       *name;           // Section name (dynamically allocated)
    uint16_t    name_length;    // Section name length
    uint32_t    entry_count;    // Number of entries
    uint32_t    key_start_index;// First key index in global table
    NCFG_ENTRY *entries;        // Entries array (dynamically allocated)
} NCFG_SECTION_DATA;

typedef struct {
    NCFG_HEADER     header;
    NCFG_SECTION_DATA sections[64];
    uint32_t         section_count;
    uint32_t         key_count;
} NCFG_TABLE;
```

## Constraints

- Maximum sections: 64
- Maximum keys per section: 128
- Maximum string length: 1024 bytes

## API

### Lifecycle

```c
NCFG_ERROR_CODE ncfg_create(NCFG_HANDLE **handle);
NCFG_ERROR_CODE ncfg_open(NCFG_HANDLE **handle, void *buffer, size_t size);
NCFG_ERROR_CODE ncfg_close(NCFG_HANDLE *handle);
```

### Parsing and Validation

```c
NCFG_ERROR_CODE ncfg_parse(NCFG_HANDLE *handle);
NCFG_ERROR_CODE ncfg_validate(NCFG_HANDLE *handle);
```

### Section Operations

```c
NCFG_ERROR_CODE ncfg_add_section(NCFG_HANDLE *handle, const char *name);
NCFG_ERROR_CODE ncfg_remove_section(NCFG_HANDLE *handle, uint32_t index);
NCFG_ERROR_CODE ncfg_get_section(NCFG_HANDLE *handle, uint32_t index, const NCFG_SECTION_DATA **section);
NCFG_ERROR_CODE ncfg_find_section(NCFG_HANDLE *handle, const char *name, uint32_t *index);
```

### Key-Value Operations

```c
NCFG_ERROR_CODE ncfg_set_value(NCFG_HANDLE *handle, const char *section, const char *key, const char *value);
NCFG_ERROR_CODE ncfg_get_value(NCFG_HANDLE *handle, const char *section, const char *key, const char **value);
NCFG_ERROR_CODE ncfg_remove_key(NCFG_HANDLE *handle, const char *section, const char *key);
NCFG_ERROR_CODE ncfg_find_key(NCFG_HANDLE *handle, const char *section, const char *key, uint32_t *section_index, uint32_t *key_index);
```

### Typed Value Getters

```c
NCFG_ERROR_CODE ncfg_get_int(NCFG_HANDLE *handle, const char *section, const char *key, int64_t *result);
NCFG_ERROR_CODE ncfg_get_bool(NCFG_HANDLE *handle, const char *section, const char *key, int *result);
NCFG_ERROR_CODE ncfg_get_float(NCFG_HANDLE *handle, const char *section, const char *key, double *result);
NCFG_ERROR_CODE ncfg_get_hex(NCFG_HANDLE *handle, const char *section, const char *key, uint64_t *result);
NCFG_ERROR_CODE ncfg_get_path(NCFG_HANDLE *handle, const char *section, const char *key, char *result, size_t result_size);
```

### Serialization

```c
uint32_t       ncfg_calculate_size(NCFG_HANDLE *handle);
NCFG_ERROR_CODE ncfg_write(NCFG_HANDLE *handle, void *buffer, size_t buffer_size, size_t *bytes_written);
```

### INI Conversion

```c
NCFG_ERROR_CODE ncfg_from_ini(NCFG_HANDLE **handle, const char *ini_content, size_t ini_length);
NCFG_ERROR_CODE ncfg_to_ini(NCFG_HANDLE *handle, char *buffer, size_t buffer_size, size_t *bytes_written);
```

### Utility

```c
const char *ncfg_error_string(NCFG_ERROR_CODE code);
NCFG_ERROR_CODE ncfg_get_value_type(const char *value, uint16_t *type);
```

## Error Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NCFG_SUCCESS | Success |
| 1 | NCFG_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NCFG_ERROR_OUT_OF_MEMORY | Memory allocation failed |
| 3 | NCFG_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 4 | NCFG_ERROR_FILE_NOT_FOUND | File not found |
| 5 | NCFG_ERROR_FILE_READ_FAILED | File read failed |
| 6 | NCFG_ERROR_FILE_WRITE_FAILED | File write failed |
| 7 | NCFG_ERROR_INVALID_MAGIC | Invalid NCFG magic |
| 8 | NCFG_ERROR_INVALID_VERSION | Unsupported version |
| 9 | NCFG_ERROR_INVALID_CHECKSUM | Checksum mismatch |
| 10 | NCFG_ERROR_TABLE_FULL | Table full |
| 11 | NCFG_ERROR_NOT_FOUND | Not found |
| 12 | NCFG_ERROR_ALREADY_EXISTS | Already exists |
| 13 | NCFG_ERROR_INVALID_FORMAT | Invalid format |
| 14 | NCFG_ERROR_SECTION_FULL | Section full |
| 15 | NCFG_ERROR_KEY_TOO_LONG | Key name too long |
| 16 | NCFG_ERROR_VALUE_TOO_LONG | Value too long |
| 17 | NCFG_ERROR_STRING_TABLE_FULL | String table full |
| 18 | NCFG_ERROR_READ_ONLY | Configuration is read-only |
| 19 | NCFG_ERROR_INVALID_KEY | Invalid key |
| 20 | NCFG_ERROR_INVALID_VALUE | Invalid value |

## Tools

Every tool lives in `boot/ncfg/tools/<tool>/{include,src}` (private
headers + sources), shares `tools/common/include/toolver.h` for its
version string, and is installed into the repository root `tools/`:

| Tool | Purpose |
|------|---------|
| `mkncfg` | Build a `.ncfg` from `.ini`. `--mutable <section>.<key>` flags runtime-writable keys; `--info` inspects an existing file. Output is always unsigned. |
| `ncfg-edit` | Edit a `.ncfg` (`list`, `get`, `set`, `add-section`, `remove-section`, `remove-key`, `export`, `info`, `save`) interactively or as argv commands. Saving drops any `NEB_SIG_BLOCK` and says so - re-sign afterwards. |
| `ncfg-view` | Inspect a `.ncfg`: default view (layout + signature status), `--raw`, `--strings`, `--crc`, `--json`. |
| `ncfg-sign` | Append the `NEB_SIG_BLOCK` (Ed25519). `-in <file> -key <priv.pem>`, `-keygen <basename>` generates the format's key pair. Refuses non-`.ncfg` input, structurally broken files and files whose trailer hash no longer matches. |
| `ncfg-verify` | Check a signature. By default it runs `neb_verify_ncfg()` - the very routine nebuloader runs - so `PASS` means the boot will accept the file. `-key <pub.pem>` verifies against an explicit key instead. Exit 0 = pass, 1 = fail, 2 = usage/I-O error. |

`ncfg-sign` and `ncfg-verify` also accept `-keygen`/`-key` with keys
from `security/key-management/security/ncfg/keys/`; the key generation
code itself lives in `security/key-management/security/ncfg/tools/`.

## Build

```bash
make          # libncfg.a + all five host tools (host-only: the
              # loader compiles ncfg_loader.c itself, so there is
              # no EFI flavour of libncfg.a)
make test     # build + run boot/ncfg/tests/test_ncfg.c against the
              # real tool binaries in build/bin
make install  # copy the tools into <root>/tools
make config   # build/boot.ini -> build/boot.ncfg (Boot.fail mutable)
make sign     # append the NEB_SIG_BLOCK to build/boot.ncfg
make verify   # structure + CRC + signature of build/boot.ncfg
make deploy   # generate, sign, verify, copy to the EFI partition
make clean    # Clean build artifacts
make rebuild  # Full rebuild
```

`sign` depends on `all`, so the signer - and, through `verify`, the
verifier that links `libnbmcrypto.a` - is rebuilt whenever the
boot-chain verifier or the keys change.

## Tests

`boot/ncfg/tests/test_ncfg.c` is the single master suite (root
`tests/test_ncfg` holds the binary only). Part A exercises the
library in-process - format constants, CRC32 known-answer, lifecycle,
round trips, mutable-region layout, anchors, sign/verify and its
rejection cases; Part B runs the five real tool binaries as child
processes with positive and negative cases for each.
