# Nebulon Configuration (NCFG) Specification

## Overview

Nebulon Configuration (NCFG) defines the binary `.ncfg` file format
for storing key-value configuration data. Converts from human-readable
`.ini` format to a compact binary layout.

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
+---------------------------+
| NCFG_SECURITY             |  256 bytes
+---------------------------+
```

## NCFG_HEADER

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x4647434E` ("NCFG") |
| 0x04 | 2 | version_major | Format major (1) |
| 0x06 | 2 | version_minor | Format minor (0) |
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
| 1 | ENCRYPTED | File is encrypted |
| 2 | SIGNED | File has valid signature |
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
| 0x0E | 2 | reserved | Reserved |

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
by `(offset, length)` pairs. Strings are NOT null-terminated in the
blob; the length field determines the string boundary.

Maximum string length: 1024 bytes.

## NCFG_SECURITY

Total size: 256 bytes.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | checksum | CRC32 of entire file (excluding this block) |
| 0x04 | 4 | signature_algorithm | Signature algorithm (3=Ed25519) |
| 0x08 | 64 | signature | Ed25519 signature |
| 0x48 | 8 | key_id | First 8 bytes of SHA-256(pubkey) |
| 0x50 | 2 | security_version | Anti-rollback version |
| 0x52 | 174 | reserved | Reserved |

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

## Build

```bash
make          # Build libncfg.a + mkncfg (INI-to-NCFG converter)
make clean    # Clean build artifacts
make rebuild  # Full rebuild
```
