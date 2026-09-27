# NRM - Nebulon Relocatable Module Format

## Overview
NRM is the kernel shared library/DLL format for Nebulon-OS, analogous to Windows `.dll` or Linux `.so` files. It is used for kernel-mode modules that export symbols and are loaded by the NKRN loader.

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
| NRM_HEADER                |  (280 bytes, offset 0)
+---------------------------+
| Section Table             |
+---------------------------+
| Relocation Table          |
+---------------------------+
| Import Table              |
+---------------------------+
| Export Table              |
+---------------------------+
| Dependency Table          |
+---------------------------+
| Metadata (optional)       |
+---------------------------+
| Signature (optional)      |
+---------------------------+
| Section Data              |  (4096-byte aligned)
+---------------------------+
```

### Header (280 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | magic | `0x304D524E` ("NRM0") |
| 4 | 2 | version_major | Format major version |
| 6 | 2 | version_minor | Format minor version |
| 8 | 2 | architecture | Target CPU (`1` = x86_64) |
| 10 | 2 | module_type | Module type (see below) |
| 12 | 4 | flags | Module flags (see below) |
| 16 | 8 | image_size | Total file size |
| 24 | 8 | preferred_base | Preferred load address (0 = any) |
| 32 | 8 | init_offset | RVA of init function (0 = none) |
| 40 | 8 | fini_offset | RVA of fini function (0 = none) |
| 48 | 4 | section_count | Number of sections |
| 52 | 4 | relocation_count | Number of relocations |
| 56 | 4 | import_count | Number of imports |
| 60 | 4 | export_count | Number of exports |
| 64 | 4 | dependency_count | Number of dependencies |
| 68 | 8 | section_table_offset | File offset to section table |
| 76 | 8 | relocation_table_offset | File offset to relocation table |
| 84 | 8 | import_table_offset | File offset to import table |
| 92 | 8 | export_table_offset | File offset to export table |
| 100 | 8 | dependency_table_offset | File offset to dependency table |
| 108 | 8 | metadata_offset | File offset to metadata (0 = none) |
| 116 | 8 | signature_offset | File offset to signature (0 = none) |
| 124 | 8 | checksum | CRC64-ECMA-182 checksum (0 = unchecked) |
| 132 | 16 | module_id | Module UUID |
| 148 | 64 | reserved | Reserved for future use |

### Section Entry (80 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | name | Section name (null-padded) |
| 64 | 4 | type | Section type |
| 68 | 4 | flags | Section flags |
| 72 | 8 | file_offset | File offset to section data |
| 80 | 8 | virtual_address | RVA |
| 88 | 8 | file_size | File size |
| 96 | 8 | memory_size | Memory size |
| 104 | 8 | alignment | Alignment (4096) |

### Import Entry (144 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | library | Source module name |
| 64 | 64 | symbol | Symbol name |
| 128 | 8 | patch_offset | Offset in image to patch |
| 136 | 4 | patch_size | Patch size (4 or 8 bytes) |
| 140 | 4 | reserved | Must be zero |

### Export Entry (80 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | symbol | Symbol name |
| 64 | 8 | address | Virtual address (RVA) |
| 72 | 8 | size | Symbol size (0 = unknown) |
| 80 | 4 | section_index | Section containing symbol |
| 84 | 4 | flags | Export flags |

### Dependency Entry (72 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | name | Required module name |
| 64 | 4 | version_major | Minimum major version (0 = any) |
| 68 | 4 | version_minor | Minimum minor version (0 = any) |

### Module Types
| Type | Value | Description |
|------|-------|-------------|
| LIBRARY | 0 | Shared library |
| DRIVER | 1 | Device driver |
| SERVICE | 2 | System service |
| PLUGIN | 3 | Plugin module |

### Module Flags
| Flag | Value | Description |
|------|-------|-------------|
| RELOCATABLE | 0x01 | Position-independent |
| SIGNED | 0x02 | Has valid signature |
| DEBUG | 0x04 | Debug build |
| COMPRESSED | 0x08 | Compressed sections |
| PINNED | 0x10 | Cannot be unloaded |

### Relocation Types
| Type | Value | Description |
|------|-------|-------------|
| NONE | 0 | No relocation |
| ABSOLUTE64 | 1 | Absolute 64-bit address |
| RELATIVE64 | 2 | Relative 64-bit |
| RELATIVE32 | 3 | Relative 32-bit |
| POINTER | 4 | Pointer relocation |
| GOT_ENTRY | 5 | GOT entry (no-op) |
| PLT_ENTRY | 6 | PLT entry (no-op) |
| COPY | 7 | Copy relocation (no-op) |

### Signature Algorithms
| Algorithm | Value | Description |
|-----------|-------|-------------|
| NONE | 0 | Not signed |
| SHA256 | 1 | SHA-256 hash |
| SHA512 | 2 | SHA-512 hash |
| ED25519 | 3 | Ed25519 signature |
| RSA4096 | 4 | RSA-4096 signature |

## Tools
- `mknrm` — Pack ELF into NRM format
- `libnrm.a` — Runtime library for NRM loading

## Build
```
make            # Build libnrm.a + mknrm
make test       # Run tests
make install    # Install tools to ROOT/tools/
make deploy     # Deploy to disk image
make clean      # Clean build artifacts
```
