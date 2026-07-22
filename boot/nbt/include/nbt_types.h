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
 * 1.0
 */



/*
 * NBT Magic
 *
 * ASCII:
 * "NBT\0"
 */
#define NBT_MAGIC 0x0042544E



/*
 * NBT Format Version
 */
#define NBT_VERSION_MAJOR 1
#define NBT_VERSION_MINOR 0



/*
 * Maximum supported boot entries
 */
#define NBT_MAX_ENTRIES 64



/*
 * Fixed string sizes
 */
#define NBT_NAME_LENGTH 64
#define NBT_PATH_LENGTH 256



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
     * Reserved for future extensions
     */
    uint8_t reserved[32];


} NBT_HEADER;




/*
 * Boot Entry Flags
 */
typedef enum
{

    NBT_ENTRY_ACTIVE   = 0x01,

    NBT_ENTRY_DEFAULT  = 0x02,

    NBT_ENTRY_RECOVERY = 0x04,

    NBT_ENTRY_DEBUG    = 0x08


} NBT_ENTRY_FLAGS;




/*
 * Boot Entry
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
     * Display name
     */
    char name[NBT_NAME_LENGTH];



    /*
     * Kernel path
     */
    char kernel_path[NBT_PATH_LENGTH];



    /*
     * Runtime path
     */
    char runtime_path[NBT_PATH_LENGTH];



    /*
     * Reserved extension area
     */
    uint8_t reserved[64];


} NBT_ENTRY;




/*
 * In-memory NBT table
 *
 * This is NOT the exact
 * serialized file layout.
 *
 * Writer only serializes
 * header + used entries.
 */
typedef struct
{

    NBT_HEADER header;


    NBT_ENTRY entries[NBT_MAX_ENTRIES];


} NBT_TABLE;



#endif
