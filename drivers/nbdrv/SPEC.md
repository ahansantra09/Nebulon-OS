# nbdrv - Nebulon Driver Framework

## Overview
Base driver framework library (libnbdrv.a) providing WDF-style driver/device/request lifecycle for all `.nbdrv` file-type drivers.

## File Format (v2.0)
The `.nbdrv` binary format is a PE-grade structured format comparable to Windows `.sys` files.

### Layout
```
[FILE_HEADER]           128 bytes    — Magic, version, machine, flags, offsets
[SECTION_TABLE]         N * 64 bytes — Section descriptors (.text, .data, .rdata)
[IMPORT_DIRECTORY]      N * 128 bytes — Imported kernel APIs
[EXPORT_DIRECTORY]      N * 64 bytes  — Exported driver functions
[DEBUG_DIRECTORY]       N * 28 bytes  — Debug information
[RESOURCE_DIRECTORY]    N * 64 bytes  — Embedded resources
[RELOCATION_TABLE]      N * 8 bytes   — Base relocations
[.rdata]                           — Read-only data (driver info block + strings)
[.text]                            — Executable code
[.data]                            — Initialized data
```

### File Header (128 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | magic | `0x5644424E` ("NBdv") |
| 4 | 2 | format_version_major | Format major version |
| 6 | 2 | format_version_minor | Format minor version |
| 8 | 2 | header_size | Always 128 |
| 10 | 2 | machine | Target machine (`0x8664` = x86_64) |
| 12 | 2 | flags | Driver flags (see below) |
| 14 | 2 | num_sections | Number of sections |
| 16 | 4 | num_imports | Import DLL count |
| 20 | 4 | num_import_functions | Total imported functions |
| 24 | 4 | num_exports | Export count |
| 28 | 4 | num_resources | Resource count |
| 32 | 8 | timestamp | Creation time (Unix epoch) |
| 40 | 4 | driver_id | CRC32 of driver name |
| 44 | 4 | num_relocations | Relocation count |
| 48 | 4 | section_table_offset | File offset to section table |
| 52 | 4 | section_table_size | Size of section table |
| 56 | 4 | import_directory_offset | File offset to import directory |
| 60 | 4 | import_directory_size | Size of import directory |
| 64 | 4 | export_directory_offset | File offset to export directory |
| 68 | 4 | export_directory_size | Size of export directory |
| 72 | 4 | debug_directory_offset | File offset to debug directory |
| 76 | 4 | debug_directory_size | Size of debug directory |
| 80 | 4 | resource_directory_offset | File offset to resource directory |
| 84 | 4 | resource_directory_size | Size of resource directory |
| 88 | 4 | relocation_table_offset | File offset to relocation table |
| 92 | 4 | relocation_table_size | Size of relocation table |
| 96 | 4 | entry_point_rva | Entry point RVA |
| 100 | 4 | info_block_rva | RVA of NBDRV_INFO_BLOCK |
| 104 | 8 | file_size | Total file size |
| 112 | 4 | checksum | CRC32 integrity check |
| 116 | 4 | checksum_size | Size covered by checksum |
| 120 | 8 | reserved | Must be zero |

### Section Entry (64 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 8 | name | Section name (null-padded) |
| 8 | 4 | virtual_size | Loaded size |
| 12 | 4 | virtual_address | RVA |
| 16 | 4 | raw_data_size | File data size |
| 20 | 4 | raw_data_offset | File offset |
| 24 | 4 | relocations_offset | Relocations file offset |
| 28 | 4 | num_relocations | Relocation count |
| 32 | 4 | characteristics | Section flags |
| 36 | 28 | reserved | Must be zero |

### Section Flags
| Flag | Value | Description |
|------|-------|-------------|
| CODE | 0x00000020 | Contains executable code |
| INITIALIZED | 0x00000040 | Contains initialized data |
| UNINITIALIZED | 0x00000080 | Contains uninitialized data |
| READ | 0x40000000 | Readable |
| WRITE | 0x80000000 | Writable |
| EXECUTE | 0x20000000 | Executable |
| DISCARDABLE | 0x02000000 | Can be discarded |
| NOT_CACHED | 0x04000000 | Not cacheable |
| NOT_PAGED | 0x08000000 | Not paged |
| SHARED | 0x10000000 | Shared between processes |

### Import Directory Entry (128 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 64 | dll_name | DLL/driver name |
| 64 | 4 | num_functions | Function count |
| 68 | 4 | first_thunk_rva | IAT RVA |
| 72 | 4 | original_first_thunk_rva | ILT RVA |
| 76 | 4 | hint_name_rva | Hint/name table RVA |
| 80 | 4 | name_rva | DLL name string RVA |
| 84 | 4 | functions_rva | Functions array RVA |
| 88 | 40 | reserved | Must be zero |

### Export Directory Entry (64 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 48 | name | Export name (null-padded) |
| 48 | 2 | ordinal | Ordinal number |
| 50 | 2 | reserved | Must be zero |
| 52 | 4 | rva | Function RVA |
| 56 | 4 | characteristics | Export flags |
| 60 | 4 | forwarded_rva | Forwarding string RVA |

### Debug Directory Entry (28 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | type | Debug type |
| 4 | 4 | time_date_stamp | Timestamp |
| 8 | 2 | major_version | Major version |
| 10 | 2 | minor_version | Minor version |
| 12 | 4 | data_rva | Debug data RVA |
| 16 | 4 | data_size | Debug data size |
| 20 | 4 | address_of_raw_data | File offset to raw data |
| 24 | 4 | reserved | Must be zero |

### Resource Directory Entry (64 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | type | Resource type |
| 4 | 48 | name | Resource name (null-padded) |
| 52 | 4 | data_rva | Data RVA |
| 56 | 4 | data_size | Data size |
| 60 | 4 | language_id | Language ID (0 = neutral) |

### Relocation Entry (8 bytes)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | rva | RVA to relocate |
| 4 | 2 | type | Relocation type |
| 6 | 2 | reserved | Must be zero |

### Driver Info Block (embedded in .rdata)
| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 4 | magic | `0x494E4244` ("DBNI") |
| 4 | 4 | size | Size of this block |
| 8 | 64 | driver_name | Driver name |
| 72 | 4 | version_major | Version major |
| 76 | 4 | version_minor | Version minor |
| 80 | 4 | version_patch | Version patch |
| 84 | 64 | vendor | Vendor name |
| 148 | 128 | description | Driver description |
| 276 | 4 | abi_version_major | ABI major |
| 280 | 4 | abi_version_minor | ABI minor |
| 284 | 512 | dependencies | Dependency names (8 * 64) |
| 796 | 4 | dependency_count | Number of dependencies |
| 800 | 4 | flags | Driver flags |
| 804 | 4 | checksum | CRC32 of info block |
| 808 | 24 | reserved | Must be zero |

### Driver Flags
| Flag | Value | Description |
|------|-------|-------------|
| KERNEL_MODE | 0x0001 | Kernel-mode driver |
| PNP | 0x0002 | Supports PnP |
| POWER_MGMT | 0x0004 | Supports power management |
| DYNAMIC_UNLOAD | 0x0008 | Can be unloaded dynamically |
| LEGACY | 0x0010 | Legacy driver (no PnP) |
| BOOT_DRIVER | 0x0020 | Boot-start driver |
| SYSTEM_DRIVER | 0x0040 | System-start driver |
| AUTO_START | 0x0080 | Auto-start driver |

### Machine Types
| Machine | Value |
|---------|-------|
| x86 | 0x014C |
| x86_64 | 0x8664 |
| ARM | 0x01C0 |
| ARM64 | 0xAA64 |

## File Types
| Type | Extension | Description |
|------|-----------|-------------|
| nbm | `.nbm` | Nebulon Boot Module |
| nbt | `.nbt` | Nebulon Boot Table |
| ncfg | `.ncfg` | Nebulon Configuration |
| nvtx | `.nvtx` | Nebulon Telemetry Log |
| nbdrv | `.nbdrv` | Nebulon Driver (v2.0 format) |

## Architecture
```
NB_DRIVER_OBJECT
 └─ NB_DEVICE_OBJECT[]
     ├─ NB_REQUEST_QUEUE[] (IRP dispatch)
     ├─ NB_INTERRUPT
     ├─ NB_DMA_ENGINE
     └─ Power state
```

## Key APIs
- `nb_driver_create/destroy` - Driver lifecycle
- `nb_device_create/destroy` - Device lifecycle
- `nb_queue_create/insert/remove` - Request queuing
- `nb_request_create/complete/cancel` - Request handling
- `nb_interrupt_create/connect/disconnect` - Interrupt management
- `nb_dma_create/setup/start/abort` - DMA engine
- `nb_lock_*` - Spinlock primitives
- `nb_ring_buffer_*` - Lock-free ring buffer
- `nb_crc32` - IEEE 802.3 CRC32

## Tools
- `mknbdrv` — Pack ELF into nbdrv v2.0 format
- `dumpnbdrv` — Inspect and verify nbdrv files

## Build
```
make              # Build libnbdrv.a + tools
make test         # Build and run all tests
make install      # Install to ROOT/tools/
make clean        # Clean build artifacts
```
