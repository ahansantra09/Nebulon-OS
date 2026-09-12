#ifndef NEBULON_NBT_TYPES_H
#define NEBULON_NBT_TYPES_H


#include <stdint.h>
#include <stddef.h>


/*
 * Nebulon Boot Table
 *
 * File Format:
 * .nbt
 *
 * Specification:
 * Phase 1.58 Boot Architecture
 *
 * Internal Format Version:
 * 2.0
 */


/*
 * NBT Magic
 *
 * ASCII:
 * "NBTT"
 */
#define NBT_MAGIC 0x5454424E



/*
 * NBT Format Version
 */
#define NBT_VERSION_MAJOR 2
#define NBT_VERSION_MINOR 1



/*
 * Maximum supported boot entries
 */
#define NBT_MAX_ENTRIES 64



/*
 * Fixed string sizes
 * (kept for compatibility)
 */
#define NBT_NAME_LENGTH 64
#define NBT_PATH_LENGTH 256



/*
 * String table limits
 */
#define NBT_MAX_STRING_SIZE 4096



/*
 * Section sizes
 */
#define NBT_METADATA_SIZE 256
#define NBT_SECURITY_SIZE 512



/*
 * GUID Identifier
 *
 * Used for stable boot entry identity.
 */
typedef struct
{

    uint8_t data[16];

} NBT_GUID;



/*
 * NBT Header
 *
 * Located at offset 0
 * of every .nbt file.
 *
 * Total size: 96 bytes
 */
typedef struct
{

    /*
     * File identifier
     */
    uint32_t magic;


    /*
     * Format version
     */
    uint16_t version_major;

    uint16_t version_minor;


    /*
     * Header size
     */
    uint32_t header_size;


    /*
     * Number of valid entries
     */
    uint32_t entry_count;


    /*
     * Total serialized size
     */
    uint64_t table_size;


    /*
     * File-level flags
     */
    uint64_t flags;


    /*
     * File unique identifier
     */
    uint8_t file_uuid[16];


    /*
     * Offset to string table
     * from start of file
     */
    uint64_t string_table_offset;


    /*
     * Size of string table in bytes
     */
    uint32_t string_table_size;


    /*
     * Reserved for future extensions
     */
    uint8_t reserved[8];


} NBT_HEADER;



/*
 * File-level header flags
 */
#define NBT_FLAG_SIGNED     (1ULL << 0)
#define NBT_FLAG_ENCRYPTED  (1ULL << 1)
#define NBT_FLAG_RECOVERY   (1ULL << 2)
#define NBT_FLAG_ENTERPRISE (1ULL << 3)



/*
 * NBT Metadata Block
 *
 * Fixed size: 256 bytes
 * Stored after header.
 */
typedef struct
{

    /*
     * Creation timestamp
     */
    uint64_t creation_time;


    /*
     * Last modification timestamp
     */
    uint64_t modification_time;


    /*
     * Creator identifier
     */
    uint32_t creator_id;


    /*
     * Minimum required NBM version
     */
    uint16_t nbm_version_major;

    uint16_t nbm_version_minor;


    /*
     * Required feature flags
     */
    uint64_t required_features;


    /*
     * Reserved for future extensions
     */
    uint8_t reserved[224];


} NBT_METADATA;



/*
 * Boot Entry Flags
 */
typedef enum
{

    NBT_ENTRY_ACTIVE   = 0x01,

    NBT_ENTRY_DEFAULT  = 0x02,

    NBT_ENTRY_RECOVERY = 0x04


} NBT_ENTRY_FLAGS;



/*
 * Boot Entry
 *
 * Strings are stored in the
 * string table and referenced
 * by offset + length.
 */
typedef struct
{

    /*
     * Unique identifier
     */
    NBT_GUID id;


    /*
     * Entry state flags
     */
    uint32_t flags;


    /*
     * Boot priority
     *
     * -1 = recovery / not active
     *  0 = normal
     *  1 = default boot target
     */
    int32_t priority;


    /*
     * Display name reference
     * in string table
     */
    uint32_t name_offset;

    uint32_t name_length;


    /*
     * NBM path reference
     * in string table
     */
    uint32_t path_offset;

    uint32_t path_length;


    /*
     * Reserved extension area
     */
    uint8_t reserved[312];


} NBT_ENTRY;



/*
 * NBT Security Block
 *
 * Fixed size: 512 bytes
 * Stored at end of file.
 */
typedef struct
{

    /*
     * CRC32 checksum over
     * header + metadata + entries + string table
     */
    uint32_t checksum;


    /*
     * Digital signature
     * (NXCRYPT)
     */
    uint8_t signature[256];


    /*
     * Reserved for future extensions
     */
    uint8_t reserved[252];


} NBT_SECURITY;



/*
 * String Table
 *
 * Variable size.
 * Stores all strings used
 * by boot entries.
 */
typedef struct
{

    /*
     * String data buffer
     */
    char *data;


    /*
     * Current used size
     */
    uint32_t size;


    /*
     * Allocated capacity
     */
    uint32_t capacity;


} STRING_TABLE;



/*
 * In-memory NBT table
 *
 * This is NOT the exact
 * serialized file layout.
 *
 * Writer serializes:
 * header + metadata + entries + string table + security
 */
typedef struct
{

    NBT_HEADER header;


    NBT_METADATA metadata;


    NBT_ENTRY entries[NBT_MAX_ENTRIES];


} NBT_TABLE;



#endif
