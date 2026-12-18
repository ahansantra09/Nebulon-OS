# NKRN - Nebulon Kernel Binary Format

## Overview
NKRN is the kernel executable binary format for Nebulon-OS, analogous to Windows `.exe` or Linux ELF executables. It is used exclusively for kernel-mode binaries.

## Relationship
```
NKRN (kernel exe) ←→ NBDRV (kernel .sys) ←→ NRM (kernel .dll)
```
- NKRN: Standalone kernel executables (entry point, no imports)
- NBDRV: Kernel drivers (imports from NRM/NKRN, exports for other drivers)
- NRM: Kernel shared libraries (exports symbols, loaded by NKRN loader)

## File Format (v1.0)

### Binary Layout
```
+---------------------------+
| NKRN_HEADER               |  (120 bytes, offset 0)
+---------------------------+
| Section Table             |
+---------------------------+
| Relocation Table          |
+---------------------------+
| Import Table (optional)   |
+---------------------------+
| Export Table (optional)   |
+---------------------------+
| Section Data              |  (4096-byte aligned)
+---------------------------+
```

### Header (120 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | magic | `0x304E4B52` ("NKR0") |
| 4 | 2 | version_major | Format major version |
| 6 | 2 | version_minor | Format minor version |
| 8 | 2 | architecture | Target CPU (`1` = x86_64) |
| 10 | 2 | module_type | Module type (see below) |
| 12 | 4 | flags | Module flags (see below) |
| 16 | 8 | image_size | Total file size |
| 24 | 8 | entry_point | RVA of entry point |
| 32 | 8 | preferred_base | Preferred load address (0x100000) |
| 40 | 4 | section_count | Number of sections |
| 44 | 4 | relocation_count | Number of relocations |
| 48 | 8 | section_table_offset | File offset to section table |
| 56 | 8 | relocation_table_offset | File offset to relocation table |
| 64 | 8 | import_table_offset | File offset to import table |
| 72 | 8 | export_table_offset | File offset to export table |
| 80 | 4 | import_count | Import count |
| 84 | 4 | export_count | Export count |
| 88 | 8 | checksum | CRC64-ECMA-182 checksum (0 = unchecked) |
| 96 | 16 | module_id | Module UUID |
| 112 | 8 | reserved | Must be zero |

### Section Entry (80 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | name | Section name (null-padded) |
| 64 | 4 | type | Section type (see below) |
| 68 | 4 | flags | Section flags (see below) |
| 72 | 8 | file_offset | File offset to section data |
| 80 | 8 | virtual_address | RVA |
| 88 | 8 | file_size | File size |
| 96 | 8 | memory_size | Memory size (>= file_size for BSS) |
| 104 | 8 | alignment | Alignment (4096) |

### Relocation Entry (24 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 8 | offset | RVA to relocate |
| 8 | 8 | addend | Addend value |
| 16 | 4 | type | Relocation type (see below) |
| 20 | 4 | section | Section index |

### Import Entry (136 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | library | Source module name |
| 64 | 64 | symbol | Symbol name |
| 128 | 8 | patch_offset | Offset in image to patch |

### Export Entry (72 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | symbol | Symbol name |
| 64 | 8 | address | Virtual address (RVA) |

### Module Types
| Type | Value | Description |
|------|-------|-------------|
| KERNEL | 1 | Kernel binary |
| DRIVER | 2 | Device driver |
| BOOT | 3 | Boot module |
| LIBRARY | 4 | Shared library |

### Section Types
| Type | Value | Description |
|------|-------|-------------|
| NULL | 0 | Invalid |
| TEXT | 1 | Executable code |
| RODATA | 2 | Read-only data |
| DATA | 3 | Initialized data |
| BSS | 4 | Uninitialized data |
| RELOCATION | 5 | Relocation table |
| IMPORT | 6 | Import table |
| EXPORT | 7 | Export table |
| METADATA | 8 | Module metadata |
| SIGNATURE | 9 | Signature block |

### Section Flags
| Flag | Value | Description |
|------|-------|-------------|
| READ | 0x01 | Readable |
| WRITE | 0x02 | Writable |
| EXECUTE | 0x04 | Executable |
| ALLOCATE | 0x08 | Allocated in memory |
| DISCARD | 0x10 | Discardable |

### Module Flags
| Flag | Value | Description |
|------|-------|-------------|
| RELOCATABLE | 0x01 | Position-independent |
| SIGNED | 0x02 | Has valid signature |
| DEBUG | 0x04 | Debug build |
| COMPRESSED | 0x08 | Compressed sections |
| STRIPPED | 0x10 | Symbols stripped |

### Relocation Types
| Type | Value | Description |
|------|-------|-------------|
| NONE | 0 | No relocation |
| ABSOLUTE64 | 1 | Absolute 64-bit address |
| RELATIVE64 | 2 | Relative 64-bit |
| RELATIVE32 | 3 | Relative 32-bit |
| POINTER | 4 | Pointer relocation |

### Signature Algorithms
| Algorithm | Value | Description |
|-----------|-------|-------------|
| NONE | 0 | Not signed |
| SHA256 | 1 | SHA-256 hash |
| SHA512 | 2 | SHA-512 hash |
| ED25519 | 3 | Ed25519 signature |
| RSA4096 | 4 | RSA-4096 signature |

## Tools
- `mknkrn` — Pack ELF into NKRN format
- `libnkrn.a` — Runtime library for NKRN loading

## Build
```
make            # Build libnkrn.a + mknkrn
make test       # Run tests
make install    # Install tools to ROOT/tools/
make deploy     # Deploy to disk image
make clean      # Clean build artifacts
```
