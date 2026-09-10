/*
 * nxfs_types.h - Common type definitions for NXFS
 */

#ifndef NXFS_TYPES_H
#define NXFS_TYPES_H

#include <stdint.h>
#include <stddef.h>

/* Boolean */
typedef int nxfs_bool_t;
#define NXFS_TRUE   1
#define NXFS_FALSE  0

/* Status codes */
typedef enum {
    NXFS_OK                    = 0,
    NXFS_ERR_IO                = -1,
    NXFS_ERR_NOMEM             = -2,
    NXFS_ERR_INVAL             = -3,
    NXFS_ERR_NOTFOUND          = -4,
    NXFS_ERR_EXISTS            = -5,
    NXFS_ERR_NOTDIR            = -6,
    NXFS_ERR_ISDIR             = -7,
    NXFS_ERR_NOTEMPTY          = -8,
    NXFS_ERR_NOSPACE           = -9,
    NXFS_ERR_CORRUPT           = -10,
    NXFS_ERR_BADMAGIC          = -11,
    NXFS_ERR_BADVERSION        = -12,
    NXFS_ERR_BADCHECKSUM       = -13,
    NXFS_ERR_JOURNAL           = -14,
    NXFS_ERR_QUOTA             = -15,
    NXFS_ERR_PERMISSION        = -16,
    NXFS_ERR_NOTSUPPORTED      = -17,
    NXFS_ERR_BUSY              = -18,
    NXFS_ERR_TIMEOUT           = -19,
    NXFS_ERR_NOSUCHDEVICE      = -20,
    NXFS_ERR_BUFFER_TOO_SMALL  = -21,
    NXFS_ERR_NOTMOUNTED        = -22
} nxfs_status_t;

/* On-disk sector/cluster addressing */
typedef uint64_t nxfs_lba_t;      /* Logical Block Address */
typedef uint64_t nxfs_cluster_t;  /* Cluster number */
typedef uint64_t nxfs_inode_t;    /* Inode / MFT record number */
typedef uint64_t nxfs_seq_t;      /* Sequence number */
typedef uint64_t nxfs_txid_t;     /* Transaction ID */

/* UUID */
typedef struct {
    uint8_t bytes[16];
} nxfs_uuid_t;

/* Timestamp (100-ns intervals since 1601-01-01, like NTFS) */
typedef uint64_t nxfs_timestamp_t;

/* Size types */
typedef uint64_t nxfs_size_t;
typedef int64_t  nxfs_ssize_t;

/* Alignment */
#define NXFS_SECTOR_SIZE        512
#define NXFS_CLUSTER_SIZE       4096
#define NXFS_SECTORS_PER_CLUSTER (NXFS_CLUSTER_SIZE / NXFS_SECTOR_SIZE)
#define NXFS_MAX_PATH           4096
#define NXFS_MAX_NAME           256
#define NXFS_MAX_EXTENTS        128

/* Magic numbers */
#define NXFS_MAGIC              0x584E4653  /* "NXFS" */
#define NVL_MAGIC               0x4E564C56  /* "NVLV" */
#define NMT_MAGIC               0x4E4D5442  /* "NMTB" */
#define NJN_MAGIC               0x4E4A4E4A  /* "NJNJ" */
#define NACL_MAGIC              0x4E41434C  /* "NACL" */
#define NQT_MAGIC               0x4E515442  /* "NQTB" */
#define NIX_MAGIC               0x4E495842  /* "NIXB" */
#define NSP_MAGIC               0x4E535056  /* "NSPV" */

/* Version */
#define NXFS_VERSION_MAJOR      1
#define NXFS_VERSION_MINOR      0

/* File types */
typedef enum {
    NXFS_FILE_UNKNOWN  = 0,
    NXFS_FILE_REGULAR  = 1,
    NXFS_FILE_DIR      = 2,
    NXFS_FILE_SYMLINK  = 3,
    NXFS_FILE_DEVICE   = 4,
    NXFS_FILE_PIPE     = 5,
    NXFS_FILE_SOCKET   = 6
} nxfs_file_type_t;

/* Permission bits (POSIX-like) */
#define NXFS_PERM_READ      0x004
#define NXFS_PERM_WRITE     0x002
#define NXFS_PERM_EXECUTE   0x001
#define NXFS_PERM_ALL       0x1FF

/* File attribute flags */
#define NXFS_ATTR_HIDDEN     0x0001
#define NXFS_ATTR_SYSTEM     0x0002
#define NXFS_ATTR_READONLY   0x0004
#define NXFS_ATTR_ARCHIVE    0x0008
#define NXFS_ATTR_COMPRESSED 0x0010
#define NXFS_ATTR_ENCRYPTED  0x0020
#define NXFS_ATTR_SPARSE     0x0040
#define NXFS_ATTR_TEMPORARY  0x0080
#define NXFS_ATTR_SUID       0x0100
#define NXFS_ATTR_SGID       0x0200
#define NXFS_ATTR_STICKY     0x0400

#endif /* NXFS_TYPES_H */
