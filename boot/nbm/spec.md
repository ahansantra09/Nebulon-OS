# Nebulon Boot Module (NBM) Specification

## Overview

The Nebulon Boot Module (NBM) defines the binary format for loadable
kernel modules in Nebulon-OS. Each `.nbm` file is a self-contained
executable image with sections, relocations, imports, and exports.

## File Format

```
+---------------------------+
| NBM_HEADER                |
+---------------------------+
| Section Table             |
+---------------------------+
| Relocation Table          |
+---------------------------+
| Import Table (optional)   |
+---------------------------+
| Export Table (optional)   |
+---------------------------+
| Metadata (optional)       |
+---------------------------+
| Signature (optional)      |
+---------------------------+
| Section Data              |
+---------------------------+
```

## Header

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x304D424E` ("NBM0") |
| 0x04 | 2 | version_major | Format version major (1) |
| 0x06 | 2 | version_minor | Format version minor (0) |
| 0x08 | 2 | architecture | CPU architecture (1=x86_64) |
| 0x0A | 2 | module_type | Module type |
| 0x0C | 4 | flags | Module flags |
| 0x10 | 8 | image_size | Total image size in bytes |
| 0x18 | 8 | entry_point | Offset to entry point |
| 0x20 | 8 | preferred_base | Preferred load address |
| 0x28 | 4 | section_count | Number of sections |
| 0x2C | 4 | relocation_count | Number of relocations |
| 0x30 | 8 | section_table_offset | Offset to section table |
| 0x38 | 8 | relocation_table_offset | Offset to relocation table |
| 0x40 | 8 | import_table_offset | Offset to import table |
| 0x48 | 8 | export_table_offset | Offset to export table |
| 0x50 | 4 | import_count | Number of imports |
| 0x54 | 4 | export_count | Number of exports |
| 0x58 | 8 | checksum | CRC64 checksum |
| 0x60 | 16 | module_id | UUID |
| 0x70 | 64 | reserved | Future extensions |

## Section Descriptor

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | name | Section name (null-terminated) |
| 0x40 | 4 | type | Section type |
| 0x44 | 4 | flags | Section flags (RWX + allocate/discard) |
| 0x48 | 8 | file_offset | Offset to section data in file |
| 0x50 | 8 | virtual_address | Virtual address at load |
| 0x58 | 8 | file_size | Size of section data in file |
| 0x60 | 8 | memory_size | Size in memory (>= file_size) |
| 0x68 | 8 | alignment | Section alignment |

### Section Types

| Value | Name | Description |
|-------|------|-------------|
| 0 | NULL | Unused section |
| 1 | TEXT | Executable code |
| 2 | RODATA | Read-only data |
| 3 | DATA | Initialized data |
| 4 | BSS | Uninitialized data |
| 5 | RELOCATION | Relocation table |
| 6 | IMPORT | Import table |
| 7 | EXPORT | Export table |
| 8 | METADATA | Module metadata |
| 9 | SIGNATURE | Digital signature |

### Section Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | READ | Section is readable |
| 1 | WRITE | Section is writable |
| 2 | EXECUTE | Section is executable |
| 3 | ALLOCATE | Allocate in memory |
| 4 | DISCARD | Discard after loading |

## Relocation Entry

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 8 | offset | Offset within section to patch |
| 0x08 | 8 | addend | Addend value |
| 0x10 | 4 | type | Relocation type |
| 0x14 | 4 | section | Target section index |

### Relocation Types

| Value | Name | Description |
|-------|------|-------------|
| 0 | NONE | No relocation |
| 1 | ABSOLUTE64 | 64-bit absolute address |
| 2 | RELATIVE64 | 64-bit relative offset |
| 3 | RELATIVE32 | 32-bit relative offset |
| 4 | POINTER | Pointer-sized relocation |

## Import Entry

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | library | Library name (null-terminated) |
| 0x40 | 64 | symbol | Symbol name (null-terminated) |
| 0x80 | 8 | patch_offset | Offset to patch in image |
| 0x88 | 8 | address | Resolved address |

## Export Entry

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | symbol | Symbol name (null-terminated) |
| 0x40 | 8 | address | Address of exported symbol |

## Metadata

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | module_name | Module name |
| 0x40 | 32 | module_version | Module version string |
| 0x60 | 64 | compiler | Compiler used |
| 0xA0 | 32 | build_date | Build date |
| 0xC0 | 32 | build_time | Build time |
| 0xE0 | 32 | target_os | Target OS |
| 0x100 | 256 | reserved | Future extensions |

## Signature Block

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | Signature algorithm ID |
| 0x04 | 4 | signature_size | Size of signature data |
| 0x08 | 512 | signature | Signature data |

### Signature Algorithms

| Value | Name | Description |
|-------|------|-------------|
| 0 | NONE | No signature |
| 1 | SHA256 | SHA-256 hash |
| 2 | SHA512 | SHA-512 hash |
| 3 | ED25519 | Ed25519 signature |
| 4 | RSA4096 | RSA-4096 signature |

## Module Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | RELOCATABLE | Module is position-independent |
| 1 | SIGNED | Module has valid signature |
| 2 | DEBUG | Module has debug info |
| 3 | COMPRESSED | Module is compressed |
| 4 | STRIPPED | Debug info stripped |

## Module Types

| Value | Name | Description |
|-------|------|-------------|
| 1 | KERNEL | Kernel module |
| 2 | DRIVER | Device driver |
| 3 | BOOT | Boot module |
| 4 | LIBRARY | Shared library |

## Constraints

- Maximum sections: 64
- Maximum relocations: 65535
- File alignment: 4096 bytes
- Section alignment: 4096 bytes

## Runtime Context

```c
typedef struct {
    EFI_HANDLE       ImageHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    uint8_t          entry_id[16];
    CHAR16           ncfg_path[128];
    NVTX_LOG_FN      NvtxLog;
    NVTX_LOGFAIL_FN  NvtxLogFail;
    NVTX_SHUTDOWN_FN NvtxShutdown;
} NBM_CONTEXT;
```

The context is passed to every NBM module's entry point via `nbm_main()`.

## Entry Point

Every executable NBM exports exactly one entry point:

```c
typedef EFI_STATUS (*NBM_ENTRY_POINT)(NBM_CONTEXT *Context);
```

## API

### Lifecycle

```c
NBM_ERROR_CODE nbm_open(NBM_HANDLE *Handle, void *Image, size_t Size);
NBM_ERROR_CODE nbm_close(NBM_HANDLE *Handle);
```

### Parsing and Validation

```c
NBM_ERROR_CODE nbm_parse(NBM_HANDLE *Handle);
NBM_ERROR_CODE nbm_validate(NBM_HANDLE *Handle);
```

### Loading and Execution

```c
NBM_ERROR_CODE nbm_load(NBM_HANDLE *Handle);
NBM_ERROR_CODE nbm_execute(NBM_HANDLE *Handle, NBM_CONTEXT *Context);
```

### Relocations

```c
NBM_ERROR_CODE nbm_apply_relocations(NBM_HANDLE *Handle, uint64_t LoadAddress);
```

### Checksum and Signature

```c
NBM_ERROR_CODE nbm_checksum(NBM_HANDLE *Handle);
NBM_ERROR_CODE nbm_verify_signature(NBM_HANDLE *Handle);
```

## Error Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NBM_SUCCESS | Success |
| 1 | NBM_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBM_ERROR_INVALID_MAGIC | Invalid magic |
| 3 | NBM_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 4 | NBM_ERROR_CORRUPTED | Corrupted file |
| 5 | NBM_ERROR_INVALID_HEADER | Invalid header |
| 6 | NBM_ERROR_INVALID_SECTION | Invalid section |
| 7 | NBM_ERROR_INVALID_RELOCATION | Invalid relocation |
| 8 | NBM_ERROR_RELOCATION_FAILED | Relocation failed |
| 9 | NBM_ERROR_INVALID_ENTRY | Invalid entry |
| 10 | NBM_ERROR_INVALID_ENTRY_POINT | Invalid entry point |
| 11 | NBM_ERROR_OUT_OF_MEMORY | Memory allocation failed |
| 12 | NBM_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 13 | NBM_ERROR_UNSUPPORTED_FORMAT | Format not supported |
| 14 | NBM_ERROR_LOAD_FAILED | Loader failed |
| 15 | NBM_ERROR_CHECKSUM | Checksum mismatch |
| 16 | NBM_ERROR_SIGNATURE | Signature verification failed |
| 17 | NBM_ERROR_BUILD | Builder failed |
| 18 | NBM_ERROR_COMPILER | Compiler failed |
| 19 | NBM_ERROR_LINKER | Linker failed |
| 20 | NBM_ERROR_INTERNAL | Internal error |
| 21 | NBM_ERROR_IMPORT_NOT_FOUND | Import not found |

## Tools

### mknbm

Command-line utility for building `.nbm` files from ELF objects.

## Build

```bash
make          # Build libnbm.a + mknbm
make clean    # Clean build artifacts
make rebuild  # Full rebuild from scratch
```
