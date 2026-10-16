# Nebulon Boot Table (NBT) Specification

## Overview

The Nebulon Boot Table (NBT) defines the binary `.nbt` file format
for storing boot entry metadata. It maps GUIDs to display names,
NBM module paths, and boot priorities.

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
```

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
| 0x04 | 256 | signature | Reserved for a future signature (not yet produced or verified) |
| 0x104 | 252 | reserved | Reserved |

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

### mknbt

Command-line utility for creating and manipulating `.nbt` files.

## Tests

One master suite, `tests/test_nbt.c`, compiled and run by
`make -C boot/nbt test`: format constants pinned to this spec, the
freestanding memory primitives, a CRC-32 known-answer, parse/validate
accept-and-reject cases, and a full write -> open -> parse -> validate
-> get_entry round-trip. It replaces the old scattered
`tools/test*.c` runners.

## Build

```bash
make          # Build libnbt.a + mknbt
make test     # Build and run the master test suite
make clean    # Clean build artifacts
make rebuild  # Full rebuild
```
