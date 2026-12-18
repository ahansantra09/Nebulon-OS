/**
 * nvtx_format.h - NVTX on-disk binary format definitions (v5)
 *
 * NVTX-native chunked architecture (not binary-compatible with Windows EVTX):
 *   File layout:
 *     [FileHeader 4096B] [Chunk 64KB] [Chunk 64KB] ... [FileFooter 64B]
 *
 *   Each chunk layout:
 *     [ChunkHeader 512B] [Records...] [FreeSpace / FreeRecord]
 *
 *   Record layout (variable-length):
 *     [Header 64B] [Message 0..500B] [CRC32 4B] [Commit 4B] [Padding to 8B]
 *     Total on-disk: 72B (empty msg) .. 576B (500-char msg)
 *     Note: CRC32 + commit_marker are packed into message buffer at
 *     offsets msg_len..msg_len+7 (within the 500-byte message field).
 *
 *   String pool (v4):
 *     File header extended region (bytes 0x100..0xFFF) contains the v4 string
 *     pool mapping 1-byte record indices to component, source, and task strings.
 *
 * Key properties:
 *   - Every record is written + fsynced immediately (no buffering).
 *   - Each chunk is independently parseable with its own CRC32.
 *   - Dirty flags at file AND chunk level enable crash recovery.
 *   - Free-space records (0xDEADDEAD) allow carving within chunks.
 *   - Variable-length messages (0..500 bytes) save space vs fixed-size.
 *   - File-level string pool for interned component/source/task strings.
 *   - v5 HMAC-SHA256 authenticated headers and chained chunk MACs.
 *   - 8-byte record alignment within chunks.
 *   - HMAC chain links each chunk to its predecessor; CRC remains for fast corruption checks.
 *
 * Backward compatibility:
 *   v3 records embed component[8], source[8], task[16] inline.
 *   v4 replaces these with 1-byte indices into the string pool.
 *   Readers should check record_version to distinguish v3 vs v4 records.
 */

#ifndef NVTX_FORMAT_H
#define NVTX_FORMAT_H

#include <stddef.h>
#include <stdint.h>

/* ================================================================
 *  Magic Constants
 * ================================================================ */

#define NVTX_FILE_MAGIC        "NVTX"
#define NVTX_CHUNK_MAGIC       "NvCk"
#define NVTX_RECORD_MAGIC      "NvRc"
#define NVTX_FOOTER_MAGIC      "NvFt"
#define NVTX_COMMIT_MARKER     "NvDn"
#define NVTX_FREE_RECORD_MAGIC "\xDE\xAD\xDE\xAD"

/* ================================================================
 *  Version Constants
 * ================================================================ */

#define NVTX_FORMAT_VERSION_MAJOR  UINT16_C(5)
#define NVTX_FORMAT_VERSION_MINOR  UINT16_C(0)
#define NVTX_RECORD_VERSION        UINT8_C(4)

/* ================================================================
 *  NVTX-native size constants; not EVTX-compatible
 * ================================================================ */

#define NVTX_FILE_HEADER_SIZE      UINT32_C(4096)    /* 4 KiB file header */
#define NVTX_CHUNK_SIZE            UINT32_C(65536)   /* 64 KiB per chunk */
#define NVTX_CHUNK_HEADER_SIZE     UINT32_C(512)     /* 512B chunk header */
#define NVTX_RECORD_ALIGN          UINT32_C(8)       /* records aligned to 8B */
#define NVTX_FOOTER_SIZE           UINT32_C(64)
#define NVTX_MAX_FILE_SIZE         (100u * 1024u * 1024u)

/* Variable-length record size constants */
#define NVTX_MAX_MESSAGE_LENGTH    500               /* max message payload */
#define NVTX_RECORD_HEADER_SIZE    64                /* packed fixed record header (0x40 bytes) */
#define NVTX_RECORD_FOOTER_SIZE    8                 /* CRC32 + commit_marker (packed into message buf) */

/* Record sizes: min (empty msg) and max (500-char msg), both 8-byte aligned */
#define NVTX_RECORD_MIN_SIZE       NVTX_ALIGN_UP(NVTX_RECORD_HEADER_SIZE + 0 + NVTX_RECORD_FOOTER_SIZE, NVTX_RECORD_ALIGN) /* 72 */
#define NVTX_RECORD_MAX_SIZE       NVTX_ALIGN_UP(NVTX_RECORD_HEADER_SIZE + NVTX_MAX_MESSAGE_LENGTH + NVTX_RECORD_FOOTER_SIZE, NVTX_RECORD_ALIGN) /* 576 */

/* Backward-compat alias */
#define NVTX_RECORD_SIZE           NVTX_RECORD_MAX_SIZE

/* Usable record space per chunk = chunk_size - chunk_header_size */
#define NVTX_CHUNK_DATA_SIZE       (NVTX_CHUNK_SIZE - NVTX_CHUNK_HEADER_SIZE)

/* Maximum records that fit in one chunk (worst-case, all max-size) */
#define NVTX_CHUNK_MAX_RECORDS     (NVTX_CHUNK_DATA_SIZE / NVTX_RECORD_MAX_SIZE)

/* Align value up to NVTX_RECORD_ALIGN */
#define NVTX_ALIGN_RECORD(value) \
    (((value) + (NVTX_RECORD_ALIGN - 1)) & ~(NVTX_RECORD_ALIGN - 1))

/* ================================================================
 *  String Pool (v4) — stored in file header extended region
 *
 *  Lives in bytes 0x100..0xFFF of the file header (3840 bytes of
 *  extended space). Maps 1-byte indices to variable-length strings
 *  used by component, source, and task fields in records.
 *
 *  Format:
 *    uint16_t count    — number of strings
 *    uint16_t reserved — padding
 *    Entries follow: [uint8_t length][char data[length]] ...
 *
 *  Index 0 is reserved as "empty" (zero-length string).
 *  Indices 1..count map to the string entries in order.
 * ================================================================ */

struct nvtx_string_pool {
    uint16_t count;           /* number of strings */
    uint16_t reserved;        /* padding, must be 0 */
    /* Followed by entries: [uint8_t length][char data[length]] ...
     * Max total size: 3836 bytes (0xFFF - 0x100 + 1 - 4)
     */
};

#define NVTX_STRING_POOL_MAX_SIZE  3836
#define NVTX_STRING_MAX_LEN        255

/* ================================================================
 *  Severity (3 levels)
 * ================================================================ */

enum nvtx_severity {
    NVTX_SEVERITY_INFO     = 0,
    NVTX_SEVERITY_WARN     = 1,
    NVTX_SEVERITY_CRITICAL = 2,
};

/* ================================================================
 *  Architecture / Endianness
 * ================================================================ */

enum nvtx_architecture {
    NVTX_ARCH_X86_64  = 0,
};

enum nvtx_endianness {
    NVTX_ENDIAN_LITTLE = 0,
};

/* ================================================================
 *  Alignment Helpers
 * ================================================================ */

#define NVTX_ALIGN_UP(value, alignment) \
    (((value) + ((alignment) - 1)) & ~((alignment) - 1))

#define NVTX_STATIC_ASSERT_SIZE(type, expected) \
    _Static_assert(sizeof(type) == (expected), \
                   #type " must be exactly " #expected " bytes")

/* ================================================================
 *  File Header - 4096 bytes (NVTX-native; not EVTX-compatible)
 *
 *  Describes the entire log file: chunk count, chunk index pointer,
 *  dirty flag, and file-level checksum.
 *
 *  The first 256 bytes contain fixed metadata and authentication fields.
 *  Bytes 256..4095 contain the v4 string pool and zero-filled unused capacity.
 * ================================================================ */

struct nvtx_file_header {
    /* ---- Fixed region (0x0000..0x00FF) ---- */
    char      magic[4];                   /* 0x0000 "NVTX" */
    uint16_t  format_version_major;       /* 0x0004 */
    uint16_t  format_version_minor;       /* 0x0006 */
    uint16_t  header_size;                /* 0x0008 = 4096 */
    uint16_t  flags;                      /* 0x000A bit 0: dirty; bit 1: authenticated */
    uint8_t   architecture;               /* 0x000C */
    uint8_t   endianness;                 /* 0x000D */
    uint8_t   record_version;             /* 0x000E */
    uint8_t   reserved_h0;                /* 0x000F */
    uint64_t  creation_time_utc_us;       /* 0x0010 */
    uint64_t  modification_time_utc_us;   /* 0x0018 */
    uint8_t   log_uuid[16];               /* 0x0020 */
    uint8_t   boot_uuid[16];              /* 0x0030 */
    uint8_t   machine_uuid[16];           /* 0x0040 */
    uint64_t  global_sequence;            /* 0x0050 monotonic record ID */
    uint32_t  chunk_count;                /* 0x0058 number of chunks */
    uint32_t  total_record_count;         /* 0x005C across all chunks */
    uint32_t  first_chunk_offset;         /* 0x0060 offset of first chunk */
    uint32_t  last_chunk_offset;          /* 0x0064 offset of last chunk */
    uint32_t  file_size;                  /* 0x0068 total file size */
    uint32_t  registry_version;           /* 0x006C event-codes.csv version */
    uint32_t  header_checksum;            /* 0x0070 CRC32 over this header */
    uint8_t   reserved_before[12];        /* 0x0074 zeros */
    char      os_code[16];                /* 0x0080 OS identifier (e.g. "NEBBOOT", "NEB1PRO") */
    uint16_t  auth_algorithm;             /* 0x0090 1 = HMAC-SHA256 */
    uint16_t  auth_flags;                 /* 0x0092 bit 0 = header/chunk MACs present */
    uint8_t   auth_key_id[16];            /* 0x0094 SHA-256(key)[0..15] */
    uint8_t   auth_header_mac[32];        /* 0x00A4 HMAC over complete header with this field/CRC zero */
    uint8_t   reserved_after[56];         /* 0x00C4..0x00FF zeros */
    /* ---- Extended region (0x0100..0x0FFF) ---- */
    uint8_t   extended[3840];             /* 0x0100 v4 string pool + zero-filled capacity */
};

NVTX_STATIC_ASSERT_SIZE(struct nvtx_file_header, 4096);

/* ================================================================
 *  Chunk Header - 512 bytes (NVTX-native; not the Windows EVTX sub-header)
 *
 *  This layout is independently specified by NVTX and is not binary-compatible
 *  with Microsoft's EVTX container. Each chunk is a self-contained unit with:
 *    - Its own magic, sequence range, dirty flag
 *    - CRC32 over the header itself (bytes 508..511)
 *    - CRC32 over the records data area
 *    - Unique chunk UUID
 *
 *  Records are packed from offset 512 to the free-space boundary.
 *  Free-space records (0xDEADDEAD magic) fill gaps.
 * ================================================================ */

struct nvtx_chunk_header {
    /* ---- Sub-header 1 (0x0000..0x00FF) ---- */
    char      magic[4];                   /* 0x0000 "NvCk" */
    uint32_t  chunk_size;                 /* 0x0004 = 65536 */
    uint16_t  header_size;                /* 0x0008 = 512 */
    uint16_t  flags;                      /* 0x0008 bit 0: dirty */
    uint8_t   reserved_h0[4];             /* 0x000C..0x000F */
    uint64_t  first_record_id;            /* 0x0010 lowest record sequence */
    uint64_t  last_record_id;             /* 0x0018 highest record sequence */
    uint32_t  record_count;               /* 0x0020 valid records in chunk */
    uint32_t  records_data_size;          /* 0x0024 bytes used by records */
    uint32_t  records_crc32;              /* 0x0028 CRC32 over records area */
    uint32_t  header_crc32;               /* 0x002C CRC32 over this header */
    uint64_t  chunk_creation_utc_us;      /* 0x0030 */
    uint8_t   chunk_uuid[16];             /* 0x0038 unique per chunk */
    uint8_t   previous_mac[32];           /* 0x0048 previous committed chunk MAC (zero for first) */
    uint8_t   chunk_mac[32];              /* 0x0068 HMAC-SHA256 over chunk header + records */
    uint8_t   reserved1[120];             /* 0x0088..0x00FF zeros */
    /* ---- Sub-header 2 (0x0100..0x01FF) ---- */
    uint8_t   reserved2[256];             /* 0x0100..0x01FF zeros */
};

NVTX_STATIC_ASSERT_SIZE(struct nvtx_chunk_header, 512);

/* ================================================================
 *  Record - variable-length, up to 576 bytes on-disk (v4)
 *
 *  On-disk layout:
 *    [Header 64B] [Message 0..500B] [CRC32 4B] [Commit 4B] [Padding to 8B]
 *
 *  On disk, CRC32 + commit_marker are packed into message[msg_len..msg_len+7].
 *  The in-memory struct uses separate record_checksum/commit_marker fields.
 *
 *  The in-memory struct is the MAX size (576 bytes). The on-disk
 *  record_size field stores the actual aligned size for each record.
 *
 *  v4 replaces inline component/source/task strings with 1-byte indices
 *  into the file header string pool. Index 0 means "empty".
 *
 *  0x0000 char[4]     magic            "NvRc"
 *  0x0004 uint8_t     version          (4)
 *  0x0005 uint8_t     reserved0
 *  0x0006 uint16_t    record_size      actual on-disk size (aligned to 8, 72..576)
 *  0x0008 uint16_t    message_length   0..500
 *  0x000A uint64_t    timestamp_utc_us microseconds since Unix epoch
 *  0x0012 char[8]     event_code       (e.g. "BOOT0001")
 *  0x001A uint8_t     severity         (0=INFO, 1=WARN, 2=CRITICAL)
 *  0x001B uint8_t     failure          (0=false, 1=true)
 *  0x001C uint32_t    error_code       (0 = no error)
 *  0x0020 uint8_t     component_idx    index into string pool (0=empty)
 *  0x0021 uint8_t     source_idx       index into string pool (0=empty)
 *  0x0022 uint8_t     task_idx         index into string pool (0=empty)
 *  0x0023 uint8_t     reserved1        padding
 *  0x0024 uint32_t    pid
 *  0x0028 uint16_t    cpu_id
 *  0x002A uint8_t[16] boot_session_id
 *  0x003A uint32_t    sequence         monotonic record ID
 *  0x003E uint16_t    flags
 *  0x0040 char[500]   message          variable-length (0..500 bytes)
 *  0x0234 uint32_t    record_checksum  CRC32 of everything before this
 *  0x0238 char[4]     commit_marker    "NvDn"
 *  Total on-disk: ALIGN_UP(64 + message_length + 8, 8) bytes
 * ================================================================ */

struct nvtx_record {
    char      magic[4];              /* 0x0000 */
    uint8_t   version;               /* 0x0004 */
    uint8_t   reserved0;             /* 0x0005 */
    uint16_t  record_size;           /* 0x0006 actual on-disk size (aligned to 8) */
    uint16_t  message_length;        /* 0x0008 0..500 */
    uint64_t  timestamp_utc_us;      /* 0x000A */
    char      event_code[8];         /* 0x0012 */
    uint8_t   severity;              /* 0x001A */
    uint8_t   failure;               /* 0x001B */
    uint32_t  error_code;            /* 0x001C */
    uint8_t   component_idx;         /* 0x0020 index into string pool (0=empty) */
    uint8_t   source_idx;            /* 0x0021 index into string pool (0=empty) */
    uint8_t   task_idx;              /* 0x0022 index into string pool (0=empty) */
    uint8_t   reserved1;             /* 0x0023 padding */
    uint32_t  pid;                   /* 0x0024 */
    uint16_t  cpu_id;                /* 0x0028 */
    uint8_t   boot_session_id[16];   /* 0x002A */
    uint32_t  sequence;              /* 0x003A */
    uint16_t  flags;                 /* 0x003E */
    char      message[500];          /* 0x0040 variable-length */
    uint32_t  record_checksum;       /* 0x0234 CRC32 */
    char      commit_marker[4];      /* 0x0238 "NvDn" */
} __attribute__((packed));

/* No static assert for nvtx_record — it is variable-length on disk */

/* ================================================================
 *  Free-Space Record - 196 bytes
 *
 *  Used to fill gaps within a chunk when records are deleted.
 *  The magic is 0xDEADDEAD instead of "NvRc".
 * ================================================================ */

struct nvtx_free_record {
    char      magic[4];              /* 0x0000 = {0xDE, 0xAD, 0xDE, 0xAD} */
    uint32_t  free_size;             /* 0x0004 total size of this free block */
    uint8_t   padding[188];          /* 0x0008 zeros */
} __attribute__((packed));

NVTX_STATIC_ASSERT_SIZE(struct nvtx_free_record, 196);

/* ================================================================
 *  File Footer - 64 bytes
 * ================================================================ */

struct nvtx_file_footer {
    char      magic[4];                    /* 0x0000 "NvFt" */
    uint32_t  footer_size;                 /* 0x0004 = 64 */
    uint64_t  last_valid_record_id;        /* 0x0008 highest record ID in file */
    uint32_t  valid_record_count;          /* 0x0010 total valid records */
    uint32_t  highest_sequence;            /* 0x0014 */
    uint8_t   file_uuid[16];               /* 0x0018 same as header log_uuid */
    uint64_t  last_event_time_utc_us;      /* 0x0028 */
    uint32_t  footer_checksum;             /* 0x0030 CRC32 over this footer */
    char      commit_marker[4];            /* 0x0034 "NvFt" */
    uint8_t   reserved[8];                 /* 0x0038 zeros */
} __attribute__((packed));

NVTX_STATIC_ASSERT_SIZE(struct nvtx_file_footer, 64);

#endif /* NVTX_FORMAT_H */
