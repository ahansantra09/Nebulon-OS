# NVTX — Nebulon Event Trace eXtension — Specification

Version: 5.0
Status: Normative
Date: 2026-12-17

## 1. Overview

NVTX is the full OS event logger for Nebulon OS, providing an NVTX-native chunked binary format inspired by event-log design patterns with variable-length records. It implements committed-chunk recovery and is fully implementable in C17 with POSIX/bare-metal APIs. Performance claims require separate benchmarks.

**Format boundary:** NVTX is not a Microsoft EVTX file and is not binary-compatible with it. Similar chunk sizing or conceptual fields do not imply compatibility. Windows Event XML is a separate export representation.

**Design Principles:**
1. `.nvtx` files contain self-describing event records in chunked layout.
2. v5 authenticated logs use HMAC-SHA-256 for the file header and each chunk; every chunk MAC includes the previous committed chunk MAC.
2. Each chunk has its own CRC32 and dirty flag for granular recovery.
3. Records are variable-length (72–576 bytes), using a 64-byte fixed header, up to 500 message bytes, an 8-byte trailer, and 8-byte alignment.
4. Each successful event write persists record bytes, chunk metadata/checksum, and file metadata before returning; the platform sync callback must provide durable storage semantics.
5. One corrupted record or chunk MUST NOT destroy the entire log.
6. File-level string pool (v4) interns component, source, and task strings, replacing the inline char arrays from v3.

**Log directory:** `Nebulon-OS/log/`

**Files:**
- `Boot.nvtx` — Boot-phase event log
- `event-codes.csv` — External human-readable event code registry

## 2. File Layout

```
+-------------------+------------------+--------+-----+------------------+
| FileHeader 4096B  | Chunk 1 (64KB)   | Chunk 2 | ... | Chunk N | FileFooter 64B |
+-------------------+------------------+--------+-----+------------------+
```

- FileHeader: 4096 bytes, starts at offset 0x0000
- Chunks: 64KB (65536 bytes) each, immediately after header
- FileFooter: 64 bytes, immediately after last chunk
- File size = 4096 + (N × 65536) + 64

## 3. File Header (4096 bytes)

**Location:** Bytes 0x0000–0x0FFF

The first 256 bytes are fixed fields. Bytes 0x0100–0x0FFF contain the v4 string pool and zero-filled unused capacity. Format v5 uses the authentication fields in the fixed region; legacy v4 files used those bytes as reserved space.

| Offset | Size | Type | Field | Description |
|--------|------|------|-------|-------------|
| 0x0000 | 4 | char[4] | magic | `"NVTX"` |
| 0x0004 | 2 | uint16_t | format_version_major | 5 |
| 0x0006 | 2 | uint16_t | format_version_minor | 0 |
| 0x0008 | 2 | uint16_t | header_size | 4096 |
| 0x000A | 2 | uint16_t | flags | bit 0: dirty; bit 1: authenticated |
| 0x000C | 1 | uint8_t | architecture | 0=x86_64 |
| 0x000D | 1 | uint8_t | endianness | 0=little-endian |
| 0x000E | 1 | uint8_t | record_version | 4 |
| 0x000F | 1 | uint8_t | reserved_h0 | Must be 0 |
| 0x0010 | 8 | uint64_t | creation_time_utc_us | File creation timestamp |
| 0x0018 | 8 | uint64_t | modification_time_utc_us | Last modification timestamp |
| 0x0020 | 16 | uint8_t[16] | log_uuid | Unique ID for this log file |
| 0x0030 | 16 | uint8_t[16] | boot_uuid | Boot session UUID |
| 0x0040 | 16 | uint8_t[16] | machine_uuid | Machine/installation UUID |
| 0x0050 | 8 | uint64_t | global_sequence | Current global sequence counter |
| 0x0058 | 4 | uint32_t | chunk_count | Number of chunks written |
| 0x005C | 4 | uint32_t | total_record_count | Total valid records across all chunks |
| 0x0060 | 4 | uint32_t | first_chunk_offset | 4096 (immediately after header) |
| 0x0064 | 4 | uint32_t | last_chunk_offset | Byte offset of the last active chunk |
| 0x0068 | 4 | uint32_t | file_size | Total file size in bytes |
| 0x006C | 4 | uint32_t | registry_version | event-codes.csv version |
| 0x0070 | 4 | uint32_t | header_checksum | CRC32 over the complete 4096-byte header (this field zeroed) |
| 0x0074 | 12 | uint8_t[12] | reserved_before | Must be zero |
| 0x0080 | 16 | char[16] | os_code | OS identifier (e.g. "NEBBOOT", "NEB1PRO"). NULL = "NEBBOOT" |
| 0x0090 | 2 | uint16_t | auth_algorithm | 1 = HMAC-SHA-256 |
| 0x0092 | 2 | uint16_t | auth_flags | bit 0 = header/chunk MACs present |
| 0x0094 | 16 | uint8_t[16] | auth_key_id | SHA-256(key)[0..15] |
| 0x00A4 | 32 | uint8_t[32] | auth_header_mac | HMAC-SHA-256 over complete header with CRC/MAC fields zeroed |
| 0x00C4 | 56 | uint8_t[56] | reserved_after | Must be zero |
| 0x0100 | 3840 | uint8_t[3840] | extended | String pool (v4) + future use |

**Total: 4096 bytes (0x1000)**

## 4. String Pool (v4)

**Location:** File header extended region, bytes 0x0100–0x0FFF (3840 bytes)

The string pool maps 1-byte indices (stored in records) to variable-length strings for component, source, and task fields. This replaces the fixed-size `char[8]`/`char[16]` fields from v3.

### Format

| Offset | Size | Type | Field | Description |
|--------|------|------|-------|-------------|
| 0x0000 | 2 | uint16_t | count | Number of strings in pool |
| 0x0002 | 2 | uint16_t | reserved | Must be 0 |
| 0x0004 | varies | entries[] | strings | Packed string entries |

Each entry: `[uint8_t length][char data[length]]`

- **Index 0** is reserved as "empty" (zero-length string).
- Indices 1..count map to the string entries in order.
- Maximum total size: 3836 bytes (3840 − 4 header bytes).
- Maximum individual string length: 255 bytes.
- Maximum number of strings: 255 (1-byte index limit, index 0 reserved).

### Record Usage

Records store `component_idx`, `source_idx`, and `task_idx` as `uint8_t` values. Readers resolve these via the string pool:

```
component = (idx == 0) ? "" : string_pool.entries[idx - 1]
```

## 5. Chunk Header (512 bytes)

Each chunk begins with a 512-byte header. Chunk size is 65536 bytes total, so 65024 bytes are available for records.

| Offset | Size | Type | Field | Description |
|--------|------|------|-------|-------------|
| 0x0000 | 4 | char[4] | magic | `"NvCk"` |
| 0x0004 | 4 | uint32_t | chunk_size | 65536 |
| 0x0008 | 2 | uint16_t | header_size | 512 |
| 0x000A | 2 | uint16_t | flags | bit 0: dirty (1=dirty, 0=clean) |
| 0x000C | 4 | uint8_t[4] | reserved_h0 | Must be 0 |
| 0x0010 | 8 | uint64_t | first_record_id | Lowest record sequence in chunk |
| 0x0018 | 8 | uint64_t | last_record_id | Highest record sequence in chunk |
| 0x0020 | 4 | uint32_t | record_count | Number of valid records in this chunk |
| 0x0024 | 4 | uint32_t | records_data_size | Bytes occupied by records (excluding header) |
| 0x0028 | 4 | uint32_t | records_crc32 | CRC32 over records data area |
| 0x002C | 4 | uint32_t | header_crc32 | CRC32 over this 512-byte header (this field zeroed) |
| 0x0030 | 8 | uint64_t | chunk_creation_utc_us | Chunk creation timestamp |
| 0x0038 | 16 | uint8_t[16] | chunk_uuid | Unique per chunk |
| 0x0048 | 32 | uint8_t[32] | previous_mac | Previous committed chunk MAC; zero for first chunk |
| 0x0068 | 32 | uint8_t[32] | chunk_mac | HMAC-SHA-256 over chunk header and record bytes |
| 0x0088 | 120 | uint8_t[120] | reserved1 | Must be zero through offset 0x00FF |
| 0x0100 | 256 | uint8_t[256] | reserved2 | Must be zero through offset 0x01FF |

**Total: 512 bytes (0x200)**

**Usable space per chunk:** 65536 − 512 = 65024 bytes for records.

## 6. Record Format (Variable-Length, v4)

Records are variable-length. On-disk size depends on message length.

### 6.1 Fixed Header (64 bytes)

| Offset | Size | Type | Field | Description |
|--------|------|------|-------|-------------|
| 0x00 | 4 | char[4] | magic | `"NvRc"` |
| 0x04 | 1 | uint8_t | version | Record format version (4) |
| 0x05 | 1 | uint8_t | reserved0 | Must be 0 |
| 0x06 | 2 | uint16_t | record_size | Total on-disk size including alignment (72–576) |
| 0x08 | 2 | uint16_t | message_length | Length of message in bytes (0–500) |
| 0x0A | 8 | uint64_t | timestamp_utc_us | Microseconds since Unix epoch |
| 0x12 | 8 | char[8] | event_code | Event code (e.g. "BOOT0001") |
| 0x1A | 1 | uint8_t | severity | 0=INFO, 1=WARN, 2=CRITICAL |
| 0x1B | 1 | uint8_t | failure | 0=false, 1=true |
| 0x1C | 4 | uint32_t | error_code | 0=no error, else error code |
| 0x20 | 1 | uint8_t | component_idx | Index into string pool (0=empty) |
| 0x21 | 1 | uint8_t | source_idx | Index into string pool (0=empty) |
| 0x22 | 1 | uint8_t | task_idx | Index into string pool (0=empty) |
| 0x23 | 1 | uint8_t | reserved1 | Must be 0 (padding) |
| 0x24 | 4 | uint32_t | pid | Process ID (0 in boot phase) |
| 0x28 | 2 | uint16_t | cpu_id | CPU/core ID |
| 0x2A | 16 | uint8_t[16] | boot_session_id | Boot session UUID |
| 0x3A | 4 | uint32_t | sequence | Global monotonic sequence |
| 0x3E | 2 | uint16_t | flags | Reserved, must be 0 |

**Fixed header: 64 bytes (0x40).**

### 6.2 Variable Message (0–500 bytes)

- Message content immediately follows the fixed header.
- NOT null-terminated on disk. The `message_length` field provides the length.
- Maximum message length: 500 bytes.

### 6.3 CRC32 (4 bytes)

- Packed into the message buffer at offset `message_length`.
- CRC32 covers the 64-byte fixed header and the message bytes (0 through `0x3F + message_length`).
- The CRC32 field itself is zeroed before computation.

### 6.4 Commit Marker (4 bytes)

- `"NvDn"` packed into the message buffer at offset `message_length + 4`.
- Must be the last meaningful bytes written before flush.

### 6.5 Padding

- Record is padded to 8-byte alignment.
- Padding bytes must be zero.

### 6.6 On-Disk Record Size

```
ALIGN_UP(64 + message_length + 8, 8)
```

Where:
- 64 = fixed header
- 8 = CRC32 (4) + commit marker (4)
- ALIGN_UP rounds to next multiple of 8

| message_length | On-disk size |
|----------------|-------------|
| 0              | 72 bytes    |
| 1              | 80 bytes    |
| 8              | 80 bytes    |
| 9              | 88 bytes    |
| ...            | ...         |
| 497            | 568 bytes   |
| 500            | 576 bytes   |

**Minimum: 72 bytes. Maximum: 576 bytes.**

### 6.7 Record On-Disk Diagram

```
Offset  Hex     Size     Field
------  ------  -------  ---------------------------
0x00    0x0000  4        magic "NvRc"
0x04    0x0004  1        version (4)
0x05    0x0005  1        reserved0
0x06    0x0006  2        record_size (uint16)
0x08    0x0008  2        message_length (uint16)
0x0A    0x000A  8        timestamp_utc_us
0x12    0x0012  8        event_code
0x1A    0x001A  1        severity
0x1B    0x001B  1        failure
0x1C    0x001C  4        error_code
0x20    0x0020  1        component_idx
0x21    0x0021  1        source_idx
0x22    0x0022  1        task_idx
0x23    0x0023  1        reserved1
0x24    0x0024  4        pid
0x28    0x0028  2        cpu_id
0x2A    0x002A  16       boot_session_id
0x3A    0x003A  4        sequence
0x3E    0x003E  2        flags
0x40    0x0040  ---      (end of fixed header)
0x40    0x0040  N        message (0..500 bytes)
0x40+N  0x0040+N  4      CRC32 (of header + message)
0x44+N  0x0044+N  4      commit marker "NvDn"
0x48+N  0x0048+N  P      padding to 8-byte alignment
```

## 7. Free-Space Record

Legacy free-space record representation (reserved for compatible readers; current compaction does not emit these records):

- **Size:** 196 bytes (fixed)
- **Magic:** `0xDEADDEAD`
- **Purpose:** Marks unused space within a chunk for the writer to skip over.
- Free-space records are ignored by readers.

## 8. File Footer (64 bytes)

**Location:** Immediately after the last chunk.

| Offset | Size | Type | Field | Description |
|--------|------|------|-------|-------------|
| 0x0000 | 4 | char[4] | magic | `"NvFt"` |
| 0x0004 | 4 | uint32_t | footer_size | 64 |
| 0x0008 | 8 | uint64_t | last_valid_record_id | Highest record ID in file |
| 0x0010 | 4 | uint32_t | valid_record_count | Total valid records across all chunks |
| 0x0014 | 4 | uint32_t | highest_sequence | Highest sequence number in file |
| 0x0018 | 16 | uint8_t[16] | file_uuid | Same as file header log_uuid |
| 0x0028 | 8 | uint64_t | last_event_time_utc_us | UTC time of last recorded event |
| 0x0030 | 4 | uint32_t | footer_checksum | CRC32 of bytes 0x0000–0x002F (this field zeroed) |
| 0x0034 | 4 | char[4] | commit_marker | `"NvFt"` |
| 0x0038 | 8 | uint8_t[8] | reserved | Must be zero |

**Total: 64 bytes (0x40)**

## 9. Key Properties

- **Immediate flush + fsync:** Every record write is followed by `fdatasync()` / `fsync()` before proceeding.
- **Chunk-level CRC32:** Each chunk header contains a CRC32 over its 512-byte header, enabling per-chunk corruption detection.
- **Dirty flags:** File header and each chunk header have a dirty flag. Set dirty=1 before writing, clear dirty=0 after successful flush.
- **Variable-length messages:** Messages range from 0 to 500 bytes, avoiding wasted space for short messages while supporting detailed diagnostics.
- **String pool (v4):** File-level string pool for interned component, source, and task strings. Reduces per-record overhead from 32 bytes (v3 inline strings) to 3 bytes (v4 indices).

## 10. Crash Recovery and File Open Behavior

When `nvtx_open()` is called, the library inspects the dirty flag in the file header:

- **Clean file** (dirty flag = 0): the footer is excluded from the writable region only after its marker, checksum, and file UUID validate. Fixed-size chunk extents remain 65536 bytes.

- **Dirty file** (dirty flag = 1): recovery never discards the final 64 bytes based only on file length. A footer is recognized only after its commit marker, checksum, and UUID validate. Committed chunks are retained for parsing; uncommitted or malformed chunks are rejected.

This ensures that:
1. Clean files retain their footer for integrity verification.
2. Dirty files are recovered by discarding potentially incomplete trailing data.
3. Subsequent writes always start at the correct offset.

## 11. Integrity — CRC32 and HMAC-SHA-256

CRC32 detects accidental corruption. Authenticated format v5 adds keyed authenticity and chunk-chain tamper evidence. HMAC-SHA-256 does not encrypt log contents.

**Algorithms:**
- CRC32/IEEE 802.3, reflected polynomial `0xEDB88320`.
- HMAC-SHA-256 with a 32-byte integrity key supplied by the platform.
- Authentication domain labels are `NEBULON-NVTX-HEADER-v5` and `NEBULON-NVTX-CHUNK-v5`.

**Header authentication:** the complete 4096-byte header is authenticated with `header_checksum` and `auth_header_mac` zeroed in the MAC input. The 16-byte key identifier is the first 16 bytes of SHA-256(key). The header CRC32 is then computed independently.

**Chunk authentication:** the complete 512-byte chunk header is authenticated with `header_crc32` and `chunk_mac` zeroed, followed by the exact `records_data_size` bytes. The previous committed chunk MAC is included in the chunk-header MAC input. The reader requires each chunk's `previous_mac` to equal the previously verified chunk MAC, then verifies the current chunk MAC in constant time.

**CRC coverage:** header CRC32, chunk-header CRC32, chunk records CRC32, record CRC32 and footer CRC32 remain independent structural/accidental-corruption checks.

**Fail-closed behavior:** an authenticated log cannot be opened without the matching 32-byte key. A wrong key, key-ID mismatch, invalid header MAC, chunk MAC failure or chain discontinuity returns an authentication/integrity error; the reader does not silently downgrade an authenticated file to CRC-only validation. Legacy v4 logs remain readable only under their legacy validation rules and are not retroactively authenticated.

**Key boundary:** NVTX accepts a protected key through `nvtx_set_integrity_key`; the caller must obtain it from the platform key provider. TPM provisioning, key rotation/revocation/recovery and anti-rollback anchoring are outside the current logger library.

## 12. Severity Levels

Stored as uint8_t in each record.

| Value | Name | Description |
|-------|------|-------------|
| 0 | INFO | Informational, normal operations |
| 1 | WARN | Warning, recoverable errors |
| 2 | CRITICAL | Critical, system may halt |

## 13. Event Codes

**Format:** 8-character ASCII, always uppercase.

| Range | Component | Source | Description |
|-------|-----------|--------|-------------|
| BOOT0001–BOOT9999 | NBLD/NBM_ | boot | Boot-phase events |

**Rules:**
- Always exactly 8 characters, always uppercase ASCII.
- An event code MUST be permanently associated with one semantic meaning.
- Never reuse an old code for a different event.
- Obsolete codes are marked deprecated, never deleted.

## 14. Tools

### nvtxdump

Dumps NVTX log contents. **XML is the default output format.**

```bash
nvtxdump Boot.nvtx              # XML output (default)
nvtxdump Boot.nvtx --all        # All boot sessions (multi-boot, XML)
nvtxdump Boot.nvtx --legacy     # Legacy text output
nvtxdump Boot.nvtx -L           # Legacy text output (short form)
nvtxdump Boot.nvtx -j           # JSON output
nvtxdump Boot.nvtx -x           # XML output (explicit)
nvtxdump Boot.nvtx -L -v        # Legacy text with verbose details
```

**Output formats:**
- **XML (default):** Windows Event schema XML with an `<Events>` root and `<Event><System>...<EventData>...</EventData></System></Event>` entries. Provider/channel/event metadata is resolved from the built-in event catalog where available. This is XML interchange, not a native EVTX file.
- **Legacy text (`--legacy`/`-L`):** Traditional text format with header, records, and footer.
- **JSON (`-j`):** One JSON object per line with `os_code` field.

### nvtx_extractor

Exports NVTX records to CSV format. Includes `OSCode` column.

```bash
nvtx_extractor Boot.nvtx output.csv
```

**CSV columns:** Sequence, Timestamp, EventCode, OSCode, Severity, Failure, ErrorCode, Component, Source, Task, PID, CPUID, BootSessionID, Message

### nvtx_builder

Creates NVTX files from CSV or programmatically.

### nvtxcodes

Manages the event code registry (`event-codes.csv`). Adds, validates, and lists event codes.

## 15. On-Disk Layout Diagram

```
Offset (hex)       Offset (dec)     Size (bytes)    Component
------------------  ---------------  --------------  ------------------
0x00000000          0                4096            FileHeader
0x00001000          4096             512             Chunk 0 Header
0x00001200          4608             65024           Chunk 0 Records
0x00011000          69632            512             Chunk 1 Header
0x00011200          70144            65024           Chunk 1 Records
...                 ...              ...             ...
0x000FF000          1044480          512             Chunk 15 Header
0x000FF200          1044992          65024           Chunk 15 Records
0x0010F000          1110016          64              FileFooter
```

**Example: 16 chunks + header + footer:**
- File size = 4096 + (16 × 65536) + 64 = 1,110,080 bytes (≈1.06 MiB)

**Record packing within a chunk:**
```
Chunk offset 0x0000: Chunk Header (512 bytes)
Chunk offset 0x0200: Record 0 (72–576 bytes)
Chunk offset 0x0200+size0: Record 1 (72–576 bytes)
...
Chunk offset 0x0200+sum: Free space / free-space records
```

## 16. Versioning

| Version | Meaning |
|---------|---------|
| Format version | Major: incompatible changes. Minor: compatible extensions. Current: 5.0. |
| Record version | Version of the record structure. Current: 4. |

### Version History

| Version | Changes |
|---------|---------|
| 3.0 | Initial chunked format with fixed-size inline strings |
| 4.0 | Variable-length records, string pool for component/source/task, 64-byte packed fixed record header, updated field layout |
| 4.1 | Added os_code[16] field to file header (offset 0x0080). XML as preferred output format. --legacy flag for text output |
| 5.0 | Added authenticated file-header HMAC, per-chunk HMAC, previous-chunk MAC chaining, key identifiers and fail-closed authenticated open. |
| 5.1 | Authenticated cursor/query reads revalidate each chunk MAC and chain in sequence before exposing records. |

## 17. Endianness

- Default: Little-endian (x86-64).
- All on-disk integers are stored in little-endian byte order.

## 18. C17 On-Disk Structures

All on-disk structures use `<stdint.h>` fixed-width types. No `long`, `size_t`, or pointer types.

**Alignment:** All structures are naturally aligned. The record struct is `__attribute__((packed))` for variable-length on-disk encoding.

### struct nvtx_file_header (4096 bytes)

```c
struct nvtx_file_header {
    /* Fixed region (0x0000..0x00FF) */
    char      magic[4];                   /* 0x0000 "NVTX" */
    uint16_t  format_version_major;       /* 0x0004 = 5 */
    uint16_t  format_version_minor;       /* 0x0006 = 0 */
    uint16_t  header_size;                /* 0x0008 = 4096 */
    uint16_t  flags;                      /* 0x000A bit 0: dirty; bit 1: authenticated */
    uint8_t   architecture;               /* 0x000C = 0 (x86_64) */
    uint8_t   endianness;                 /* 0x000D = 0 (little) */
    uint8_t   record_version;             /* 0x000E = 4 */
    uint8_t   reserved_h0;                /* 0x000F */
    uint64_t  creation_time_utc_us;       /* 0x0010 */
    uint64_t  modification_time_utc_us;   /* 0x0018 */
    uint8_t   log_uuid[16];               /* 0x0020 */
    uint8_t   boot_uuid[16];              /* 0x0030 */
    uint8_t   machine_uuid[16];           /* 0x0040 */
    uint64_t  global_sequence;            /* 0x0050 */
    uint32_t  chunk_count;                /* 0x0058 */
    uint32_t  total_record_count;         /* 0x005C */
    uint32_t  first_chunk_offset;         /* 0x0060 = 4096 */
    uint32_t  last_chunk_offset;          /* 0x0064 */
    uint32_t  file_size;                  /* 0x0068 */
    uint32_t  registry_version;           /* 0x006C */
    uint32_t  header_checksum;            /* 0x0070 CRC32 over all 4096 bytes */
    uint8_t   reserved_before[12];        /* 0x0074 zeros */
    char      os_code[16];                /* 0x0080 "NEBBOOT" / "NEB1PRO" */
    uint16_t  auth_algorithm;             /* 0x0090 = 1 (HMAC-SHA256) */
    uint16_t  auth_flags;                 /* 0x0092 bit 0 = MACs present */
    uint8_t   auth_key_id[16];           /* 0x0094 key identifier */
    uint8_t   auth_header_mac[32];       /* 0x00A4 header HMAC */
    uint8_t   reserved_after[56];        /* 0x00C4 zeros */
    /* Extended region (0x0100..0x0FFF) */
    uint8_t   extended[3840];             /* 0x0100 string pool + zeros */
};
```

### struct nvtx_chunk_header (512 bytes)

```c
struct nvtx_chunk_header {
    char      magic[4];                   /* 0x0000 "NvCk" */
    uint32_t  chunk_size;                 /* 0x0004 = 65536 */
    uint16_t  header_size;                /* 0x0008 = 512 */
    uint16_t  flags;                      /* 0x000A bit 0: dirty */
    uint8_t   reserved_h0[4];             /* 0x000C */
    uint64_t  first_record_id;            /* 0x0010 */
    uint64_t  last_record_id;             /* 0x0018 */
    uint32_t  record_count;               /* 0x0020 */
    uint32_t  records_data_size;          /* 0x0024 */
    uint32_t  records_crc32;              /* 0x0028 */
    uint32_t  header_crc32;               /* 0x002C */
    uint64_t  chunk_creation_utc_us;      /* 0x0030 */
    uint8_t   chunk_uuid[16];             /* 0x0038 */
    uint8_t   previous_mac[32];            /* 0x0048 previous committed chunk HMAC */
    uint8_t   chunk_mac[32];              /* 0x0068 chunk HMAC */
    uint8_t   reserved1[120];             /* 0x0088 */
    uint8_t   reserved2[256];             /* 0x0100 */
};
```

### struct nvtx_record (variable-length, max 576 bytes)

```c
struct nvtx_record {
    char      magic[4];              /* 0x0000 "NvRc" */
    uint8_t   version;               /* 0x0004 = 4 */
    uint8_t   reserved0;             /* 0x0005 */
    uint16_t  record_size;           /* 0x0006 on-disk size (aligned to 8) */
    uint16_t  message_length;        /* 0x0008 0..500 */
    uint64_t  timestamp_utc_us;      /* 0x000A */
    char      event_code[8];         /* 0x0012 */
    uint8_t   severity;              /* 0x001A */
    uint8_t   failure;               /* 0x001B */
    uint32_t  error_code;            /* 0x001C */
    uint8_t   component_idx;         /* 0x0020 string pool index */
    uint8_t   source_idx;            /* 0x0021 string pool index */
    uint8_t   task_idx;              /* 0x0022 string pool index */
    uint8_t   reserved1;             /* 0x0023 padding */
    uint32_t  pid;                   /* 0x0024 */
    uint16_t  cpu_id;                /* 0x0028 */
    uint8_t   boot_session_id[16];   /* 0x002A */
    uint32_t  sequence;              /* 0x003A */
    uint16_t  flags;                 /* 0x003E */
    char      message[500];          /* 0x0040 variable-length */
    uint32_t  record_checksum;       /* CRC32 (packed into message buf) */
    char      commit_marker[4];      /* "NvDn" (packed into message buf) */
} __attribute__((packed));
```

### struct nvtx_free_record (196 bytes)

```c
struct nvtx_free_record {
    char      magic[4];              /* 0xDEADDEAD */
    uint32_t  free_size;             /* total size of this free block */
    uint8_t   padding[188];          /* zeros */
} __attribute__((packed));
```

### struct nvtx_file_footer (64 bytes)

```c
struct nvtx_file_footer {
    char      magic[4];                    /* 0x0000 "NvFt" */
    uint32_t  footer_size;                 /* 0x0004 = 64 */
    uint64_t  last_valid_record_id;        /* 0x0008 */
    uint32_t  valid_record_count;          /* 0x0010 */
    uint32_t  highest_sequence;            /* 0x0014 */
    uint8_t   file_uuid[16];               /* 0x0018 */
    uint64_t  last_event_time_utc_us;      /* 0x0028 */
    uint32_t  footer_checksum;             /* 0x0030 CRC32 */
    char      commit_marker[4];            /* 0x0034 "NvFt" */
    uint8_t   reserved[8];                 /* 0x0038 zeros */
} __attribute__((packed));
```

---

This specification is complete.


## 12. Rotation and Compaction Contract

- Rotation with backup finalizes the active file, copies the complete validated file into the archive, and starts a new active file while preserving the current boot-session UUID.
- The Nebuloader wrapper retains the five newest timestamp-ordered archive files.
- Reset creates a new log and writes the `BOOT0028` audit event into that new log.
- Compaction is deliberately fail-closed. Until a transactional rewrite/replace primitive is implemented, `nvtx_compact` returns `NVTX_STATUS_FULL` when the requested target cannot be met. It must not overwrite records with free markers or claim that the file shrank.
