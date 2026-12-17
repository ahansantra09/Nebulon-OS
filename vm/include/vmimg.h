/*
 * ============================================================
 * Nebulon VM Disk Image (VMIMG)
 *
 * File:
 * vm/include/vmimg.h
 *
 * Purpose:
 * Create and verify vm/Nebulon.img - a GPT-partitioned sparse
 * disk image with exactly two partitions:
 *
 *   EFI     1 GiB   ESP type GUID, FAT32 formatted at creation
 *   SYSTEM  24 GiB  Nebulon SYSTEM type GUID, NXFS after VM initialization
 *
 * Geometry (fixed, documented in vm/spec.md):
 *
 *   LBA 0                  protective MBR
 *   LBA 1                  primary GPT header
 *   LBA 2..33              primary entry array (128 x 128 B)
 *   LBA 2048               EFI first LBA   (1 MiB aligned)
 *   LBA 2099199            EFI last LBA    (exactly 1 GiB)
 *   LBA 2099200            SYSTEM first LBA (1 MiB aligned)
 *   LBA 52430847           SYSTEM last LBA  (exactly 24 GiB)
 *   LBA 52430848..52430879 backup entry array
 *   LBA 52430880           backup GPT header
 *
 *   total = 52,430,881 sectors = 26,844,611,072 bytes
 *          (25 GiB + 1 MiB alignment gap + 65 sectors GPT overhead;
 *           the user chose exact partition sizes over exact 25 GiB
 *           capacity after the geometry conflict was reported)
 *
 * Host-side only. Never mounts anything; operates on the image
 * file with pread/pwrite.
 * ============================================================
 */

#ifndef VMIMG_H
#define VMIMG_H

#include <stdint.h>
#include <stddef.h>

#define VMIMG_SECTOR            512u
#define VMIMG_ALIGN_SECTORS     2048ull         /* 1 MiB */
#define VMIMG_ENTRY_COUNT       128u
#define VMIMG_ENTRY_SIZE        128u
#define VMIMG_GPT_ENTRY_SECTS   32u             /* 128*128/512 */

#define VMIMG_EFI_START         2048ull
#define VMIMG_EFI_SIZE          2097152ull      /* 1 GiB  = 2048 MiB  */
#define VMIMG_SYS_START         2099200ull      /* 1 MiB + 1 GiB      */
#define VMIMG_SYS_SIZE          50331648ull     /* 24 GiB             */
#define VMIMG_TOTAL_SECTORS     52430881ull
#define VMIMG_TOTAL_BYTES       (VMIMG_TOTAL_SECTORS * VMIMG_SECTOR)

#define VMIMG_NAME_MAX          70              /* UTF-16 name -> ASCII */

/* Standard ESP type GUID (C12A7328-F81F-11D2-BA4B-00A0C93EC93B),
 * stored mixed-endian on disk; the arrays below are the ON-DISK
 * byte order. */
extern const uint8_t VMIMG_GUID_ESP[16];

/* Nebulon SYSTEM partition type GUID, invented for this project on
 * user request and recorded in vm/spec.md:
 *   FF7308C8-3D75-497F-B618-08948737D60B
 * (random v4 UUID generated 2026-10-16; version nibble 4, variant
 * b).  No pre-existing Nebulon GPT GUID was found in any
 * specification. */
extern const uint8_t VMIMG_GUID_SYSTEM[16];

typedef struct
{
    uint8_t  type[16];      /* on-disk GUID bytes                     */
    uint64_t first_lba;
    uint64_t last_lba;
    uint64_t size_sectors;
    char     name[VMIMG_NAME_MAX];   /* partition name, ASCII        */
} VMPART;

typedef struct
{
    uint64_t total_sectors;
    uint8_t  disk_guid[16];
    int      part_count;
    VMPART   parts[VMIMG_ENTRY_COUNT > 4 ? 4 : VMIMG_ENTRY_COUNT];
} VMIMAGE_INFO;

/* Create the sparse image at path (GPT + FAT32 EFI + raw SYSTEM).
 * Returns 0 on success, -1 on failure (errno-style reason printed
 * by the caller through the returned message when provided). */
int vmimg_create(const char *path, char *err, size_t errsz);

/* Read and validate the whole layout: capacity, protective MBR,
 * both GPT headers + CRCs, entry CRCs, exactly two partitions with
 * the expected type GUIDs / sizes / alignment, EFI region really
 * FAT32, SYSTEM blank or NXFS formatted.  0 = valid. */
int vmimg_verify(const char *path, char *err, size_t errsz);

/* Read the layout without judging it (for tooling). 0 = parsed. */
int vmimg_info(const char *path, VMIMAGE_INFO *out, char *err, size_t errsz);

/* Find a partition by name ("EFI" / "SYSTEM"). 0 = found. */
int vmimg_find_partition(const VMIMAGE_INFO *info, const char *id,
                         VMPART *out);

/* GUID helpers. */
int  vmimg_guid_eq(const uint8_t a[16], const uint8_t b[16]);
void vmimg_guid_str(const uint8_t g[16], char *out /* [37] */);

#endif /* VMIMG_H */
