/*
 * vmimg.c - GPT image creation and verification for vm/Nebulon.img.
 *
 * Everything is written with explicit little-endian byte stores so
 * the layout does not depend on host struct packing.  The image is
 * created sparse: only GPT metadata and the FAT32 EFI volume are
 * written; the 24 GiB SYSTEM region stays a hole (reads as zeros,
 * which is exactly what "unformatted" means here).
 */

#include "vmimg.h"
#include "vmcrc32.h"
#include "vmfat.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <sys/stat.h>

#include <openssl/rand.h>

/* On-disk byte order (mixed-endian GUID layout). */
const uint8_t VMIMG_GUID_ESP[16] = {
    0x28, 0x73, 0x2a, 0xc1, 0x1f, 0xf8, 0xd2, 0x11,
    0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b
};

const uint8_t VMIMG_GUID_SYSTEM[16] = {
    0xc8, 0x08, 0x73, 0xff, 0x75, 0x3d, 0x7f, 0x49,
    0xb6, 0x18, 0x08, 0x94, 0x87, 0x37, 0xd6, 0x0b
};

#define FIRST_USABLE   34ull
#define LAST_USABLE    (VMIMG_TOTAL_SECTORS - 34ull)   /* 52430847 */
#define BACKUP_ENT_LBA (VMIMG_TOTAL_SECTORS - 33ull)   /* 52430848 */
#define BACKUP_HDR_LBA (VMIMG_TOTAL_SECTORS - 1ull)    /* 52430880 */

static void
set_err(char *err, size_t errsz, const char *msg)
{
    if (err != NULL && errsz > 0)
    {
        snprintf(err, errsz, "%s", msg);
    }
}

static void
put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void
put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void
put_le64(uint8_t *p, uint64_t v)
{
    int i;

    for (i = 0; i < 8; i++)
    {
        p[i] = (uint8_t)((v >> (8 * i)) & 0xFF);
    }
}

static uint32_t
get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t
get_le64(const uint8_t *p)
{
    uint64_t v = 0;
    int i;

    for (i = 7; i >= 0; i--)
    {
        v = (v << 8) | p[i];
    }
    return v;
}

static int
pread_full(int fd, void *buf, size_t len, uint64_t off)
{
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;

    while (done < len)
    {
        ssize_t r = pread(fd, p + done, len - done, (off_t)(off + done));

        if (r <= 0)
        {
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

static int
pwrite_full(int fd, const void *buf, size_t len, uint64_t off)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;

    while (done < len)
    {
        ssize_t r = pwrite(fd, p + done, len - done, (off_t)(off + done));

        if (r <= 0)
        {
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

int
vmimg_guid_eq(const uint8_t a[16], const uint8_t b[16])
{
    return memcmp(a, b, 16) == 0;
}

void
vmimg_guid_str(const uint8_t g[16], char *out /* [37] */)
{
    /* g is mixed-endian on disk; decode to canonical text form. */
    snprintf(out, 37,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-"
             "%02x%02x%02x%02x%02x%02x",
             g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6],
             g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

/* Build one 128-byte partition entry. */
static void
build_entry(uint8_t e[VMIMG_ENTRY_SIZE], const uint8_t type[16],
            uint64_t first, uint64_t last, const char *name)
{
    int i;

    memset(e, 0, VMIMG_ENTRY_SIZE);
    memcpy(e + 0x00, type, 16);
    put_le64(e + 0x20, first);
    put_le64(e + 0x28, last);
    for (i = 0; i < 63 && name[i] != '\0'; i++)
    {
        put_le16(e + 0x40 + 2 * i, (uint16_t)(unsigned char)name[i]);
    }
}

/* Fill a GPT header buffer (512 bytes) for the given side. */
static void
build_header(uint8_t h[VMIMG_SECTOR], uint64_t cur_lba, uint64_t bak_lba,
             uint64_t entries_lba, const uint8_t disk_guid[16],
             uint32_t entries_crc)
{
    memset(h, 0, VMIMG_SECTOR);
    memcpy(h + 0x00, "EFI PART", 8);
    put_le32(h + 0x08, 0x00010000u);            /* revision 1.0  */
    put_le32(h + 0x0C, 92u);                    /* header size   */
    /* h+0x10 checksum filled by caller */
    put_le64(h + 0x18, cur_lba);
    put_le64(h + 0x20, bak_lba);
    put_le64(h + 0x28, FIRST_USABLE);
    put_le64(h + 0x30, LAST_USABLE);
    memcpy(h + 0x38, disk_guid, 16);
    put_le64(h + 0x48, entries_lba);
    put_le64(h + 0x50, VMIMG_ENTRY_COUNT);
    put_le32(h + 0x54, VMIMG_ENTRY_SIZE);
    put_le32(h + 0x58, entries_crc);
}

static void
seal_header(uint8_t h[VMIMG_SECTOR])
{
    put_le32(h + 0x10, 0);
    put_le32(h + 0x10, vm_crc32(h, 92));
}

/* Build both entry arrays + both headers; caller writes them. */
static int
build_metadata(uint8_t entries[VMIMG_GPT_ENTRY_SECTS * VMIMG_SECTOR],
               uint8_t hdr_primary[VMIMG_SECTOR],
               uint8_t hdr_backup[VMIMG_SECTOR],
               uint8_t disk_guid[16],
               char *err, size_t errsz)
{
    uint32_t entries_crc;
    uint8_t unique_efi[16];
    uint8_t unique_sys[16];

    if (RAND_bytes(disk_guid, 16) != 1 ||
        RAND_bytes(unique_efi, 16) != 1 ||
        RAND_bytes(unique_sys, 16) != 1)
    {
        set_err(err, errsz, " RAND_bytes failed (no entropy source?)");
        return -1;
    }

    memset(entries, 0, VMIMG_GPT_ENTRY_SECTS * VMIMG_SECTOR);
    build_entry(entries + 0 * VMIMG_ENTRY_SIZE, VMIMG_GUID_ESP,
                VMIMG_EFI_START,
                VMIMG_EFI_START + VMIMG_EFI_SIZE - 1, "EFI");
    memcpy(entries + 0 * VMIMG_ENTRY_SIZE + 0x10, unique_efi, 16);
    build_entry(entries + 1 * VMIMG_ENTRY_SIZE, VMIMG_GUID_SYSTEM,
                VMIMG_SYS_START,
                VMIMG_SYS_START + VMIMG_SYS_SIZE - 1, "SYSTEM");
    memcpy(entries + 1 * VMIMG_ENTRY_SIZE + 0x10, unique_sys, 16);

    entries_crc = vm_crc32(entries,
                           VMIMG_ENTRY_COUNT * VMIMG_ENTRY_SIZE);

    build_header(hdr_primary, 1, BACKUP_HDR_LBA, 2, disk_guid,
                 entries_crc);
    seal_header(hdr_primary);
    build_header(hdr_backup, BACKUP_HDR_LBA, 1, BACKUP_ENT_LBA,
                 disk_guid, entries_crc);
    seal_header(hdr_backup);

    return 0;
}

int
vmimg_create(const char *path, char *err, size_t errsz)
{
    static uint8_t entries[VMIMG_GPT_ENTRY_SECTS * VMIMG_SECTOR];
    uint8_t hdr_primary[VMIMG_SECTOR];
    uint8_t hdr_backup[VMIMG_SECTOR];
    uint8_t mbr[VMIMG_SECTOR];
    uint8_t disk_guid[16];
    int fd;

    if (build_metadata(entries, hdr_primary, hdr_backup, disk_guid,
                       err, errsz) != 0)
    {
        return -1;
    }

    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
        set_err(err, errsz, "cannot create image file");
        return -1;
    }

    /* Sparse: size the file, write metadata only. */
    if (ftruncate(fd, (off_t)VMIMG_TOTAL_BYTES) != 0)
    {
        set_err(err, errsz, "ftruncate failed (disk full?)");
        close(fd);
        return -1;
    }

    /* Protective MBR. */
    memset(mbr, 0, sizeof(mbr));
    mbr[446 + 0] = 0x00;                        /* status: inactive */
    mbr[446 + 1] = 0x00;
    mbr[446 + 2] = 0x01;                        /* CHS start (dummy) */
    mbr[446 + 3] = 0x00;
    mbr[446 + 4] = 0xEE;                        /* GPT protective    */
    mbr[446 + 5] = 0xFF;
    mbr[446 + 6] = 0xFF;
    mbr[446 + 7] = 0xFF;
    put_le32(mbr + 446 + 8, 1u);                /* start LBA         */
    put_le32(mbr + 446 + 12,
             (uint32_t)(VMIMG_TOTAL_SECTORS - 1));
    mbr[510] = 0x55;
    mbr[511] = 0xAA;

    if (pwrite_full(fd, mbr, sizeof(mbr), 0) != 0 ||
        pwrite_full(fd, hdr_primary, sizeof(hdr_primary),
                    1ull * VMIMG_SECTOR) != 0 ||
        pwrite_full(fd, entries, sizeof(entries),
                    2ull * VMIMG_SECTOR) != 0 ||
        pwrite_full(fd, entries, sizeof(entries),
                    BACKUP_ENT_LBA * VMIMG_SECTOR) != 0 ||
        pwrite_full(fd, hdr_backup, sizeof(hdr_backup),
                    BACKUP_HDR_LBA * VMIMG_SECTOR) != 0)
    {
        set_err(err, errsz, "writing GPT metadata failed");
        close(fd);
        return -1;
    }

    /* EFI partition: real FAT32, written in place, never mounted.
     * SYSTEM stays an untouched hole - never formatted. */
    if (vmfat_format(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                     VMIMG_EFI_SIZE * VMIMG_SECTOR,
                     err, errsz) != 0)
    {
        close(fd);
        return -1;
    }

    if (fsync(fd) != 0)
    {
        set_err(err, errsz, "fsync failed");
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

/* Parse + validate both GPT sides into info.  Used by info/verify. */
static int
parse_gpt(int fd, VMIMAGE_INFO *info, char *err, size_t errsz)
{
    uint8_t hdr[VMIMG_SECTOR];
    uint8_t bak[VMIMG_SECTOR];
    uint8_t mbr[VMIMG_SECTOR];
    uint8_t *entries = NULL;
    uint32_t crc;
    uint32_t count;
    uint32_t esize;
    int i;
    int rc = -1;

    memset(info, 0, sizeof(*info));
    entries = malloc(VMIMG_GPT_ENTRY_SECTS * VMIMG_SECTOR);
    if (entries == NULL)
    {
        set_err(err, errsz, "out of memory");
        return -1;
    }

    if (pread_full(fd, mbr, sizeof(mbr), 0) != 0 ||
        pread_full(fd, hdr, sizeof(hdr), 1ull * VMIMG_SECTOR) != 0 ||
        pread_full(fd, entries,
                   VMIMG_GPT_ENTRY_SECTS * VMIMG_SECTOR,
                   2ull * VMIMG_SECTOR) != 0 ||
        pread_full(fd, bak, sizeof(bak),
                   BACKUP_HDR_LBA * VMIMG_SECTOR) != 0)
    {
        set_err(err, errsz, "cannot read GPT metadata");
        goto out;
    }

    if (mbr[510] != 0x55 || mbr[511] != 0xAA ||
        mbr[446 + 4] != 0xEE)
    {
        set_err(err, errsz, "missing protective MBR (type 0xEE)");
        goto out;
    }

    if (memcmp(hdr, "EFI PART", 8) != 0)
    {
        set_err(err, errsz, "primary GPT signature missing");
        goto out;
    }
    if (memcmp(bak, "EFI PART", 8) != 0)
    {
        set_err(err, errsz, "backup GPT signature missing");
        goto out;
    }

    /* Header CRCs (checksum field zeroed during the computation). */
    {
        uint8_t tmp[VMIMG_SECTOR];

        memcpy(tmp, hdr, sizeof(tmp));
        crc = get_le32(tmp + 0x10);
        put_le32(tmp + 0x10, 0);
        if (vm_crc32(tmp, 92) != crc)
        {
            set_err(err, errsz, "primary GPT header CRC mismatch");
            goto out;
        }

        memcpy(tmp, bak, sizeof(tmp));
        crc = get_le32(tmp + 0x10);
        put_le32(tmp + 0x10, 0);
        if (vm_crc32(tmp, 92) != crc)
        {
            set_err(err, errsz, "backup GPT header CRC mismatch");
            goto out;
        }
    }

    count = (uint32_t)get_le64(hdr + 0x50);
    esize = get_le32(hdr + 0x54);
    if (count != VMIMG_ENTRY_COUNT || esize != VMIMG_ENTRY_SIZE)
    {
        set_err(err, errsz, "unexpected GPT entry geometry");
        goto out;
    }

    if (vm_crc32(entries, count * esize) != get_le32(hdr + 0x58))
    {
        set_err(err, errsz, "GPT entry array CRC mismatch");
        goto out;
    }

    if (get_le64(hdr + 0x18) != 1 ||
        get_le64(hdr + 0x20) != BACKUP_HDR_LBA ||
        get_le64(hdr + 0x48) != 2 ||
        get_le64(bak + 0x18) != BACKUP_HDR_LBA ||
        get_le64(bak + 0x20) != 1 ||
        get_le64(bak + 0x48) != BACKUP_ENT_LBA)
    {
        set_err(err, errsz, "GPT header chain inconsistent");
        goto out;
    }

    memcpy(info->disk_guid, hdr + 0x38, 16);
    info->total_sectors = VMIMG_TOTAL_SECTORS;

    for (i = 0; i < (int)count && info->part_count < 4; i++)
    {
        const uint8_t *e = entries + (size_t)i * esize;
        int k;
        int nonzero = 0;
        VMPART *part;

        for (k = 0; k < 16; k++)
        {
            if (e[k] != 0)
            {
                nonzero = 1;
                break;
            }
        }
        if (!nonzero)
        {
            continue;
        }

        part = &info->parts[info->part_count++];
        memcpy(part->type, e + 0x00, 16);
        part->first_lba = get_le64(e + 0x20);
        part->last_lba = get_le64(e + 0x28);
        part->size_sectors = part->last_lba - part->first_lba + 1;
        memset(part->name, 0, sizeof(part->name));
        for (k = 0; k < 63; k++)
        {
            uint16_t ch = (uint16_t)(e[0x40 + 2 * k] |
                                     (e[0x40 + 2 * k + 1] << 8));

            if (ch == 0)
            {
                break;
            }
            part->name[k] = (ch < 128) ? (char)ch : '?';
        }
    }

    rc = 0;
out:
    free(entries);
    return rc;
}

int
vmimg_find_partition(const VMIMAGE_INFO *info, const char *id,
                     VMPART *out)
{
    int i;

    for (i = 0; i < info->part_count; i++)
    {
        if (strcasecmp(info->parts[i].name, id) == 0)
        {
            *out = info->parts[i];
            return 0;
        }
    }
    return -1;
}

int
vmimg_info(const char *path, VMIMAGE_INFO *out, char *err, size_t errsz)
{
    struct stat st;
    int fd;
    int rc;

    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        set_err(err, errsz, "cannot open image");
        return -1;
    }
    if (fstat(fd, &st) != 0)
    {
        set_err(err, errsz, "cannot stat image");
        close(fd);
        return -1;
    }
    if ((uint64_t)st.st_size != VMIMG_TOTAL_BYTES)
    {
        set_err(err, errsz, "image size is not the expected capacity");
        close(fd);
        return -1;
    }

    rc = parse_gpt(fd, out, err, errsz);
    close(fd);
    return rc;
}

int
vmimg_verify(const char *path, char *err, size_t errsz)
{
    VMIMAGE_INFO info;
    struct stat st;
    VMPART *efi = NULL;
    VMPART *sys = NULL;
    uint8_t *buf = NULL;
    uint64_t i;
    int fd;
    int rc = -1;

    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        set_err(err, errsz, "cannot open image");
        return -1;
    }
    if (fstat(fd, &st) != 0)
    {
        set_err(err, errsz, "cannot stat image");
        goto out;
    }
    if ((uint64_t)st.st_size != VMIMG_TOTAL_BYTES)
    {
        set_err(err, errsz,
                "capacity is not 26,844,611,072 bytes "
                "(25 GiB + GPT/alignment overhead)");
        goto out;
    }

    if (parse_gpt(fd, &info, err, errsz) != 0)
    {
        goto out;
    }

    if (info.part_count != 2)
    {
        set_err(err, errsz, "image must contain exactly two partitions");
        goto out;
    }

    {
        int k;

        for (k = 0; k < info.part_count; k++)
        {
            if (vmimg_guid_eq(info.parts[k].type, VMIMG_GUID_ESP))
            {
                efi = &info.parts[k];
            }
            else if (vmimg_guid_eq(info.parts[k].type,
                                   VMIMG_GUID_SYSTEM))
            {
                sys = &info.parts[k];
            }
            else
            {
                char g[37];

                vmimg_guid_str(info.parts[k].type, g);
                snprintf(err, errsz,
                         "unexpected partition type GUID %s", g);
                goto out;
            }
        }
    }

    if (efi == NULL || sys == NULL)
    {
        set_err(err, errsz,
                "missing ESP-typed or Nebulon SYSTEM-typed partition");
        goto out;
    }

    if (efi->first_lba != VMIMG_EFI_START ||
        efi->size_sectors != VMIMG_EFI_SIZE)
    {
        set_err(err, errsz, "EFI partition geometry mismatch");
        goto out;
    }
    if (sys->first_lba != VMIMG_SYS_START ||
        sys->size_sectors != VMIMG_SYS_SIZE)
    {
        set_err(err, errsz, "SYSTEM partition geometry mismatch");
        goto out;
    }
    if ((efi->first_lba % VMIMG_ALIGN_SECTORS) != 0 ||
        (sys->first_lba % VMIMG_ALIGN_SECTORS) != 0)
    {
        set_err(err, errsz, "partitions are not 1 MiB aligned");
        goto out;
    }
    if (strcasecmp(efi->name, "EFI") != 0 ||
        strcasecmp(sys->name, "SYSTEM") != 0)
    {
        set_err(err, errsz, "partition names must be EFI and SYSTEM");
        goto out;
    }

    /* EFI must really be a FAT32 volume. */
    if (vmfat_probe(fd, efi->first_lba * VMIMG_SECTOR,
                    efi->size_sectors * VMIMG_SECTOR,
                    err, errsz) != 0)
    {
        goto out;
    }

    /* SYSTEM must be unformatted: first and last MiB all zeros. */
    buf = malloc(1024 * 1024);
    if (buf == NULL)
    {
        set_err(err, errsz, "out of memory");
        goto out;
    }
    if (pread_full(fd, buf, 1024 * 1024,
                   sys->first_lba * VMIMG_SECTOR) != 0)
    {
        set_err(err, errsz, "cannot read SYSTEM start");
        goto out;
    }
    for (i = 0; i < 1024 * 1024; i++)
    {
        if (buf[i] != 0)
        {
            set_err(err, errsz,
                    "SYSTEM partition is not unformatted "
                    "(non-zero bytes at its start)");
            goto out;
        }
    }
    if (pread_full(fd, buf, 1024 * 1024,
                   (sys->last_lba + 1) * VMIMG_SECTOR - 1024 * 1024)
        != 0)
    {
        set_err(err, errsz, "cannot read SYSTEM end");
        goto out;
    }
    for (i = 0; i < 1024 * 1024; i++)
    {
        if (buf[i] != 0)
        {
            set_err(err, errsz,
                    "SYSTEM partition is not unformatted "
                    "(non-zero bytes at its end)");
            goto out;
        }
    }

    rc = 0;
out:
    free(buf);
    close(fd);
    return rc;
}
