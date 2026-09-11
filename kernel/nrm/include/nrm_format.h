/*
 * ============================================================
 * NRM (Nebulon Relocatable Module) Format - On-Disk Structures
 *
 * This header defines the on-disk format of NRM files:
 * the import table, export table, dependency table, metadata,
 * and the overall binary layout.
 *
 * Binary Layout:
 * +---------------------------+
 * | NRM_HEADER                |  (at offset 0)
 * +---------------------------+
 * | Section Table             |
 * +---------------------------+
 * | Relocation Table          |
 * +---------------------------+
 * | Import Table              |
 * +---------------------------+
 * | Export Table              |
 * +---------------------------+
 * | Dependency Table          |
 * +---------------------------+
 * | Metadata (optional)       |
 * +---------------------------+
 * | Signature (optional)      |
 * +---------------------------+
 * | Section Data              |  (aligned to 4096 bytes)
 * +---------------------------+
 *
 * Specification: NRM v1.0
 * ============================================================
 */

#ifndef NRM_FORMAT_H
#define NRM_FORMAT_H

#include "nrm_types.h"

/*
 * Alignment constants
 */
#define NRM_FILE_ALIGNMENT          4096
#define NRM_SECTION_ALIGNMENT       4096

/*
 * NRM Header (placed at offset 0 of the file)
 */
typedef struct {
    uint32_t    magic;                          /* NRM_MAGIC (0x304D524E) */
    uint16_t    version_major;                  /* NRM_VERSION_MAJOR (1) */
    uint16_t    version_minor;                  /* NRM_VERSION_MINOR (0) */
    uint16_t    architecture;                   /* NRM_ARCHITECTURE */
    uint16_t    module_type;                    /* NRM_MODULE_TYPE */
    uint32_t    flags;                          /* NRM_MODULE_FLAGS bitmask */

    uint64_t    image_size;                     /* Total NRM file size */

    uint64_t    preferred_base;                 /* Preferred load address (0 = any) */
    uint64_t    init_offset;                    /* Offset to init function (0 = none) */
    uint64_t    fini_offset;                    /* Offset to fini function (0 = none) */

    uint32_t    section_count;                  /* Number of sections */
    uint32_t    relocation_count;               /* Number of relocations */
    uint32_t    import_count;                   /* Number of imports */
    uint32_t    export_count;                   /* Number of exports */
    uint32_t    dependency_count;               /* Number of dependencies */

    uint64_t    section_table_offset;           /* File offset of section table */
    uint64_t    relocation_table_offset;        /* File offset of relocation table */
    uint64_t    import_table_offset;            /* File offset of import table */
    uint64_t    export_table_offset;            /* File offset of export table */
    uint64_t    dependency_table_offset;        /* File offset of dependency table */
    uint64_t    metadata_offset;                /* File offset of metadata (0 = none) */
    uint64_t    signature_offset;               /* File offset of signature (0 = none) */

    uint64_t    checksum;                       /* CRC64 checksum (0 = unchecked) */
    NRM_UUID    module_id;                      /* 16-byte module UUID */

    uint8_t     reserved[64];                   /* Reserved for future use */
} NRM_HEADER;

/*
 * Import entry
 *
 * Describes a symbol that this module needs from another module.
 * The library name identifies the source module; the symbol name
 * identifies the specific function/data to import.
 *
 * At load time, the loader resolves each import to an address
 * and patches the image at patch_offset.
 */
typedef struct {
    char        library[NRM_NAME_LENGTH];       /* Source module name */
    char        symbol[NRM_NAME_LENGTH];        /* Symbol name */
    uint64_t    patch_offset;                   /* Offset in image to patch with address */
    uint32_t    patch_size;                     /* Size of the patch (4 or 8 bytes) */
    uint32_t    reserved;                       /* Reserved, must be 0 */
} NRM_IMPORT;

/*
 * Export entry
 *
 * Describes a symbol that this module provides to other modules.
 * The address is relative to the module's base address (0 = offset
 * within the loaded image).
 */
typedef struct {
    char        symbol[NRM_NAME_LENGTH];        /* Symbol name */
    uint64_t    address;                        /* Virtual address (relative to base) */
    uint64_t    size;                           /* Symbol size (0 = unknown) */
    uint32_t    section_index;                  /* Section containing the symbol */
    uint32_t    flags;                          /* Export flags (reserved) */
} NRM_EXPORT;

/*
 * Dependency entry
 *
 * Lists a module that must be loaded before this one can be used.
 * This is a declaration of load-order dependency, not an import.
 */
typedef struct {
    char        name[NRM_NAME_LENGTH];          /* Required module name */
    uint32_t    version_major;                  /* Minimum major version (0 = any) */
    uint32_t    version_minor;                  /* Minimum minor version (0 = any) */
} NRM_DEPENDENCY;

/*
 * NRM metadata (504 bytes, optional)
 *
 * Human-readable build information embedded in the module.
 */
typedef struct {
    char        module_name[NRM_NAME_LENGTH];   /* Module name */
    char        module_version[32];             /* Version string */
    char        author[64];                     /* Author name */
    char        description[128];               /* Module description */
    char        compiler[64];                   /* Compiler used */
    char        build_date[32];                 /* Build date */
    char        build_time[32];                 /* Build time */
    char        target_os[32];                  /* Target OS name */
    uint8_t     reserved[128];                  /* Reserved */
} NRM_METADATA;

/*
 * NRM signature (optional)
 */
typedef struct {
    uint32_t    algorithm;                      /* Signature algorithm */
    uint32_t    signature_size;                 /* Actual signature length */
    uint8_t     signature[512];                 /* Signature data */
} NRM_SIGNATURE;

/*
 * Signature algorithms
 */
typedef enum {
    NRM_SIGNATURE_NONE       = 0,
    NRM_SIGNATURE_SHA256     = 1,
    NRM_SIGNATURE_SHA512     = 2,
    NRM_SIGNATURE_ED25519    = 3,
    NRM_SIGNATURE_RSA4096    = 4
} NRM_SIGNATURE_ALGORITHM;

#endif /* NRM_FORMAT_H */
