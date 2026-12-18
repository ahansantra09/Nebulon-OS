/**
 * nbdrv_format.h - Nebulon Driver Binary Format v2.0
 *
 * PE-grade driver format comparable to Windows .sys files.
 * Features: structured headers, section table, import/export tables,
 * resource directory, debug directory, relocations, CRC32 integrity.
 */

#ifndef NBDRV_FORMAT_H
#define NBDRV_FORMAT_H

#include <stdint.h>

/* ================================================================
 *  Magic & Version
 * ================================================================ */

#define NBDRV_MAGIC             0x5644424E  /* "NBdv" in little-endian */
#define NBDRV_MAGIC_STR         "NBdv"
#define NBDRV_FORMAT_VERSION_MAJOR  2
#define NBDRV_FORMAT_VERSION_MINOR  0

/* ================================================================
 *  Machine Types
 * ================================================================ */

#define NBDRV_MACHINE_X86       0x014C
#define NBDRV_MACHINE_X86_64    0x8664
#define NBDRV_MACHINE_ARM       0x01C0
#define NBDRV_MACHINE_ARM64     0xAA64

/* ================================================================
 *  Section Flags
 * ================================================================ */

#define NBDRV_SEC_CODE          0x00000020
#define NBDRV_SEC_INITIALIZED   0x00000040
#define NBDRV_SEC_UNINITIALIZED 0x00000080
#define NBDRV_SEC_READ          0x40000000
#define NBDRV_SEC_WRITE         0x80000000
#define NBDRV_SEC_EXECUTE       0x20000000
#define NBDRV_SEC_DISCARDABLE   0x02000000
#define NBDRV_SEC_NOT_CACHED    0x04000000
#define NBDRV_SEC_NOT_PAGED     0x08000000
#define NBDRV_SEC_SHARED        0x10000000

/* ================================================================
 *  Import Flags
 * ================================================================ */

#define NBDRV_IMPORT_ORDINAL    0x0001
#define NBDRV_IMPORT_HINT       0x0002

/* ================================================================
 *  Debug Types
 * ================================================================ */

#define NBDRV_DEBUG_UNKNOWN       0
#define NBDRV_DEBUG_COFF          1
#define NBDRV_DEBUG_CODEVIEW      2
#define NBDRV_DEBUG_FPO           3
#define NBDRV_DEBUG_MISC          4

/* ================================================================
 *  Resource Types
 * ================================================================ */

#define NBDRV_RESOURCE_VERSION     1
#define NBDRV_RESOURCE_MANIFEST    2
#define NBDRV_RESOURCE_ICON        3
#define NBDRV_RESOURCE_STRING      4
#define NBDRV_RESOURCE_BINARY      5

/* ================================================================
 *  Driver Flags
 * ================================================================ */

#define NBDRV_FLAG_KERNEL_MODE     0x0001
#define NBDRV_FLAG_PNP             0x0002
#define NBDRV_FLAG_POWER_MGMT      0x0004
#define NBDRV_FLAG_DYNAMIC_UNLOAD  0x0008
#define NBDRV_FLAG_LEGACY          0x0010
#define NBDRV_FLAG_BOOT_DRIVER     0x0020
#define NBDRV_FLAG_SYSTEM_DRIVER   0x0040
#define NBDRV_FLAG_AUTO_START      0x0080

/* ================================================================
 *  Limits
 * ================================================================ */

#define NBDRV_MAX_NAME            64
#define NBDRV_MAX_DESCRIPTION     128
#define NBDRV_MAX_SECTIONS        16
#define NBDRV_MAX_SECTION_NAME    8
#define NBDRV_MAX_DEPENDENCIES    8

/* ================================================================
 *  Relocation Types
 * ================================================================ */

#define NBDRV_REL_BASE_LOW       0x0000
#define NBDRV_REL_BASE_HIGH      0x0001
#define NBDRV_REL_ADDR32NB       0x0002
#define NBDRV_REL_BASE_ABS       0x0003

/* ================================================================
 *  FILE HEADER  (128 bytes)
 * ================================================================ */

#pragma pack(push, 1)

typedef struct _NBDRV_FILE_HEADER {
    /* [0..15] Signature & version */
    uint32_t    magic;                      /*  0: NBDRV_MAGIC */
    uint16_t    format_version_major;       /*  4: format major */
    uint16_t    format_version_minor;       /*  6: format minor */
    uint16_t    header_size;                /*  8: sizeof(this) = 128 */
    uint16_t    machine;                    /* 10: target machine */
    uint16_t    num_sections;               /* 12: section count */
    uint16_t    flags;                      /* 14: driver flags */

    /* [16..31] Counts & ABI */
    uint32_t    num_imports;                /* 16: import DLL count */
    uint32_t    num_import_functions;       /* 20: total imported functions */
    uint32_t    num_exports;                /* 24: export count */
    uint32_t    num_resources;              /* 28: resource count */

    /* [32..47] Timestamps & identity */
    uint64_t    timestamp;                  /* 32: creation time (epoch) */
    uint32_t    driver_id;                  /* 40: unique driver ID */
    uint32_t    num_relocations;            /* 44: total relocations */

    /* [48..63] Layout offsets */
    uint32_t    section_table_offset;       /* 48 */
    uint32_t    section_table_size;         /* 52 */
    uint32_t    import_directory_offset;    /* 56 */
    uint32_t    import_directory_size;      /* 60 */

    /* [64..79] More layout offsets */
    uint32_t    export_directory_offset;    /* 64 */
    uint32_t    export_directory_size;      /* 68 */
    uint32_t    debug_directory_offset;     /* 72 */
    uint32_t    debug_directory_size;       /* 76 */

    /* [80..95] More layout offsets */
    uint32_t    resource_directory_offset;  /* 80 */
    uint32_t    resource_directory_size;    /* 84 */
    uint32_t    relocation_table_offset;    /* 88 */
    uint32_t    relocation_table_size;      /* 92 */

    /* [96..111] Entry point & integrity */
    uint32_t    entry_point_rva;            /* 96 */
    uint32_t    info_block_rva;             /* 100: RVA of NBDRV_INFO_BLOCK */
    uint64_t    file_size;                  /* 104: total file size */

    /* [112..127] Checksum & reserved */
    uint32_t    checksum;                   /* 112: CRC32 (excludes this field) */
    uint32_t    checksum_size;              /* 116: size covered by checksum */
    uint8_t     reserved[8];                /* 120: must be zero */
} NBDRV_FILE_HEADER;

/* Verify: 128 bytes */
typedef char _sizeof_file_header[
    (sizeof(NBDRV_FILE_HEADER) == 128) ? 1 : -1
];

/* ================================================================
 *  SECTION TABLE ENTRY  (64 bytes)
 * ================================================================ */

typedef struct _NBDRV_SECTION_ENTRY {
    char        name[NBDRV_MAX_SECTION_NAME]; /*  0: null-padded */
    uint32_t    virtual_size;               /*  8: loaded size */
    uint32_t    virtual_address;            /* 12: RVA */
    uint32_t    raw_data_size;              /* 16: file data size */
    uint32_t    raw_data_offset;            /* 20: file offset */
    uint32_t    relocations_offset;         /* 24: relocs file offset */
    uint32_t    num_relocations;            /* 28: reloc count */
    uint32_t    characteristics;            /* 32: flags */
    uint32_t    reserved[7];                /* 36..63 */
} NBDRV_SECTION_ENTRY;

typedef char _sizeof_section_entry[
    (sizeof(NBDRV_SECTION_ENTRY) == 64) ? 1 : -1
];

/* ================================================================
 *  IMPORT DIRECTORY ENTRY  (128 bytes)
 * ================================================================ */

typedef struct _NBDRV_IMPORT_ENTRY {
    char        dll_name[64];               /*  0: null-padded */
    uint32_t    num_functions;              /* 64: function count */
    uint32_t    first_thunk_rva;           /* 68: IAT RVA */
    uint32_t    original_first_thunk_rva;  /* 72: ILT RVA */
    uint32_t    hint_name_rva;             /* 76: hint/name table RVA */
    uint32_t    name_rva;                  /* 80: DLL name string RVA */
    uint32_t    functions_rva;             /* 84: RVA of function entries array */
    uint8_t     reserved[40];              /* 88..127 */
} NBDRV_IMPORT_ENTRY;

typedef char _sizeof_import_entry[
    (sizeof(NBDRV_IMPORT_ENTRY) == 128) ? 1 : -1
];

/* ================================================================
 *  IMPORT FUNCTION ENTRY  (64 bytes)
 * ================================================================ */

typedef struct _NBDRV_IMPORT_FUNCTION {
    char        name[48];                   /*  0: null-padded */
    uint16_t    ordinal;                    /* 48: ordinal (0 = by name) */
    uint16_t    hint;                       /* 50: hint index */
    uint32_t    flags;                      /* 52: NBDRV_IMPORT_* */
    uint32_t    thunk_rva;                  /* 56: IAT thunk RVA */
    uint32_t    reserved;                   /* 60 */
} NBDRV_IMPORT_FUNCTION;

typedef char _sizeof_import_function[
    (sizeof(NBDRV_IMPORT_FUNCTION) == 64) ? 1 : -1
];

/* ================================================================
 *  EXPORT DIRECTORY ENTRY  (64 bytes)
 * ================================================================ */

typedef struct _NBDRV_EXPORT_ENTRY {
    char        name[48];                   /*  0: null-padded */
    uint16_t    ordinal;                    /* 48: ordinal */
    uint16_t    reserved1;                  /* 50 */
    uint32_t    rva;                        /* 52: function RVA */
    uint32_t    characteristics;            /* 56: flags */
    uint32_t    forwarded_rva;              /* 60: forwarding string RVA */
} NBDRV_EXPORT_ENTRY;

typedef char _sizeof_export_entry[
    (sizeof(NBDRV_EXPORT_ENTRY) == 64) ? 1 : -1
];

/* ================================================================
 *  DEBUG DIRECTORY ENTRY  (32 bytes)
 * ================================================================ */

typedef struct _NBDRV_DEBUG_ENTRY {
    uint32_t    type;                       /*  0: NBDRV_DEBUG_* */
    uint32_t    time_date_stamp;            /*  4: timestamp */
    uint16_t    major_version;              /*  8 */
    uint16_t    minor_version;              /* 10 */
    uint32_t    data_rva;                   /* 12: debug data RVA */
    uint32_t    data_size;                  /* 16: debug data size */
    uint32_t    address_of_raw_data;        /* 20: file offset */
    uint32_t    reserved;                   /* 24 */
} NBDRV_DEBUG_ENTRY;

typedef char _sizeof_debug_entry[
    (sizeof(NBDRV_DEBUG_ENTRY) == 28) ? 1 : -1
];

/* ================================================================
 *  RESOURCE DIRECTORY ENTRY  (64 bytes)
 * ================================================================ */

typedef struct _NBDRV_RESOURCE_ENTRY {
    uint32_t    type;                       /*  0: NBDRV_RESOURCE_* */
    char        name[48];                   /*  4: null-padded */
    uint32_t    data_rva;                   /* 52 */
    uint32_t    data_size;                  /* 56 */
    uint32_t    language_id;                /* 60: 0 = neutral */
} NBDRV_RESOURCE_ENTRY;

typedef char _sizeof_resource_entry[
    (sizeof(NBDRV_RESOURCE_ENTRY) == 64) ? 1 : -1
];

/* ================================================================
 *  RELOCATION ENTRY  (8 bytes)
 * ================================================================ */

typedef struct _NBDRV_RELOCATION_ENTRY {
    uint32_t    rva;                        /*  0: RVA to fixup */
    uint16_t    type;                       /*  4: NBDRV_REL_* */
    uint16_t    reserved;                   /*  6 */
} NBDRV_RELOCATION_ENTRY;

typedef char _sizeof_relocation_entry[
    (sizeof(NBDRV_RELOCATION_ENTRY) == 8) ? 1 : -1
];

/* ================================================================
 *  DRIVER INFO BLOCK  (embedded in .rdata)
 * ================================================================ */

#define NBDRV_INFO_MAGIC  0x494E4244  /* "DBNI" */

typedef struct _NBDRV_INFO_BLOCK {
    uint32_t    magic;                      /*  0: NBDRV_INFO_MAGIC */
    uint32_t    size;                       /*  4: sizeof(this) */
    char        driver_name[64];            /*  8 */
    uint32_t    version_major;              /* 72 */
    uint32_t    version_minor;              /* 76 */
    uint32_t    version_patch;              /* 80 */
    char        vendor[64];                 /* 84 */
    char        description[128];           /* 148 */
    uint32_t    abi_version_major;          /* 276 */
    uint32_t    abi_version_minor;          /* 280 */
    char        dependencies[8][64];        /* 284: dependency names */
    uint32_t    dependency_count;           /* 796 */
    uint32_t    flags;                      /* 800 */
    uint32_t    checksum;                   /* 804 */
    uint8_t     reserved[24];               /* 808 */
} NBDRV_INFO_BLOCK;

#pragma pack(pop)

/* ================================================================
 *  Helper Macros
 * ================================================================ */

#define NBDRV_ALIGN_UP(val, align)  (((val) + ((align) - 1)) & ~((align) - 1))
#define NBDRV_ALIGN_16(val)         NBDRV_ALIGN_UP(val, 16)
#define NBDRV_ALIGN_512(val)        NBDRV_ALIGN_UP(val, 512)
#define NBDRV_ALIGN_4096(val)       NBDRV_ALIGN_UP(val, 4096)

#define NBDRV_MAKE_VERSION(maj, min, pat) \
    (((maj) << 16) | ((min) << 8) | (pat))

#define NBDRV_VERSION_MAJOR(v)  (((v) >> 16) & 0xFF)
#define NBDRV_VERSION_MINOR(v)  (((v) >> 8) & 0xFF)
#define NBDRV_VERSION_PATCH(v)  ((v) & 0xFF)

#endif /* NBDRV_FORMAT_H */
