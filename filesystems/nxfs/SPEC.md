# NXFS - Nebulon Extended File System

## Overview

NXFS is the native filesystem for Nebulon-OS. It provides MFT-based metadata
management, journaling, snapshots, compression, encryption, ACLs, quotas,
indexing, and self-healing capabilities. NXFS uses a layered architecture:
NVL (volume layer) sits on raw block I/O, and NXFS builds the filesystem
on top of NVL.

## Architecture

```
┌─────────────────────────────────────────────┐
│  NXFS Core (nxfs.c, file.c, dir.c, ...)    │
├─────────────────────────────────────────────┤
│  NMT  │ NJN  │ NACL │ NQT │ NIX │ NSP │ ...│
│  MFT  │ Journ│ Sec  │ Quot│ Idx │ Snap│    │
├───────┴──────┴──────┴─────┴─────┴─────┴────┤
│  NVL (nvl.c)  - NVL Volume Layer            │
├─────────────────────────────────────────────┤
│  Block I/O (block.c, sata.c, nvme.c)        │
└─────────────────────────────────────────────┘
```

## On-Disk Format

### NVL Header (Sector 0)

| Offset | Size  | Field              |
|--------|-------|--------------------|
| 0x00   | 4     | Magic "NVL "       |
| 0x04   | 4     | Version            |
| 0x08   | 4     | Cluster size       |
| 0x0C   | 8     | Total sectors      |
| 0x14   | 8     | MFT start (LBA)    |
| 0x1C   | 8     | MFT mirror (LBA)   |
| 0x24   | 8     | Data start (LBA)   |
| 0x2C   | 4     | Checksum           |

### MFT Record (1024 bytes)

| Offset | Size  | Field              |
|--------|-------|--------------------|
| 0x00   | 4     | Magic "FILE"       |
| 0x04   | 2     | Update seq offset  |
| 0x06   | 2     | Update seq size    |
| 0x08   | 8     | Log sequence       |
| 0x10   | 2     | Sequence           |
| 0x12   | 2     | Hard link count    |
| 0x14   | 2     | Attrs offset       |
| 0x16   | 2     | Flags              |
| 0x18   | 4     | Bytes used         |
| 0x1C   | 4     | Bytes allocated    |
| 0x20   | 8     | Base MFT record    |
| 0x28   | 2     | Next attr ID       |
| 0x2A   | 2     | Reserved           |
| 0x2C   | 4     | MFT record number  |
| 0x30   | 4     | Checksum           |

### MFT Record Flags

| Bit | Flag          |
|-----|---------------|
| 0   | In use        |
| 1   | Directory     |
| 2   | Hidden        |
| 3   | System        |
| 4   | Read-only     |
| 5   | Compressed    |
| 6   | Encrypted     |
| 7   | Sparse        |

### Attribute Types

| Type   | Value      | Description         |
|--------|------------|---------------------|
| END    | 0xFFFFFFFF | End of attributes   |
| SI     | 0x10       | Standard info       |
| FN     | 0x30       | File name           |
| OBJ    | 0x40       | Object ID           |
| SD     | 0x50       | Security descriptor |
| VN     | 0x60       | Volume name         |
| VINFO  | 0x70       | Volume information  |
| DATA   | 0x80       | Data (resident)     |
| INDEX_ROOT | 0x90   | Index root          |
| INDEX_ALLOC | 0xA0  | Index allocation    |
| BITMAP | 0xB0       | Bitmap              |
| REPARSE| 0xC0       | Reparse point       |
| EA     | 0xE0       | Extended attributes |
| EA_INFO| 0x100      | EA information      |
| PROPSET| 0x200      | Property set        |

### Status Codes

| Code | Name                | Description              |
|------|---------------------|--------------------------|
| 0    | NXFS_OK             | Success                  |
| -1   | NXFS_ERR_IO         | I/O error                |
| -2   | NXFS_ERR_NOMEM      | Out of memory            |
| -3   | NXFS_ERR_INVAL      | Invalid parameter        |
| -4   | NXFS_ERR_NOTFOUND   | Not found                |
| -5   | NXFS_ERR_EXISTS     | Already exists           |
| -6   | NXFS_ERR_NOTDIR     | Not a directory          |
| -7   | NXFS_ERR_ISDIR      | Is a directory           |
| -8   | NXFS_ERR_NOTEMPTY   | Directory not empty      |
| -9   | NXFS_ERR_NOSPACE    | No space                 |
| -10  | NXFS_ERR_CORRUPT    | Corruption detected      |
| -11  | NXFS_ERR_BADMAGIC   | Bad magic number         |
| -12  | NXFS_ERR_BADVERSION | Bad version              |
| -13  | NXFS_ERR_BADCHECKSUM| Bad checksum             |
| -14  | NXFS_ERR_JOURNAL    | Journal error            |
| -15  | NXFS_ERR_QUOTA      | Quota exceeded           |
| -16  | NXFS_ERR_PERMISSION | Permission denied        |
| -17  | NXFS_ERR_NOTSUPPORTED | Not supported          |
| -18  | NXFS_ERR_BUSY       | Device busy              |
| -19  | NXFS_ERR_TIMEOUT    | Timeout                  |
| -20  | NXFS_ERR_NOSUCHDEVICE | No such device        |
| -21  | NXFS_ERR_BUFFER_TOO_SMALL | Buffer too small  |
| -22  | NXFS_ERR_NOTMOUNTED | Not mounted              |

## Source Layout

```
src/
  block/       Block I/O abstraction (SATA, NVMe)
  volume/      NVL volume layer, format
  core/        NXFS core: MFT, file, dir, index, bitmap, checksum, compress, encrypt, lock
  journal/     NJN journal, recovery, USN
  security/    NACL, security descriptors
  quota/       NQT quota management
  cache/       Read/write cache
  index/       NIX full-text indexing
  snapshot/    NSP snapshot provider
  repair/      Filesystem repair
  benchmark/   Internal benchmarks
```

## Tools

### nxfs_tool (unified)

All filesystem operations in one binary:

```
nxfs_tool format      Format a partition as NXFS
nxfs_tool populate    Create default directory tree
nxfs_tool copy-in     Copy a local file into NXFS
nxfs_tool copy-out    Copy a file from NXFS to local
nxfs_tool rm          Remove files or directories
nxfs_tool ls          List directory contents
nxfs_tool cat         Print file contents to stdout
nxfs_tool mkdir       Create a directory
nxfs_tool rename      Rename a file or directory
nxfs_tool check       Filesystem consistency check
nxfs_tool bench       Storage benchmark
nxfs_tool dump        Dump NVL/MFT structures
nxfs_tool remount     Verify remount integrity
```

## Test Structure

```
tests/
  framework/     Test framework (test.c, test.h)
  tools/         Test utilities (test_volume.c)
  validators/    FS validator
  unit/          21 unit test files
  integration/   15 integration test files
  stress/        Stress tests
  fuzz/          Fuzz tests
  crash/         Crash/recovery tests
  soak/          Long-running tests
  security/      Security tests
  workloads/     Workload simulation tests
  performance/   Performance benchmarks
```

## Build Commands

```bash
make clean all      # Build library + tool
make test           # Run all tests (139 tests)
make install        # Install nxfs_tool to $(ROOT)/tools/
make deploy         # Format partition 2 as NXFS
make reset          # Zero partition 2
make coverage       # Coverage report (requires COVERAGE=1)
```

## Dependencies

- None. NXFS is a self-contained userspace library.
- Uses pthreads for locking.
- File backend (tools/file_backend.c) provides POSIX file I/O for testing.
