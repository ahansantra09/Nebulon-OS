/*
 * ncfg_types.h - Nebulon Configuration Format Type Definitions
 *
 * Defines the binary .ncfg file format for storing key-value configuration
 * data. Converts from human-readable .ini format to a compact binary layout.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#ifndef NEBULON_NCFG_TYPES_H
#define NEBULON_NCFG_TYPES_H

#include <stdint.h>

/* ================================================================
 * FORMAT CONSTANTS
 * ================================================================ */

#define NCFG_MAGIC              0x4647434E  /* "NCFG" */
#define NCFG_VERSION_MAJOR      1
#define NCFG_VERSION_MINOR      1
#define NCFG_HEADER_SIZE        64
#define NCFG_SECTION_SIZE       16
#define NCFG_KEY_SIZE           16
#define NCFG_SECURITY_SIZE      256
#define NCFG_MAX_SECTIONS       64
#define NCFG_MAX_KEYS_PER_SECTION   128
#define NCFG_MAX_STRING_LENGTH  1024

/* ================================================================
 * VALUE TYPES
 * ================================================================ */

typedef enum NCFG_VALUE_TYPE
{
    NCFG_VALUE_STRING      = 0,
    NCFG_VALUE_INTEGER     = 1,
    NCFG_VALUE_BOOLEAN     = 2,
    NCFG_VALUE_FLOAT       = 3,
    NCFG_VALUE_HEX         = 4,
    NCFG_VALUE_PATH        = 5

} NCFG_VALUE_TYPE;

/* ================================================================
 * FLAGS
 * ================================================================ */

#define NCFG_FLAG_READONLY     0x00000001
#define NCFG_FLAG_ENCRYPTED    0x00000002
#define NCFG_FLAG_SIGNED       0x00000004
#define NCFG_FLAG_DEFAULT      0x00000008

/* Key flags (NCFG_KEY.flags) */
#define NCFG_KEY_REQUIRED      0x0001  /* key must be present       */
#define NCFG_KEY_MUTABLE       0x0002  /* runtime-writable key      */
#define NCFG_KEY_ENCRYPTED     0x0004  /* value is encrypted        */

/* ================================================================
 * BINARY FILE LAYOUT
 *
 * On-disk format:
 *   NCFG_HEADER           (64 bytes)
 *   NCFG_SECTION[N]       (16 bytes each)
 *   NCFG_KEY[M]           (16 bytes each, across all sections)
 *   String Blob           (variable, all referenced strings)
 *   NCFG_SECURITY         (256 bytes)
 *   NEB_SIG_BLOCK         (160 bytes, appended by ncfg-sign)
 *
 * The signature block is external (appended at EOF); it signs
 * [0..mutable_offset), or [0..security_offset) when
 * mutable_offset == 0.  Strings of NCFG_KEY_MUTABLE keys are
 * emitted at the tail of the string blob so the mutable region
 * [mutable_offset..security_offset) is CRC32-only.
 * ================================================================ */

#pragma pack(push, 1)

/*
 * NCFG_HEADER - File header
 *
 * Identifies the file and provides offsets to all sections.
 */
typedef struct NCFG_HEADER
{
    /* Magic number: 0x4647434E ("NCFG") */
    uint32_t magic;

    /* Format version (major.minor) */
    uint16_t version_major;
    uint16_t version_minor;

    /* Total file size in bytes */
    uint32_t file_size;

    /* Number of sections */
    uint32_t section_count;

    /* Total number of keys across all sections */
    uint32_t key_count;

    /* Offset to section table from start of file */
    uint32_t section_offset;

    /* Offset to key table from start of file */
    uint32_t key_offset;

    /* Offset to string blob from start of file */
    uint32_t string_offset;

    /* Total size of string blob in bytes */
    uint32_t string_size;

    /* Offset to security block from start of file */
    uint32_t security_offset;

    /* Offset to mutable region from start of file.
     * If 0, the entire file before security_offset is signed.
     * If > 0, signature covers [0..mutable_offset) and
     * mutable region [mutable_offset..security_offset) is CRC32-only. */
    uint32_t mutable_offset;

    /* File-level flags */
    uint32_t flags;

    /* Reserved for future use */
    uint8_t reserved[16];

} NCFG_HEADER;


/*
 * NCFG_SECTION - Section descriptor
 *
 * Represents an [section] from the .ini file.
 */
typedef struct NCFG_SECTION
{
    /* Section name: offset into string blob */
    uint32_t name_offset;

    /* Section name length in bytes (excluding null) */
    uint16_t name_length;

    /* Number of keys in this section */
    uint16_t key_count;

    /* Index of first key in the global key table */
    uint32_t key_start_index;

    /* Reserved for future use */
    uint8_t reserved[4];

} NCFG_SECTION;


/*
 * NCFG_KEY - Key-value pair descriptor
 *
 * Represents a key = value line from the .ini file.
 */
typedef struct NCFG_KEY
{
    /* Key name: offset into string blob */
    uint32_t key_offset;

    /* Key name length in bytes (excluding null) */
    uint16_t key_length;

    /* Value type */
    uint16_t value_type;

    /* Value: offset into string blob */
    uint32_t value_offset;

    /* Value length in bytes (excluding null) */
    uint16_t value_length;

    /* Key flags: NCFG_KEY_REQUIRED / NCFG_KEY_MUTABLE /
     * NCFG_KEY_ENCRYPTED.  NCFG_KEY_MUTABLE keys must have their
     * strings inside the mutable region (see NCFG_HEADER.mutable_offset) */
    uint16_t flags;

} NCFG_KEY;


/*
 * NCFG_SECURITY - Security and integrity block
 *
 * Contains CRC32 checksum and signature placeholder.
 */
typedef struct NCFG_SECURITY
{
    /* CRC32 checksum of entire file (excluding this block) */
    uint32_t checksum;

    /* Signature algorithm (3 = Ed25519) */
    uint32_t signature_algorithm;

    /* Ed25519 signature (64 bytes) */
    uint8_t signature[64];

    /* Key ID: first 8 bytes of SHA-256(pubkey) */
    uint8_t key_id[8];

    /* Security version (anti-rollback) */
    uint16_t security_version;

    /* Reserved for future use */
    uint8_t reserved[174];

} NCFG_SECURITY;

#pragma pack(pop)


/* ================================================================
 * STRING BLOB STRUCTURE
 *
 * All strings are stored contiguously. Sections and keys reference
 * strings by (offset, length) pairs. Strings are NOT null-terminated
 * in the blob; the length field determines the string boundary.
 * ================================================================ */

typedef struct NCFG_STRING_REF
{
    /* Offset into string blob */
    uint32_t offset;

    /* Length in bytes */
    uint16_t length;

} NCFG_STRING_REF;


/* ================================================================
 * IN-MEMORY REPRESENTATION
 *
 * Used by the library for manipulation. NOT the on-disk format.
 * ================================================================ */

typedef struct NCFG_ENTRY
{
    /* Key name (dynamically allocated) */
    char *key;

    /* Value (dynamically allocated) */
    char *value;

    /* Value type */
    uint16_t value_type;

    /* Key length */
    uint16_t key_length;

    /* Value length */
    uint16_t value_length;

    /* Key flags (same bits as NCFG_KEY.flags; NCFG_KEY_MUTABLE keys
     * are emitted at the tail of the string blob) */
    uint16_t flags;

} NCFG_ENTRY;


typedef struct NCFG_SECTION_DATA
{
    /* Section name (dynamically allocated) */
    char *name;

    /* Section name length */
    uint16_t name_length;

    /* Number of entries */
    uint32_t entry_count;

    /* Index of first key in the global key table */
    uint32_t key_start_index;

    /* Entries array (dynamically allocated) */
    NCFG_ENTRY *entries;

    /* Reserved */
    uint8_t reserved[4];

} NCFG_SECTION_DATA;


typedef struct NCFG_TABLE
{
    /* File header */
    NCFG_HEADER header;

    /* Sections array */
    NCFG_SECTION_DATA sections[NCFG_MAX_SECTIONS];

    /* Number of sections */
    uint32_t section_count;

    /* Total number of keys */
    uint32_t key_count;

} NCFG_TABLE;


#endif /* NEBULON_NCFG_TYPES_H */
