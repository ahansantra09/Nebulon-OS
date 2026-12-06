# Nebulon Boot Table (NBT) Specification


> **Implementation alignment note (2026-12-06):** This document remains the binary-format reference. Current boot flow, trust policy, key-management paths, build order and deployment status are maintained in `boot/README.md`, `boot/Boot-flow.md`, `boot/guidelines.md` and `boot/SECURITY-HARDENING-PLAN.md`. Shared cryptographic source is under `security/crypto/`; key-management source is under `security/key-management/`. Current runtime policy requires encrypted NBEN containers for Stage-2 and NBM; plaintext fallback is rejected. The convenience deploy targets currently copy plaintext outputs and are not secure deployment paths.

## Overview

The Nebulon Boot Table (NBT) defines the binary `.nbt` file format
for storing boot entry metadata. It maps GUIDs to display names,
NBM module paths, and boot priorities. `.nbt` files are signed with
Ed25519: `nbt-sign` appends a 160-byte `NEB_SIG_BLOCK` and
nebuloader refuses to parse a table that does not verify against the
embedded `NBT_TRUSTED_PUBKEY` (see **Signing** below).

## File Format

```
+---------------------------+
| NBT_HEADER                |  72 bytes
+---------------------------+
| NBT_METADATA              |  256 bytes
+---------------------------+
| NBT_ENTRY[entry_count]    |  352 bytes each
+---------------------------+
| String Table              |  variable
+---------------------------+
| NBT_SECURITY              |  512 bytes
+---------------------------+
| NEB_SIG_BLOCK (optional)  |  160 bytes   <- appended by nbt-sign
+---------------------------+
```

The trailing `NEB_SIG_BLOCK` sits outside the table: `table_size`
and the CRC-32 cover only the bytes up to and including
NBT_SECURITY, so the parser/validator accept signed and unsigned
files identically. Signature verification is a separate,
fail-closed step.

## NBT_HEADER

Total size: 72 bytes.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x5454424E` ("NBTT") |
| 0x04 | 2 | version_major | Format major (2) |
| 0x06 | 2 | version_minor | Format minor (1) |
| 0x08 | 4 | header_size | Size of this header (72) |
| 0x0C | 4 | entry_count | Number of boot entries |
| 0x10 | 8 | table_size | Total serialized file size |
| 0x18 | 8 | flags | File-level flags |
| 0x20 | 16 | file_uuid | File unique identifier |
| 0x30 | 8 | string_table_offset | Offset to string table |
| 0x38 | 4 | string_table_size | Size of string table |
| 0x3C | 8 | reserved | Reserved |

### Header Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | SIGNED | File has valid signature |
| 1 | ENCRYPTED | File is encrypted |
| 2 | RECOVERY | Recovery-mode table |
| 3 | ENTERPRISE | Enterprise feature set |

## NBT_METADATA

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 8 | creation_time | Creation timestamp |
| 0x08 | 8 | modification_time | Last modification timestamp |
| 0x10 | 4 | creator_id | Creator identifier |
| 0x14 | 2 | nbm_version_major | Minimum NBM version major |
| 0x16 | 2 | nbm_version_minor | Minimum NBM version minor |
| 0x18 | 8 | required_features | Required feature flags |
| 0x20 | 224 | reserved | Reserved |

## NBT_ENTRY

Each entry is 352 bytes.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 16 | id | Entry GUID (NBT_GUID) |
| 0x10 | 4 | flags | Entry flags |
| 0x14 | 4 | priority | Boot priority (-1=recovery, 0=normal, 1=default) |
| 0x18 | 4 | name_offset | Offset into string table |
| 0x1C | 4 | name_length | Name length in bytes |
| 0x20 | 4 | path_offset | NBM path offset into string table |
| 0x24 | 4 | path_length | NBM path length in bytes |
| 0x28 | 312 | reserved | Reserved extension area |

### Entry Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | ACTIVE | Entry is active |
| 1 | DEFAULT | Default boot target |
| 2 | RECOVERY | Recovery entry |

## String Table

Variable-size block storing all null-terminated strings referenced
by entries (display names, NBM paths). Strings are referenced by
`(offset, length)` pairs within entries.

| Field | Description |
|-------|-------------|
| data | Contiguous string data |
| size | Current used bytes |
| capacity | Allocated capacity |

Maximum string size: 4096 bytes.

## NBT_SECURITY

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | checksum | CRC32 over header+metadata+entries+strings |
| 0x04 | 256 | signature | Reserved (not produced or verified) |
| 0x104 | 252 | reserved | Reserved |

## Signing

Field integrity is provided by the external 160-byte `NEB_SIG_BLOCK`
trailer — the same mechanism and layout as `.nbm` (see
`boot/nbm/spec.md` §2.2 and `security/crypto/verification/include/neb_verify.h`):

- **`nbt-sign`** validates the file as a real NBT image (magic +
  `nbt_open`/`nbt_parse`/`nbt_validate` through libnbt.a), signs the
  whole file with Ed25519 (`data_hash` = SHA-256 of the file) and
  appends the block. Re-signing replaces an existing valid block; a
  block whose hash no longer matches its payload (file edited after
  signing) is refused instead of silently re-signed.
- **Key:** one Ed25519 pair per file format. `.nbt` files are signed
  with `security/key-management/security/nbt/keys/signing.priv.pem`,
  never the `.nbm` pair. `nbt-sign -keygen <basename>` generates a
  fresh pair; the bootloader only honours its embedded anchor.
- **Boot verification:** nebuloader's `NbtOpenFromFile` calls
  `neb_verify_nbt()` (libnbmcrypto.a) after reading the file and
  before parsing; unsigned, tampered or foreign-key-signed tables
  are refused with `EFI_SECURITY_VIOLATION`. The anchor
  `NBT_TRUSTED_PUBKEY` lives in
  `security/crypto/verification/src/neb_verify.c` next to the `.nbm` anchor.
- **`nbt-verify`** runs the same check on a host machine by default
  (its PASS means the loader will accept the table), or an explicit
  public key with `-key`.
- **`mknbt` edits drop signatures:** any `create`/`add`/`remove`/
  `update` rewrites the table without a trailer — re-sign with
  `nbt-sign` (or use `make -C boot/nbt sign` / `deploy`, which do
  it automatically) before booting.
- The in-file `NBT_SECURITY.signature` field stays reserved; signing
  lives entirely in the external trailer.

## Constraints

- Maximum entries: 64
- Maximum string size: 4096 bytes
- Maximum file strings total: 4096 bytes

## API

### Lifecycle

```c
NBT_ERROR_CODE nbt_open(NBT_HANDLE *handle, void *buffer, size_t size);
NBT_ERROR_CODE nbt_open_rw(NBT_HANDLE *handle, void *buffer, size_t size);
```

### Parsing and Validation

```c
NBT_ERROR_CODE nbt_parse(NBT_HANDLE *handle);
NBT_ERROR_CODE nbt_validate(NBT_HANDLE *handle);
```

### Entry Operations

```c
NBT_ERROR_CODE nbt_get_entry(NBT_HANDLE *handle, uint32_t index, NBT_ENTRY *entry);
NBT_ERROR_CODE nbt_add_entry(NBT_HANDLE *handle, NBT_ENTRY *entry);
NBT_ERROR_CODE nbt_remove_entry(NBT_HANDLE *handle, uint32_t index);
NBT_ERROR_CODE nbt_update_entry(NBT_HANDLE *handle, uint32_t index, const NBT_ENTRY *entry);
```

### Serialization

```c
size_t         nbt_calculate_size(uint32_t entries);
NBT_ERROR_CODE nbt_write(NBT_HANDLE *handle, void *buffer, size_t size);
```

### String Table

```c
NBT_ERROR_CODE string_table_init(STRING_TABLE *table, char *buffer, uint32_t capacity);
void           string_table_free(STRING_TABLE *table);
NBT_ERROR_CODE string_table_add(STRING_TABLE *table, const char *string, uint32_t *offset, uint32_t *length);
NBT_ERROR_CODE string_table_get(STRING_TABLE *table, uint32_t offset, uint32_t length, const char **string);
uint32_t       string_table_size(STRING_TABLE *table);
NBT_ERROR_CODE string_table_write(STRING_TABLE *table, void *buffer, uint32_t size);
NBT_ERROR_CODE string_table_load(STRING_TABLE *table, const void *buffer, uint32_t size);
```

## Error Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NBT_SUCCESS | Success |
| 1 | NBT_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBT_ERROR_MEMORY_FAILURE | Memory allocation failed |
| 3 | NBT_ERROR_INVALID_MAGIC | Invalid NBT magic |
| 4 | NBT_ERROR_UNSUPPORTED_VERSION | Unsupported format version |
| 5 | NBT_ERROR_INVALID_HEADER | Invalid header structure |
| 6 | NBT_ERROR_INVALID_ENTRY_TABLE | Entry table invalid |
| 7 | NBT_ERROR_ENTRY_NOT_FOUND | Entry not found |
| 8 | NBT_ERROR_INVALID_ENTRY | Invalid entry |
| 9 | NBT_ERROR_INVALID_PATH | Invalid filesystem path |
| 10 | NBT_ERROR_SIGNATURE_FAILURE | Signature verification failed |
| 11 | NBT_ERROR_SECURITY_POLICY | Security policy rejected |
| 12 | NBT_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 13 | NBT_ERROR_UNSUPPORTED | Feature not implemented |
| 14 | NBT_ERROR_CORRUPTED | Data corruption detected |
| 15 | NBT_ERROR_INTERNAL | Internal error |
| 16 | NBT_ERROR_INDEX_OUT_OF_RANGE | Index out of range |
| 17 | NBT_ERROR_READ_ONLY | Table is read-only |
| 18 | NBT_ERROR_ALREADY_EXISTS | Entry already exists |
| 19 | NBT_ERROR_INVALID_PRIORITY | Invalid priority value |

## Tools

Every tool is a multi-file folder under `boot/nbt/tools/` with its
private headers in `include/` and sources in `src/` (mirrors the
`.nbm` tool tree). All are built by `make -C boot/nbt` into
`boot/nbt/build/bin/`.

### mknbt — `tools/mknbt/{include/mknbt.h,src/cli.c,src/mknbt.c}`

Creates and edits `.nbt` boot tables through libnbt.a — the same
parser/validator the loader uses:

```bash
mknbt create <file.nbt>
mknbt add <file.nbt> --name <name> --nbm <path> --priority <n> [--default] [--active] [--recovery]
mknbt update <file.nbt> --index <n> [--name <name>] [--nbm <path>] [--priority <n>] [--flags] [--id <disknum> --disk <img>]
mknbt remove <file.nbt> --index <n>
mknbt list <file.nbt>
```

Reading a signed file works unchanged (the trailer lives outside
the table); writing one drops the stale trailer.

### nbt-sign — `tools/nbt-sign/{include/{cli.h,sign.h},src/{cli.c,sign.c,nbt_sign.c}}`

```bash
nbt-sign -in <file.nbt> -key <signing.priv.pem> [-out <file>] [-keyver n] [-secver n] [-v]
nbt-sign -keygen <basename>
```

Signs a `.nbt` (Ed25519, appends the 160-byte `NEB_SIG_BLOCK`).
Accepts `.nbt` files only — `.nbm`, NCFG and EFI images are
rejected by design; the keygen objects come from
`security/key-management/security/nbt/tools/` (+ the shared PEM writer
in `security/common/tools/`).

### nbt-verify — `tools/nbt-verify/{include/{cli.h,verify.h},src/{cli.c,verify.c,nbt_verify.c}}`

```bash
nbt-verify <file.nbt> [-key <signing.pub.pem>] [-v]
```

Default check is the bootloader's own `neb_verify_nbt()` (it links
libnbmcrypto.a), so PASS here means nebuloader.efi will accept the
table. `-key` verifies against an explicit public key instead.
NBT has no internal in-file seal, so there is no `-internal` mode.

## Tests

One master suite, `boot/nbt/tests/test_nbt.c` (its compiled binary
lands in `tests/test_nbt`, alongside the other modules' binaries),
compiled and run by
`make -C boot/nbt test`. Part A runs in-process against the
libraries: format constants pinned to this spec, the freestanding
memory primitives, a CRC-32 known-answer, parse/validate
accept-and-reject cases, a full write → open → parse → validate →
get_entry round-trip, and signing (repo key == `NBT_TRUSTED_PUBKEY`,
tamper/unsigned/foreign-key rejection, per-format anchor separation,
and a signed file running the exact loader sequence). Part B runs
the real tool binaries (`mknbt`, `nbt-sign`, `nbt-verify`) as child
processes with positive and negative cases for each — including
keygen, idempotent re-signing, tamper refusal and format-ownership
gates. It replaces the old `tools/test*.c` runners.

## Build

```bash
make          # Build libnbt.a + mknbt + nbt-sign + nbt-verify
make test     # Build and run the master test suite
make sign     # Sign nebulon.nbt in place
make verify   # List + verify nebulon.nbt (structure + signature)
make deploy   # Update GUID/NBM path, re-sign, verify, copy to image
make clean    # Clean build artifacts
make rebuild  # Full rebuild
```
