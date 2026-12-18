/*
 * vmfat.c - host-side FAT32 format/write/read inside a partition
 * region of the VM disk image.  Never mounts anything.
 *
 * Write model ("data first, publish last"):
 *   1. allocate the cluster chain (FAT updated, both copies)
 *   2. write the payload into the chain
 *   3. read it back and compare byte-for-byte
 *   4. only then create or update the directory entry
 * An interruption in steps 1-3 leaves orphaned clusters (space leak,
 * documented) but never a half-written file under the final name.
 *
 * FAT copies: entries are written to copy 1 first, then copy 2; all
 * reads use copy 1.  A power cut between the two writes can diverge
 * the copies - inherent FAT32 behaviour, documented in vm/spec.md.
 *
 * The lower half of this file is the FUSE-oriented file-operation
 * surface (list/stat/mkdir/remove/rename/truncate/streamed I/O);
 * those functions set errno explicitly on failure.
 */

#include "vmfat.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>

#define FAT_SECTOR          512u
#define FAT_RESERVED_SECS   32u
#define FAT_NUM_FATS        2u
#define FAT_ROOT_CLUS       2u
#define FAT_EOC             0x0FFFFFFFu
#define FAT_CLUS_MASK       0x0FFFFFFFu
#define FAT_MIN_CLUSTERS    66000u          /* FAT32 classification */

#define ATTR_RO             0x01u
#define ATTR_HIDDEN         0x02u
#define ATTR_SYS            0x04u
#define ATTR_VOLUME         0x08u
#define ATTR_DIR            0x10u
#define ATTR_LFN            0x0Fu           /* RO|HIDDEN|SYS|VOLUME */

#define LFN_LAST            0x40u

/* On-volume context (one partition region). */
typedef struct
{
    int      fd;
    uint64_t part_off;
    uint64_t part_size;
    uint32_t total_sec;
    uint32_t spc;               /* sectors per cluster        */
    uint32_t reserved;
    uint32_t fatsz;             /* sectors per FAT            */
    uint32_t data_start;        /* sector offset within part  */
    uint32_t cluster_count;
} FATCTX;

static void
set_err(char *err, size_t errsz, const char *msg)
{
    if (err != NULL && errsz > 0)
    {
        snprintf(err, errsz, "%s", msg);
    }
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

static uint32_t
get_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t
get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void
put_le16(uint8_t *p, uint32_t v)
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

/* ---------------- geometry / boot sector ---------------- */

/* Pick sectors-per-cluster: the largest power of two that still
 * yields >= FAT_MIN_CLUSTERS clusters. */
static uint32_t
pick_spc(uint32_t total_sec)
{
    uint32_t spc;

    for (spc = 128; spc > 1; spc /= 2)
    {
        uint32_t clusters = (total_sec - FAT_RESERVED_SECS) / spc;

        if (clusters >= FAT_MIN_CLUSTERS)
        {
            return spc;
        }
    }
    return 1;
}

static uint32_t
pick_fatsz(uint32_t total_sec, uint32_t spc)
{
    uint32_t fatsz;

    for (fatsz = 1; fatsz < 0x10000u; fatsz++)
    {
        uint32_t clusters = (total_sec - FAT_RESERVED_SECS -
                             FAT_NUM_FATS * fatsz) / spc;
        uint32_t need = ((clusters + 2) * 4u + (FAT_SECTOR - 1u)) /
                        FAT_SECTOR;

        if (clusters > 0 && need <= fatsz)
        {
            return fatsz;
        }
    }
    return 0;
}

/* Parse + validate the boot sector into ctx (probe semantics). */
static int
fat_load(int fd, uint64_t part_off, uint64_t part_size, FATCTX *ctx,
         char *err, size_t errsz)
{
    uint8_t boot[FAT_SECTOR];

    memset(ctx, 0, sizeof(*ctx));
    ctx->fd = fd;
    ctx->part_off = part_off;
    ctx->part_size = part_size;

    if (part_size % FAT_SECTOR != 0 || part_size < 33u * 1024u * 1024u)
    {
        set_err(err, errsz, "region too small or misaligned for FAT32");
        return -1;
    }
    if (pread_full(fd, boot, sizeof(boot), part_off) != 0)
    {
        set_err(err, errsz, "cannot read boot sector");
        return -1;
    }

    if (boot[510] != 0x55 || boot[511] != 0xAA)
    {
        set_err(err, errsz, "no FAT boot signature (0x55AA)");
        return -1;
    }
    if (get_le16(boot + 11) != FAT_SECTOR)
    {
        set_err(err, errsz, "unsupported bytes-per-sector");
        return -1;
    }
    ctx->spc = boot[13];
    ctx->reserved = get_le16(boot + 14);
    ctx->fatsz = get_le32(boot + 36);
    ctx->total_sec = get_le32(boot + 32);

    if (ctx->spc == 0 || (ctx->spc & (ctx->spc - 1)) != 0 ||
        ctx->reserved == 0 || ctx->fatsz == 0 || ctx->total_sec == 0 ||
        boot[16] != FAT_NUM_FATS)
    {
        set_err(err, errsz, "implausible FAT32 BPB");
        return -1;
    }
    if ((uint64_t)ctx->total_sec * FAT_SECTOR != part_size)
    {
        set_err(err, errsz, "FAT32 size does not match partition size");
        return -1;
    }
    if (memcmp(boot + 82, "FAT32   ", 8) != 0)
    {
        set_err(err, errsz, "filesystem type is not FAT32");
        return -1;
    }

    ctx->data_start = ctx->reserved + FAT_NUM_FATS * ctx->fatsz;
    if (ctx->total_sec <= ctx->data_start + 2 * ctx->spc)
    {
        set_err(err, errsz, "FAT32 has no data area");
        return -1;
    }
    ctx->cluster_count = (ctx->total_sec - ctx->data_start) / ctx->spc;
    if (ctx->cluster_count < FAT_MIN_CLUSTERS)
    {
        set_err(err, errsz,
                "cluster count below FAT32 threshold (< 65525)");
        return -1;
    }
    return 0;
}

int
vmfat_probe(int fd, uint64_t part_off, uint64_t part_size,
            char *err, size_t errsz)
{
    FATCTX ctx;

    return fat_load(fd, part_off, part_size, &ctx, err, errsz);
}

int
vmfat_format(int fd, uint64_t part_off, uint64_t part_size,
             char *err, size_t errsz)
{
    uint8_t boot[FAT_SECTOR];
    uint8_t fsi[FAT_SECTOR];
    uint8_t zero[FAT_SECTOR];
    uint32_t total_sec;
    uint32_t spc;
    uint32_t fatsz;
    uint32_t clusters;
    uint32_t fat_off;
    uint32_t i;

    if (part_size % FAT_SECTOR != 0 || part_size < 33u * 1024u * 1024u)
    {
        set_err(err, errsz, "region too small or misaligned for FAT32");
        return -1;
    }
    total_sec = (uint32_t)(part_size / FAT_SECTOR);
    spc = pick_spc(total_sec);
    fatsz = pick_fatsz(total_sec, spc);
    if (fatsz == 0)
    {
        set_err(err, errsz, "cannot derive FAT32 geometry");
        return -1;
    }
    clusters = (total_sec - FAT_RESERVED_SECS - FAT_NUM_FATS * fatsz) / spc;

    /* Boot sector (BPB + FSInfo pointers + type label). */
    memset(boot, 0, sizeof(boot));
    boot[0] = 0xEB;
    boot[1] = 0x58;
    boot[2] = 0x90;
    memcpy(boot + 3, "NEBULON ", 8);
    put_le16(boot + 11, FAT_SECTOR);
    boot[13] = (uint8_t)spc;
    put_le16(boot + 14, FAT_RESERVED_SECS);
    boot[16] = FAT_NUM_FATS;
    put_le16(boot + 17, 0);                  /* root entries: FAT32=0 */
    put_le16(boot + 19, 0);                  /* total sec 16          */
    boot[21] = 0xF8;                         /* media descriptor      */
    put_le16(boot + 22, 0);                  /* FAT size 16           */
    put_le16(boot + 24, 63);                 /* sectors per track     */
    put_le16(boot + 26, 255);                /* heads                 */
    put_le32(boot + 28, (uint32_t)(part_off / FAT_SECTOR)); /* hidden */
    put_le32(boot + 32, total_sec);
    put_le32(boot + 36, fatsz);
    put_le16(boot + 40, 0);                  /* ext flags             */
    put_le16(boot + 42, 0);                  /* fs version            */
    put_le32(boot + 44, FAT_ROOT_CLUS);
    put_le16(boot + 48, 1);                  /* FSInfo sector         */
    put_le16(boot + 50, 6);                  /* backup boot sector    */
    boot[64] = 0x80;                         /* drive number          */
    boot[66] = 0x29;                         /* extended boot sig     */
    put_le32(boot + 67, 0x4E424653u);        /* volume id "NBFS"      */
    memcpy(boot + 71, "NEBULON EFI ", 11);
    memcpy(boot + 82, "FAT32   ", 8);
    boot[510] = 0x55;
    boot[511] = 0xAA;

    /* FSInfo. */
    memset(fsi, 0, sizeof(fsi));
    put_le32(fsi + 0, 0x41615252u);
    put_le32(fsi + 484, 0x61417272u);
    put_le32(fsi + 488, clusters - 1);       /* root dir uses one     */
    put_le32(fsi + 492, 3);                  /* next free hint       */
    put_le32(fsi + 508, 0xAA550000u);

    if (pwrite_full(fd, boot, sizeof(boot), part_off) != 0 ||
        pwrite_full(fd, fsi, sizeof(fsi), part_off + FAT_SECTOR) != 0 ||
        pwrite_full(fd, boot, sizeof(boot), part_off + 6 * FAT_SECTOR) != 0 ||
        pwrite_full(fd, fsi, sizeof(fsi), part_off + 7 * FAT_SECTOR) != 0)
    {
        set_err(err, errsz, "writing FAT32 boot area failed");
        return -1;
    }

    /* Wipe reserved sectors 8..31 so no stale metadata survives. */
    memset(zero, 0, sizeof(zero));
    for (i = 8; i < FAT_RESERVED_SECS; i++)
    {
        if (pwrite_full(fd, zero, sizeof(zero),
                        part_off + (uint64_t)i * FAT_SECTOR) != 0)
        {
            set_err(err, errsz, "wiping reserved sectors failed");
            return -1;
        }
    }

    /* FATs: entry 0/1 media+EOC, entry 2 = root dir EOC. */
    {
        uint8_t *fat = calloc(1, (size_t)fatsz * FAT_SECTOR);

        if (fat == NULL)
        {
            set_err(err, errsz, "out of memory");
            return -1;
        }
        put_le32(fat + 0, 0x0FFFFFF8u);
        put_le32(fat + 4, 0x0FFFFFFFu);
        put_le32(fat + 8, FAT_EOC);

        fat_off = FAT_RESERVED_SECS;
        for (i = 0; i < FAT_NUM_FATS; i++)
        {
            if (pwrite_full(fd, fat, (size_t)fatsz * FAT_SECTOR,
                            part_off + (uint64_t)(fat_off + i * fatsz) *
                            FAT_SECTOR) != 0)
            {
                set_err(err, errsz, "writing FAT failed");
                free(fat);
                return -1;
            }
        }
        free(fat);
    }

    /* Root directory cluster: one cluster of zeros. */
    for (i = 0; i < spc; i++)
    {
        if (pwrite_full(fd, zero, sizeof(zero),
                        part_off +
                        (uint64_t)(FAT_RESERVED_SECS + FAT_NUM_FATS * fatsz +
                                   i) * FAT_SECTOR) != 0)
        {
            set_err(err, errsz, "writing root directory failed");
            return -1;
        }
    }

    return 0;
}

/* ---------------- FAT access ---------------- */

static int
fat_get(const FATCTX *ctx, uint32_t clus, uint32_t *val)
{
    uint8_t b[4];
    uint64_t off;

    if (clus < 2 || clus >= ctx->cluster_count + 2)
    {
        return -1;
    }
    /* copy 1 of the FAT */
    off = ctx->part_off +
          (uint64_t)FAT_RESERVED_SECS * FAT_SECTOR +
          (uint64_t)clus * 4u;
    if (pread_full(ctx->fd, b, 4, off) != 0)
    {
        return -1;
    }
    *val = get_le32(b) & FAT_CLUS_MASK;
    return 0;
}

static int
fat_set(const FATCTX *ctx, uint32_t clus, uint32_t val)
{
    uint8_t b[4];
    uint32_t i;

    if (clus < 2 || clus >= ctx->cluster_count + 2)
    {
        return -1;
    }
    put_le32(b, val & FAT_CLUS_MASK);
    for (i = 0; i < FAT_NUM_FATS; i++)
    {
        uint64_t off = ctx->part_off +
                       (uint64_t)(FAT_RESERVED_SECS + i * ctx->fatsz) *
                       FAT_SECTOR + (uint64_t)clus * 4u;

        if (pwrite_full(ctx->fd, b, 4, off) != 0)
        {
            return -1;
        }
    }
    return 0;
}

static uint64_t
clus_off(const FATCTX *ctx, uint32_t clus)
{
    return ctx->part_off +
           (uint64_t)(ctx->data_start +
                      (clus - 2) * ctx->spc) * FAT_SECTOR;
}

static int
update_fsinfo_free(const FATCTX *ctx, uint32_t clusters)
{
    uint8_t b[FAT_SECTOR];
    uint64_t off = ctx->part_off + FAT_SECTOR;
    uint32_t free_cnt;

    if (pread_full(ctx->fd, b, sizeof(b), off) != 0)
    {
        return 0;                           /* advisory only */
    }
    free_cnt = get_le32(b + 488);
    if (free_cnt != 0xFFFFFFFFu && free_cnt >= clusters)
    {
        put_le32(b + 488, free_cnt - clusters);
        (void)pwrite_full(ctx->fd, b, sizeof(b), off);
    }
    return 0;
}

/* Bump the FSInfo free count upwards after freeing clusters. */
static int
fsinfo_add_free(const FATCTX *ctx, uint32_t n)
{
    uint8_t b[FAT_SECTOR];
    uint64_t off = ctx->part_off + FAT_SECTOR;
    uint32_t free_cnt;
    uint32_t total;

    if (pread_full(ctx->fd, b, sizeof(b), off) != 0)
    {
        return 0;                           /* advisory only */
    }
    free_cnt = get_le32(b + 488);
    total = ctx->cluster_count - 1;         /* root cluster is used */
    if (free_cnt == 0xFFFFFFFFu || free_cnt > total)
    {
        return 0;                           /* count not maintained */
    }
    free_cnt = (n > total - free_cnt) ? total : free_cnt + n;
    put_le32(b + 488, free_cnt);
    (void)pwrite_full(ctx->fd, b, sizeof(b), off);
    return 0;
}

/* Allocate a chain of n clusters; returns first in *first. */
static int
fat_alloc_chain(const FATCTX *ctx, uint32_t n, uint32_t *first)
{
    uint32_t found = 0;
    uint32_t clus;
    uint32_t prev = 0;
    uint32_t start = 0;

    if (n == 0)
    {
        return -1;
    }
    for (clus = 3; clus < ctx->cluster_count + 2 && found < n; clus++)
    {
        uint32_t v;

        if (fat_get(ctx, clus, &v) != 0)
        {
            return -1;
        }
        if (v != 0)
        {
            continue;
        }
        if (fat_set(ctx, clus, FAT_EOC) != 0)
        {
            return -1;
        }
        if (prev != 0)
        {
            if (fat_set(ctx, prev, clus) != 0)
            {
                return -1;
            }
        }
        else
        {
            start = clus;
        }
        prev = clus;
        found++;
    }
    if (found < n)
    {
        set_err(NULL, 0, "");
        return -1;                          /* out of space */
    }
    *first = start;
    update_fsinfo_free(ctx, n);
    return 0;
}

/* ---------------- directory entries ---------------- */

static uint8_t
lfn_checksum(const uint8_t alias[11])
{
    uint8_t sum = 0;
    int i;

    for (i = 0; i < 11; i++)
    {
        sum = (uint8_t)(((sum & 1u) << 7) | (sum >> 1)) + alias[i];
    }
    return sum;
}

/* Does this 8.3 entry match the given uppercased 11-byte name? */
static int
alias_eq(const uint8_t *ent, const uint8_t alias[11])
{
    return memcmp(ent, alias, 11) == 0;
}

/* Build the 8.3 alias for a leaf name, uppercased, "~n" uniquified
 * against the parent directory. */
static int
make_alias(const FATCTX *ctx, uint32_t dir_clus, const char *leaf,
           uint8_t alias[11])
{
    char stem[9];
    char ext[4];
    const char *dot;
    size_t si = 0;
    size_t ei = 0;
    size_t i;
    int n;
    int k;

    memset(stem, 0, sizeof(stem));
    memset(ext, 0, sizeof(ext));

    dot = strrchr(leaf, '.');
    for (i = 0; leaf[i] != '\0' && i < 255; i++)
    {
        char c = leaf[i];

        if (dot != NULL && leaf + i == dot)
        {
            break;
        }
        c = (char)((c >= 'a' && c <= 'z') ? c - 32 : c);
        if (c == '~' || c == '.' || c == ' ')
        {
            c = '_';
        }
        if (si < 8 && (dot == NULL || leaf + i < dot))
        {
            stem[si++] = c;
        }
        else if (dot != NULL && leaf + i > dot && ei < 3)
        {
            ext[ei++] = c;
        }
    }
    if (si == 0)
    {
        memcpy(stem, "FILE", 4);
        si = 4;
    }

    for (n = 1; n < 1000; n++)
    {
        char alias_str[16];
        int alen;

        if (n == 1 && si + ei <= 8)
        {
            alen = snprintf(alias_str, sizeof(alias_str), "%s%s%s",
                            stem, (ei > 0) ? "." : "", ext);
        }
        else
        {
            int stem_keep = (ei > 0) ? 2 : 6;

            while (stem_keep > 0 && si + 2 - (6 - stem_keep) >
                   (size_t)(8 - (ei > 0 ? 4 : 0)))
            {
                /* keep it simple: truncate stem to fit "~n" */
                break;
            }
            if (si > (size_t)stem_keep)
            {
                si = (size_t)stem_keep;
            }
            alen = snprintf(alias_str, sizeof(alias_str), "%s~%d%s%s",
                            stem, n, (ei > 0) ? "." : "", ext);
            if (alen < 0 || alen > 11)
            {
                return -1;
            }
        }
        if (alen < 0 || alen > 11)
        {
            return -1;
        }

        memset(alias, ' ', 11);
        {
            const char *dotp = strchr(alias_str, '.');
            size_t stem_len = (dotp != NULL) ?
                              (size_t)(dotp - alias_str) : strlen(alias_str);

            for (k = 0; k < (int)stem_len && k < 8; k++)
            {
                alias[k] = (uint8_t)alias_str[k];
            }
            if (dotp != NULL)
            {
                for (k = 0; k < 3 && dotp[1 + k] != '\0'; k++)
                {
                    alias[8 + k] = (uint8_t)dotp[1 + k];
                }
            }
        }

        {
            /* unique? scan the parent directory */
            uint8_t ent[32];
            uint32_t clus = dir_clus;
            int unique = 1;

            while (clus >= 2 && clus < FAT_EOC && unique)
            {
                uint32_t s;

                for (s = 0; s < ctx->spc && unique; s++)
                {
                    uint64_t off = clus_off(ctx, clus) +
                                   (uint64_t)s * FAT_SECTOR;
                    uint32_t e;

                    for (e = 0; e < FAT_SECTOR / 32u; e++)
                    {
                        if (pread_full(ctx->fd, ent, 32,
                                       off + (uint64_t)e * 32u) != 0)
                        {
                            return -1;
                        }
                        if (ent[0] == 0x00)
                        {
                            break;          /* end of dir */
                        }
                        if (ent[0] == 0xE5 || (ent[11] & ATTR_LFN) == ATTR_LFN)
                        {
                            continue;
                        }
                        if (alias_eq(ent, alias))
                        {
                            unique = 0;
                            break;
                        }
                    }
                    if (ent[0] == 0x00)
                    {
                        break;
                    }
                }
                if (clus == FAT_ROOT_CLUS)
                {
                    break;
                }
                if (fat_get(ctx, clus, &clus) != 0)
                {
                    return -1;
                }
            }
            if (unique)
            {
                return 0;
            }
        }
    }
    return -1;
}

/* Case-insensitive comparison of an accumulated LFN name (UTF-16LE
 * units, ASCII subset) against a leaf name. */
static int
lfn_name_eq(const uint8_t *acc, const char *leaf)
{
    size_t i;
    size_t n = strlen(leaf);

    for (i = 0; i < n; i++)
    {
        uint8_t lo = acc[2 * i];
        uint8_t hi = acc[2 * i + 1];
        uint8_t c = (uint8_t)leaf[i];

        if (c >= 'a' && c <= 'z')
        {
            c = (uint8_t)(c - 32);
        }
        if (lo >= 'a' && lo <= 'z')
        {
            lo = (uint8_t)(lo - 32);
        }
        if (hi != 0 || lo != c)
        {
            return 0;
        }
    }
    return acc[2 * n] == 0 && acc[2 * n + 1] == 0;
}

/* Locate an entry by long name inside a directory; returns entry
 * offset info.  0 = found. */
static int
dir_lookup(const FATCTX *ctx, uint32_t dir_clus, const char *leaf,
           uint64_t *ent_off, uint8_t ent[32])
{
    uint8_t lfn_acc[VMFAT_LFN_MAX * 2 + 4];
    uint8_t acc_chk = 0;
    int acc_valid = 0;
    size_t want_len;
    uint32_t clus = dir_clus;

    want_len = strlen(leaf);
    if (want_len == 0 || want_len > VMFAT_LFN_MAX)
    {
        return -1;
    }

    while (clus >= 2 && clus < FAT_EOC)
    {
        uint32_t s;

        for (s = 0; s < ctx->spc; s++)
        {
            uint8_t sec[FAT_SECTOR];
            uint64_t off = clus_off(ctx, clus) + (uint64_t)s * FAT_SECTOR;
            uint32_t e;

            if (pread_full(ctx->fd, sec, sizeof(sec), off) != 0)
            {
                return -1;
            }
            for (e = 0; e < FAT_SECTOR / 32u; e++)
            {
                uint8_t *p = sec + (size_t)e * 32u;

                if (p[0] == 0x00)
                {
                    return -1;              /* end of dir */
                }
                if (p[0] == 0xE5)
                {
                    acc_valid = 0;
                    continue;
                }
                if ((p[11] & ATTR_LFN) == ATTR_LFN)
                {
                    if ((p[0] & LFN_LAST) != 0)
                    {
                        memset(lfn_acc, 0, sizeof(lfn_acc));
                        acc_chk = p[13];
                        acc_valid = 1;
                    }
                    if (!acc_valid || p[13] != acc_chk)
                    {
                        acc_valid = 0;
                        continue;
                    }
                    /* slots: 1 -> units 0..4, 2 -> 5..10, 3 -> 11..12 */
                    {
                        int seq = (p[0] & 0x1F);
                        size_t base = (size_t)(seq - 1) * 13;
                        static const uint8_t pos[13] = {
                            1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
                        };
                        int j;

                        for (j = 0; j < 13; j++)
                        {
                            size_t idx = base + (size_t)j;

                            if (idx < sizeof(lfn_acc) / 2)
                            {
                                lfn_acc[2 * idx] = p[pos[j]];
                                lfn_acc[2 * idx + 1] = p[pos[j] + 1];
                            }
                        }
                    }
                    continue;
                }

                /* regular entry */
                if ((p[11] & ATTR_VOLUME) != 0)
                {
                    acc_valid = 0;
                    continue;
                }
                if (acc_valid && p[13] == 0 &&
                    lfn_name_eq(lfn_acc, leaf))
                {
                    memcpy(ent, p, 32);
                    *ent_off = off + (uint64_t)e * 32u;
                    return 0;
                }
                acc_valid = 0;
            }
        }
        if (clus == FAT_ROOT_CLUS)
        {
            break;
        }
        if (fat_get(ctx, clus, &clus) != 0)
        {
            return -1;
        }
    }
    return -1;
}

/* Ensure a directory exists under parent (or root when
 * parent_clus == FAT_ROOT_CLUS and name == NULL semantics unused);
 * returns its first cluster. */
static int
dir_ensure(const FATCTX *ctx, uint32_t parent_clus, const char *name,
           uint32_t *out_clus, int *created)
{
    uint8_t ent[32];
    uint64_t off;
    uint8_t alias[11];
    uint8_t lfn[32 * 3];
    int nlfn = 0;
    uint32_t new_clus = 0;
    uint32_t clus;
    uint32_t s;
    int i;

    *created = 0;
    if (dir_lookup(ctx, parent_clus, name, &off, ent) == 0)
    {
        if ((ent[11] & ATTR_DIR) == 0)
        {
            set_err(NULL, 0, "");
            return -1;                      /* exists as file */
        }
        clus = ((uint32_t)get_le16(ent + 20) << 16) |
               get_le16(ent + 26);
        if (clus < 2)
        {
            clus = FAT_ROOT_CLUS;           /* degenerate root */
        }
        *out_clus = clus;
        return 0;
    }

    if (make_alias(ctx, parent_clus, name, alias) != 0)
    {
        return -1;
    }
    /* Build LFN + 8.3 dir entry, allocate one cluster for the dir. */
    {
        size_t len = strlen(name);
        uint8_t chk = lfn_checksum(alias);
        int slots = (int)((len + 12) / 13);
        int seq;

        memset(lfn, 0, sizeof(lfn));
        for (seq = slots; seq >= 1; seq--)
        {
            uint8_t *p = lfn + (size_t)(slots - seq) * 32u;
            size_t base = (size_t)(seq - 1) * 13;
            static const uint8_t pos[13] = {
                1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
            };
            int j;

            memset(p, 0, 32);
            p[0] = (uint8_t)((seq == slots) ?
                             (LFN_LAST | (unsigned)seq) :
                             (unsigned)seq);
            p[11] = ATTR_LFN;
            p[13] = chk;
            for (j = 0; j < 13; j++)
            {
                size_t idx = base + (size_t)j;
                uint8_t ch = (idx < len) ? (uint8_t)name[idx] : 0;

                p[pos[j]] = ch;             /* case preserved */
                p[pos[j] + 1] = 0;
            }
        }
        nlfn = slots;
    }

    if (fat_alloc_chain(ctx, 1, &new_clus) != 0)
    {
        return -1;
    }
    /* zero the new dir cluster */
    {
        uint8_t *z = calloc(1, (size_t)ctx->spc * FAT_SECTOR);

        if (z == NULL)
        {
            return -1;
        }
        if (pwrite_full(ctx->fd, z, (size_t)ctx->spc * FAT_SECTOR,
                        clus_off(ctx, new_clus)) != 0)
        {
            free(z);
            return -1;
        }
        free(z);
    }

    /* find free entries in parent */
    {
        uint64_t slot = 0;
        int found = 0;
        uint32_t pclus = parent_clus;
        uint32_t last = parent_clus;

        while (pclus >= 2 && pclus < FAT_EOC && !found)
        {
            for (s = 0; s < ctx->spc && !found; s++)
            {
                uint8_t sec[FAT_SECTOR];
                uint64_t base = clus_off(ctx, pclus) +
                                (uint64_t)s * FAT_SECTOR;
                uint32_t e;

                if (pread_full(ctx->fd, sec, sizeof(sec), base) != 0)
                {
                    return -1;
                }
                for (e = 0; e < FAT_SECTOR / 32u; e++)
                {
                    if (sec[e * 32u] == 0x00 || sec[e * 32u] == 0xE5)
                    {
                        slot = base + (uint64_t)e * 32u;
                        found = 1;
                        break;
                    }
                }
            }
            last = pclus;
            if (parent_clus == FAT_ROOT_CLUS)
            {
                break;
            }
            if (fat_get(ctx, pclus, &pclus) != 0)
            {
                return -1;
            }
        }
        if (!found)
        {
            /* extend the directory by one cluster */
            uint32_t ext = 0;
            uint8_t *z;
            uint32_t t = last;

            if (fat_alloc_chain(ctx, 1, &ext) != 0)
            {
                return -1;
            }
            z = calloc(1, (size_t)ctx->spc * FAT_SECTOR);
            if (z == NULL)
            {
                return -1;
            }
            if (pwrite_full(ctx->fd, z, (size_t)ctx->spc * FAT_SECTOR,
                            clus_off(ctx, ext)) != 0)
            {
                free(z);
                return -1;
            }
            free(z);
            while (t >= 2 && t < FAT_EOC)
            {
                uint32_t nv;

                if (fat_get(ctx, t, &nv) != 0)
                {
                    return -1;
                }
                if (nv >= FAT_EOC)
                {
                    if (fat_set(ctx, t, ext) != 0)
                    {
                        return -1;
                    }
                    break;
                }
                t = nv;
            }
            slot = clus_off(ctx, ext);
        }

        /* write LFN entries then the 8.3 dir entry */
        for (i = 0; i < nlfn; i++)
        {
            if (pwrite_full(ctx->fd, lfn + (size_t)i * 32u, 32,
                            slot + (uint64_t)i * 32u) != 0)
            {
                return -1;
            }
        }
        memset(ent, 0, 32);
        memcpy(ent, alias, 11);
        ent[11] = ATTR_DIR;
        put_le16(ent + 20, (new_clus >> 16) & 0xFFFF);
        put_le16(ent + 26, new_clus & 0xFFFF);
        if (pwrite_full(ctx->fd, ent, 32,
                        slot + (uint64_t)nlfn * 32u) != 0)
        {
            return -1;
        }
    }

    *out_clus = new_clus;
    *created = 1;
    return 0;
}

/* Walk an absolute path to its parent dir cluster + leaf name. */
static int
path_walk(const FATCTX *ctx, const char *path, int ensure,
          uint32_t *parent_clus, char *leaf, size_t leafsz)
{
    char buf[VMFAT_MAX_PATH];
    char *save = NULL;
    char *tok;
    uint32_t dir = FAT_ROOT_CLUS;
    size_t path_len;

    if (path == NULL || path[0] != '/' || path[1] == '\0')
    {
        return -1;
    }
    path_len = strlen(path);
    if (path_len >= sizeof(buf))
    {
        return -1;
    }
    memcpy(buf, path, path_len + 1);

    tok = strtok_r(buf + 1, "/", &save);
    while (tok != NULL)
    {
        char *next = strtok_r(NULL, "/", &save);

        if (next == NULL)
        {
            if (strlen(tok) >= leafsz)
            {
                return -1;
            }
            snprintf(leaf, leafsz, "%s", tok);
            break;
        }
        if (ensure)
        {
            int created = 0;
            uint32_t nd;

            if (dir_ensure(ctx, dir, tok, &nd, &created) != 0)
            {
                return -1;
            }
            dir = nd;
        }
        else
        {
            uint8_t ent[32];
            uint64_t off;
            uint32_t nd;

            if (dir_lookup(ctx, dir, tok, &off, ent) != 0 ||
                (ent[11] & ATTR_DIR) == 0)
            {
                return -1;
            }
            nd = ((uint32_t)get_le16(ent + 20) << 16) |
                 get_le16(ent + 26);
            dir = (nd >= 2) ? nd : FAT_ROOT_CLUS;
        }
        tok = next;
    }
    if (leaf[0] == '\0')
    {
        return -1;                          /* trailing slash etc. */
    }
    *parent_clus = dir;
    return 0;
}

/* ---------------- public: read / write ---------------- */

int
vmfat_valid_path(const char *path, char *err, size_t errsz)
{
    size_t len;
    size_t i;
    int comps = 0;
    size_t comp_len = 0;

    if (path == NULL || path[0] != '/')
    {
        set_err(err, errsz, "destination path must be absolute");
        return -1;
    }
    len = strlen(path);
    if (len < 2 || len >= VMFAT_MAX_PATH)
    {
        set_err(err, errsz, "destination path length out of range");
        return -1;
    }
    if (path[len - 1] == '/')
    {
        set_err(err, errsz, "destination path must name a file");
        return -1;
    }

    for (i = 1; i < len; i++)
    {
        unsigned char c = (unsigned char)path[i];

        if (c == '/')
        {
            if (comp_len == 0)
            {
                set_err(err, errsz, "empty path component");
                return -1;
            }
            comps++;
            comp_len = 0;
            continue;
        }
        if (c < 0x20 || c >= 0x7F)
        {
            set_err(err, errsz,
                    "destination paths must be printable ASCII");
            return -1;
        }
        if (strchr("\\:*?\"<>|", c) != NULL)
        {
            set_err(err, errsz,
                    "destination path contains a FAT-invalid "
                    "character");
            return -1;
        }
        if (c == '.' && comp_len == 1 && path[i - 1] == '/')
        {
            /* "." component */
            set_err(err, errsz, "'.' path component rejected");
            return -1;
        }
        comp_len++;
        if (comp_len > 255)
        {
            set_err(err, errsz, "path component too long");
            return -1;
        }
    }
    if (comp_len == 0)
    {
        set_err(err, errsz, "empty path component");
        return -1;
    }
    comps++;
    if (comps > 64)
    {
        set_err(err, errsz, "path too deeply nested");
        return -1;
    }
    if (strstr(path, "/../") != NULL || strstr(path, "/..") == path)
    {
        set_err(err, errsz, "path traversal rejected");
        return -1;
    }
    return 0;
}

int
vmfat_read_file(int fd, uint64_t part_off, uint64_t part_size,
                const char *path, uint8_t **out, size_t *out_len,
                char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t dir;
    uint8_t ent[32];
    uint64_t off;
    char leaf[256];
    uint32_t clus;
    uint32_t size;
    uint8_t *buf;
    size_t got = 0;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 0, &dir, leaf, sizeof(leaf)) != 0)
    {
        set_err(err, errsz, "path not found");
        return -1;
    }
    if (dir_lookup(&ctx, dir, leaf, &off, ent) != 0)
    {
        set_err(err, errsz, "file not found");
        return -1;
    }
    if ((ent[11] & ATTR_DIR) != 0)
    {
        set_err(err, errsz, "path is a directory");
        return -1;
    }

    size = get_le32(ent + 28);
    clus = ((uint32_t)get_le16(ent + 20) << 16) | get_le16(ent + 26);

    buf = malloc(size > 0 ? size : 1);
    if (buf == NULL)
    {
        set_err(err, errsz, "out of memory");
        return -1;
    }
    while (got < size)
    {
        uint64_t c_off = clus_off(&ctx, clus);
        size_t chunk = (size_t)ctx.spc * FAT_SECTOR;

        if (chunk > size - got)
        {
            chunk = size - got;
        }
        if (clus < 2 || clus >= ctx.cluster_count + 2 ||
            pread_full(fd, buf + got, chunk, c_off) != 0)
        {
            set_err(err, errsz, "read failed (broken cluster chain)");
            free(buf);
            return -1;
        }
        got += chunk;
        if (got < size)
        {
            uint32_t nv;

            if (fat_get(&ctx, clus, &nv) != 0 || nv >= FAT_EOC || nv < 2)
            {
                set_err(err, errsz, "cluster chain too short");
                free(buf);
                return -1;
            }
            clus = nv;
        }
    }

    *out = buf;
    *out_len = size;
    return 0;
}

int
vmfat_write_file(int fd, uint64_t part_off, uint64_t part_size,
                 const char *path, const uint8_t *data, size_t len,
                 int allow_overwrite, char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t dir;
    uint8_t ent[32];
    uint64_t ent_off = 0;
    char leaf[256];
    uint8_t alias[11];
    int have_entry = 0;
    uint32_t need;
    uint32_t new_clus = 0;
    size_t done = 0;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 1, &dir, leaf, sizeof(leaf)) != 0)
    {
        set_err(err, errsz, "cannot create destination directories");
        return -1;
    }

    have_entry = (dir_lookup(&ctx, dir, leaf, &ent_off, ent) == 0);
    if (have_entry && (ent[11] & ATTR_DIR) != 0)
    {
        set_err(err, errsz, "destination exists as a directory");
        return -1;
    }
    if (have_entry && !allow_overwrite)
    {
        /* identical content is fine (idempotent), differing is not */
        uint8_t *old = NULL;
        size_t old_len = 0;

        if (vmfat_read_file(fd, part_off, part_size, path,
                            &old, &old_len, NULL, 0) == 0)
        {
            if (old_len == len && memcmp(old, data, len) == 0)
            {
                free(old);
                return 0;                   /* already correct */
            }
            free(old);
        }
        set_err(err, errsz,
                "destination exists with different content "
                "(refusing to overwrite without force)");
        return -1;
    }

    need = (uint32_t)((len + (size_t)ctx.spc * FAT_SECTOR - 1u) /
                      ((size_t)ctx.spc * FAT_SECTOR));
    if (need == 0)
    {
        need = 1;                           /* zero-length file */
    }
    if (fat_alloc_chain(&ctx, need, &new_clus) != 0)
    {
        set_err(err, errsz, "not enough free space on the EFI volume");
        return -1;
    }

    /* Step 2: fill the chain. */
    {
        uint32_t clus = new_clus;
        uint32_t left = need;

        while (left > 0 && done < (len > 0 ? len : 1))
        {
            size_t chunk = (size_t)ctx.spc * FAT_SECTOR;

            if (chunk > len - done)
            {
                chunk = len - done;
            }
            if (chunk > 0 &&
                pwrite_full(fd, data + done, chunk,
                            clus_off(&ctx, clus)) != 0)
            {
                set_err(err, errsz, "writing payload failed");
                return -1;
            }
            done += chunk;
            left--;
            if (left > 0)
            {
                uint32_t nv;

                if (fat_get(&ctx, clus, &nv) != 0 || nv >= FAT_EOC)
                {
                    set_err(err, errsz, "broken chain during write");
                    return -1;
                }
                clus = nv;
            }
        }
    }

    /* Step 3: read back and verify before publishing. */
    if (len > 0)
    {
        uint32_t clus = new_clus;
        size_t got = 0;
        uint8_t *tmp = malloc(len);

        if (tmp == NULL)
        {
            set_err(err, errsz, "out of memory");
            return -1;
        }
        while (got < len)
        {
            size_t chunk = (size_t)ctx.spc * FAT_SECTOR;

            if (chunk > len - got)
            {
                chunk = len - got;
            }
            if (pread_full(fd, tmp + got, chunk,
                           clus_off(&ctx, clus)) != 0)
            {
                set_err(err, errsz, "read-back failed");
                free(tmp);
                return -1;
            }
            got += chunk;
            if (got < len)
            {
                uint32_t nv;

                if (fat_get(&ctx, clus, &nv) != 0 ||
                    nv >= FAT_EOC || nv < 2)
                {
                    set_err(err, errsz, "read-back chain too short");
                    free(tmp);
                    return -1;
                }
                clus = nv;
            }
        }
        if (memcmp(tmp, data, len) != 0)
        {
            set_err(err, errsz,
                    "read-back verification failed "
                    "(payload changed on disk)");
            free(tmp);
            return -1;
        }
        free(tmp);
    }

    /* Step 4: create or update the directory entry (the publish). */
    if (have_entry)
    {
        put_le16(ent + 20, (new_clus >> 16) & 0xFFFF);
        put_le16(ent + 26, new_clus & 0xFFFF);
        put_le32(ent + 28, (uint32_t)len);
        if (pwrite_full(fd, ent, 32, ent_off) != 0)
        {
            set_err(err, errsz, "publishing directory entry failed");
            return -1;
        }
    }
    else
    {
        uint8_t lfn[32 * 3];
        int slots;
        int seq;
        uint64_t slot = 0;
        int found = 0;
        uint32_t pclus = dir;
        uint32_t last = dir;
        uint32_t s;

        if (make_alias(&ctx, dir, leaf, alias) != 0)
        {
            set_err(err, errsz, "cannot allocate a unique 8.3 alias");
            return -1;
        }
        {
            size_t len2 = strlen(leaf);
            uint8_t chk = lfn_checksum(alias);

            slots = (int)((len2 + 12) / 13);
            memset(lfn, 0, sizeof(lfn));
            for (seq = slots; seq >= 1; seq--)
            {
                uint8_t *p = lfn + (size_t)(slots - seq) * 32u;
                size_t base = (size_t)(seq - 1) * 13;
                static const uint8_t pos[13] = {
                    1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
                };
                int j;

                memset(p, 0, 32);
                p[0] = (uint8_t)((seq == slots) ?
                                 (LFN_LAST | (unsigned)seq) :
                                 (unsigned)seq);
                p[11] = ATTR_LFN;
                p[13] = chk;
                for (j = 0; j < 13; j++)
                {
                    size_t idx = base + (size_t)j;
                    uint8_t ch = (idx < len2) ?
                                 (uint8_t)leaf[idx] : 0;

                    p[pos[j]] = ch;         /* case preserved */
                    p[pos[j] + 1] = 0;
                }
            }
        }

        while (pclus >= 2 && pclus < FAT_EOC && !found)
        {
            for (s = 0; s < ctx.spc && !found; s++)
            {
                uint8_t sec[FAT_SECTOR];
                uint64_t base = clus_off(&ctx, pclus) +
                                (uint64_t)s * FAT_SECTOR;
                uint32_t e;

                if (pread_full(fd, sec, sizeof(sec), base) != 0)
                {
                    set_err(err, errsz, "reading directory failed");
                    return -1;
                }
                for (e = 0; e < FAT_SECTOR / 32u; e++)
                {
                    if (sec[e * 32u] == 0x00 || sec[e * 32u] == 0xE5)
                    {
                        slot = base + (uint64_t)e * 32u;
                        found = 1;
                        break;
                    }
                }
            }
            last = pclus;
            if (dir == FAT_ROOT_CLUS)
            {
                break;
            }
            if (fat_get(&ctx, pclus, &pclus) != 0)
            {
                return -1;
            }
        }
        if (!found)
        {
            uint32_t ext = 0;
            uint8_t *z;
            uint32_t t = last;

            if (fat_alloc_chain(&ctx, 1, &ext) != 0)
            {
                set_err(err, errsz, "directory full");
                return -1;
            }
            z = calloc(1, (size_t)ctx.spc * FAT_SECTOR);
            if (z == NULL)
            {
                return -1;
            }
            if (pwrite_full(fd, z, (size_t)ctx.spc * FAT_SECTOR,
                            clus_off(&ctx, ext)) != 0)
            {
                free(z);
                return -1;
            }
            free(z);
            while (t >= 2 && t < FAT_EOC)
            {
                uint32_t nv;

                if (fat_get(&ctx, t, &nv) != 0)
                {
                    return -1;
                }
                if (nv >= FAT_EOC)
                {
                    if (fat_set(&ctx, t, ext) != 0)
                    {
                        return -1;
                    }
                    break;
                }
                t = nv;
            }
            slot = clus_off(&ctx, ext);
        }

        for (seq = 0; seq < slots; seq++)
        {
            if (pwrite_full(fd, lfn + (size_t)seq * 32u, 32,
                            slot + (uint64_t)seq * 32u) != 0)
            {
                set_err(err, errsz, "writing LFN entry failed");
                return -1;
            }
        }
        memset(ent, 0, 32);
        memcpy(ent, alias, 11);
        ent[11] = 0x20;                     /* archive */
        put_le16(ent + 20, (new_clus >> 16) & 0xFFFF);
        put_le16(ent + 26, new_clus & 0xFFFF);
        put_le32(ent + 28, (uint32_t)len);
        if (pwrite_full(fd, ent, 32,
                        slot + (uint64_t)slots * 32u) != 0)
        {
            set_err(err, errsz, "writing directory entry failed");
            return -1;
        }
    }

    (void)alias;
    return 0;
}

/* ============================================================
 * File-operation surface (FUSE support)
 *
 * Unlike the helpers above, these functions set errno explicitly
 * on failure so the FUSE layer can map errors to POSIX codes.
 * See vm/include/vmfat.h and vm/spec.md for the honest limits.
 * ============================================================ */

/* POSIX errno + message. */
static int
fail_errno(char *err, size_t errsz, int code, const char *msg)
{
    errno = code;
    set_err(err, errsz, msg);
    return -1;
}

/* Write a whole buffer to an arbitrary fd (no offset). */
static int
write_all(int fd, const uint8_t *buf, size_t len)
{
    size_t done = 0;

    while (done < len)
    {
        ssize_t w = write(fd, buf + done, len - done);

        if (w <= 0)
        {
            return -1;
        }
        done += (size_t)w;
    }
    return 0;
}

/* FAT date/time (local time, 2 s resolution) <-> unix seconds. */
static int64_t
fat_time_decode(uint32_t d, uint32_t t)
{
    struct tm tm;
    time_t tt;

    if (d < 0x0021u)
    {
        return 0;                           /* before 1980 / unset */
    }
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = (int)((d >> 9) & 0x7Fu) + 80;
    tm.tm_mon  = (int)((d >> 5) & 0x0Fu) - 1;
    tm.tm_mday = (int)(d & 0x1Fu);
    tm.tm_hour = (int)((t >> 11) & 0x1Fu);
    tm.tm_min  = (int)((t >> 5) & 0x3Fu);
    tm.tm_sec  = (int)((t & 0x1Fu) * 2);
    tm.tm_isdst = -1;
    tt = mktime(&tm);
    return (tt == (time_t)-1) ? 0 : (int64_t)tt;
}

static void
fat_time_encode(int64_t when, uint32_t *d, uint32_t *t)
{
    struct tm tm;
    time_t tt = (time_t)when;

    if (when < 315532800)                   /* 1980-01-01T00:00:00 */
    {
        tt = 315532800;
    }
    if (localtime_r(&tt, &tm) == NULL)
    {
        *d = 0x0021u;
        *t = 0;
        return;
    }
    if (tm.tm_year > 127)
    {
        tm.tm_year = 127;
    }
    *d = (uint32_t)(((tm.tm_year - 80) << 9) |
                    (((tm.tm_mon + 1) & 0x0F) << 5) |
                    (tm.tm_mday & 0x1F));
    *t = (uint32_t)(((tm.tm_hour & 0x1F) << 11) |
                    ((tm.tm_min & 0x3F) << 5) |
                    ((tm.tm_sec / 2) & 0x1F));
}

/* Free a whole cluster chain (both FAT copies), then bump FSInfo. */
static int
free_chain(const FATCTX *ctx, uint32_t first, uint32_t *freed)
{
    uint32_t c = first;
    uint32_t n = 0;

    if (first < 2)
    {
        *freed = 0;
        return 0;
    }
    while (c >= 2 && c < FAT_EOC)
    {
        uint32_t nxt;

        if (fat_get(ctx, c, &nxt) != 0 || fat_set(ctx, c, 0) != 0)
        {
            *freed = n;
            return -1;
        }
        n++;
        if (n > ctx->cluster_count)
        {
            *freed = n;
            return -1;                      /* chain loop */
        }
        c = nxt;
    }
    *freed = n;
    if (n > 0)
    {
        (void)fsinfo_add_free(ctx, n);
    }
    return 0;
}

/* Length of a cluster chain (loop-guarded). */
static int
chain_len(const FATCTX *ctx, uint32_t first, uint32_t *len_out)
{
    uint32_t c = first;
    uint32_t n = 0;

    while (c >= 2 && c < FAT_EOC)
    {
        uint32_t nxt;

        if (fat_get(ctx, c, &nxt) != 0)
        {
            return -1;
        }
        n++;
        if (n > ctx->cluster_count)
        {
            return -1;
        }
        c = nxt;
    }
    *len_out = n;
    return 0;
}

/* Zero-fill `count` clusters starting at first (chain must exist). */
static int
zero_clusters(const FATCTX *ctx, uint32_t first, uint32_t count)
{
    uint8_t *z = calloc(1, (size_t)ctx->spc * FAT_SECTOR);
    uint32_t c = first;
    uint32_t i;

    if (z == NULL)
    {
        return -1;
    }
    for (i = 0; i < count; i++)
    {
        if (c < 2 || c >= FAT_EOC ||
            pwrite_full(ctx->fd, z, (size_t)ctx->spc * FAT_SECTOR,
                        clus_off(ctx, c)) != 0)
        {
            free(z);
            return -1;
        }
        if (i + 1 < count)
        {
            uint32_t nv;

            if (fat_get(ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
            {
                free(z);
                return -1;
            }
            c = nv;
        }
    }
    free(z);
    return 0;
}

/* Zero the byte range [from, to) inside an existing cluster chain.
 * Used when a file grows: bytes between the old and new end must
 * read as zeros, even when the extension stays inside the last
 * cluster (whose tail still holds stale data from beyond EOF). */
static int
zero_range(const FATCTX *ctx, uint32_t first, uint64_t from, uint64_t to)
{
    uint64_t clus_bytes = (uint64_t)ctx->spc * FAT_SECTOR;
    uint64_t skip = from / clus_bytes;
    uint64_t pos = from % clus_bytes;
    uint64_t abs = from;
    uint32_t c = first;
    uint8_t z[FAT_SECTOR];
    uint64_t i;

    if (to <= from)
    {
        return 0;
    }
    if (first < 2)
    {
        return -1;
    }
    memset(z, 0, sizeof(z));
    for (i = 0; i < skip; i++)
    {
        uint32_t nv;

        if (fat_get(ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
        {
            return -1;
        }
        c = nv;
    }
    while (abs < to)
    {
        size_t chunk = FAT_SECTOR;

        if ((uint64_t)chunk > clus_bytes - pos)
        {
            chunk = (size_t)(clus_bytes - pos);
        }
        if ((uint64_t)chunk > to - abs)
        {
            chunk = (size_t)(to - abs);
        }
        if (pwrite_full(ctx->fd, z, chunk, clus_off(ctx, c) + pos) != 0)
        {
            return -1;
        }
        abs += chunk;
        pos += chunk;
        if (pos == clus_bytes && abs < to)
        {
            uint32_t nv;

            if (fat_get(ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
            {
                return -1;
            }
            c = nv;
            pos = 0;
        }
    }
    return 0;
}

/* Full lookup result: the short-entry offset plus the LFN run that
 * owns it (needed to delete or rename the whole entry set). */
typedef struct
{
    uint64_t short_off;
    uint64_t lfn_first;         /* == short_off when no LFN run */
    int      has_lfn;
    uint8_t  ent[32];
} FATLOOKUP;

/* Full lookup of one entry in a directory cluster chain. */
static int
dir_find_full(const FATCTX *ctx, uint32_t dir_clus, const char *leaf,
              FATLOOKUP *out)
{
    uint8_t lfn_acc[VMFAT_LFN_MAX * 2 + 4];
    int have_run = 0;
    uint8_t run_chk = 0;
    uint64_t run_first = 0;
    uint32_t clus = dir_clus;

    memset(lfn_acc, 0, sizeof(lfn_acc));
    while (clus >= 2 && clus < FAT_EOC)
    {
        uint32_t s;

        for (s = 0; s < ctx->spc; s++)
        {
            uint8_t sec[FAT_SECTOR];
            uint64_t base = clus_off(ctx, clus) + (uint64_t)s * FAT_SECTOR;
            uint32_t e;

            if (pread_full(ctx->fd, sec, sizeof(sec), base) != 0)
            {
                return -1;
            }
            for (e = 0; e < FAT_SECTOR / 32u; e++)
            {
                uint8_t *p = sec + (size_t)e * 32u;

                if (p[0] == 0x00)
                {
                    return -1;              /* end of dir */
                }
                if (p[0] == 0xE5)
                {
                    have_run = 0;
                    continue;
                }
                if ((p[11] & ATTR_LFN) == ATTR_LFN)
                {
                    int seq = p[0] & 0x1F;

                    if ((p[0] & LFN_LAST) != 0)
                    {
                        memset(lfn_acc, 0, sizeof(lfn_acc));
                        run_chk = p[13];
                        run_first = base + (uint64_t)e * 32u;
                        have_run = 1;
                    }
                    if (!have_run || p[13] != run_chk ||
                        seq < 1 || seq > (int)VMFAT_LFN_MAX)
                    {
                        have_run = 0;
                        continue;
                    }
                    {
                        size_t base2 = (size_t)(seq - 1) * 13;
                        static const uint8_t pos[13] = {
                            1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
                        };
                        int j;

                        for (j = 0; j < 13; j++)
                        {
                            size_t idx = base2 + (size_t)j;

                            if (idx < sizeof(lfn_acc) / 2)
                            {
                                lfn_acc[2 * idx] = p[pos[j]];
                                lfn_acc[2 * idx + 1] = p[pos[j] + 1];
                            }
                        }
                    }
                    continue;
                }
                if ((p[11] & ATTR_VOLUME) != 0)
                {
                    have_run = 0;
                    continue;
                }
                /* the short entry carries no checksum (byte 13 is
                 * the create-time-tenth), so a self-consistent run
                 * immediately ahead of this entry is trusted */
                if (have_run && lfn_name_eq(lfn_acc, leaf))
                {
                    out->short_off = base + (uint64_t)e * 32u;
                    out->lfn_first = run_first;
                    out->has_lfn = 1;
                    memcpy(out->ent, p, 32);
                    return 0;
                }
                have_run = 0;
            }
        }
        if (clus == FAT_ROOT_CLUS)
        {
            break;
        }
        if (fat_get(ctx, clus, &clus) != 0)
        {
            return -1;
        }
    }
    return -1;
}

/* Resolve a full non-root path to its entry (parent walk + lookup). */
static int
path_lookup(const FATCTX *ctx, const char *path,
            uint8_t ent[32], uint64_t *ent_off)
{
    uint32_t parent;
    char leaf[256];

    if (path_walk(ctx, path, 0, &parent, leaf, sizeof(leaf)) != 0)
    {
        return -1;
    }
    return dir_lookup(ctx, parent, leaf, ent_off, ent);
}

/* Is a directory cluster chain empty (no live entries)? */
static int
dir_is_empty(const FATCTX *ctx, uint32_t dir_clus)
{
    uint32_t clus = dir_clus;

    while (clus >= 2 && clus < FAT_EOC)
    {
        uint32_t s;

        for (s = 0; s < ctx->spc; s++)
        {
            uint8_t sec[FAT_SECTOR];
            uint64_t off = clus_off(ctx, clus) + (uint64_t)s * FAT_SECTOR;
            uint32_t e;

            if (pread_full(ctx->fd, sec, sizeof(sec), off) != 0)
            {
                return -1;
            }
            for (e = 0; e < FAT_SECTOR / 32u; e++)
            {
                uint8_t first = sec[(size_t)e * 32u];

                if (first == 0x00)
                {
                    return 1;               /* end of dir */
                }
                if (first == 0xE5)
                {
                    continue;               /* deleted */
                }
                return 0;                   /* any live entry */
            }
        }
        if (clus == FAT_ROOT_CLUS)
        {
            break;
        }
        if (fat_get(ctx, clus, &clus) != 0)
        {
            return -1;
        }
    }
    return 1;
}

/* Find `needed` consecutive free slots (0x00/0xE5) inside one cluster
 * of the directory; extends the chain by one cluster when no run is
 * found.  Returns the slot offset. */
static int
dir_alloc_slots(const FATCTX *ctx, uint32_t dir_clus, int needed,
                uint64_t *slot_out)
{
    uint32_t pclus = dir_clus;
    uint32_t last = dir_clus;

    while (pclus >= 2 && pclus < FAT_EOC)
    {
        uint32_t s;
        int run = 0;
        uint64_t run_start = 0;

        for (s = 0; s < ctx->spc; s++)
        {
            uint8_t sec[FAT_SECTOR];
            uint64_t base = clus_off(ctx, pclus) + (uint64_t)s * FAT_SECTOR;
            uint32_t e;

            if (pread_full(ctx->fd, sec, sizeof(sec), base) != 0)
            {
                return -1;
            }
            for (e = 0; e < FAT_SECTOR / 32u; e++)
            {
                uint8_t first = sec[(size_t)e * 32u];

                if (first == 0x00 || first == 0xE5)
                {
                    if (run == 0)
                    {
                        run_start = base + (uint64_t)e * 32u;
                    }
                    run++;
                    if (run >= needed)
                    {
                        *slot_out = run_start;
                        return 0;
                    }
                }
                else
                {
                    run = 0;
                }
            }
        }
        last = pclus;
        if (dir_clus == FAT_ROOT_CLUS)
        {
            break;
        }
        if (fat_get(ctx, pclus, &pclus) != 0)
        {
            return -1;
        }
    }

    /* extend the chain by one cluster */
    if ((size_t)needed * 32u > (size_t)ctx->spc * FAT_SECTOR)
    {
        return -1;
    }
    {
        uint32_t ext = 0;
        uint8_t *z = calloc(1, (size_t)ctx->spc * FAT_SECTOR);

        if (z == NULL || fat_alloc_chain(ctx, 1, &ext) != 0)
        {
            free(z);
            return -1;
        }
        if (pwrite_full(ctx->fd, z, (size_t)ctx->spc * FAT_SECTOR,
                        clus_off(ctx, ext)) != 0 ||
            fat_set(ctx, last, ext) != 0)
        {
            free(z);
            return -1;
        }
        free(z);
        *slot_out = clus_off(ctx, ext);
    }
    return 0;
}

/* Build one entry set (LFN slots + the 8.3 entry) at `slot`.  The
 * LFN keeps the original name case; the 8.3 alias is uppercased. */
static int
write_entry_set(const FATCTX *ctx, uint64_t slot, const char *name,
                const uint8_t alias[11], uint8_t attr,
                uint32_t first_clus, uint32_t size, int64_t mtime)
{
    uint8_t lfn[32 * (VMFAT_LFN_MAX / 13 + 2)];
    size_t len = strlen(name);
    uint8_t chk = lfn_checksum(alias);
    int slots;
    int seq;

    if (len == 0 || len > VMFAT_LFN_MAX)
    {
        return -1;
    }
    slots = (int)((len + 12) / 13);
    memset(lfn, 0, sizeof(lfn));
    for (seq = slots; seq >= 1; seq--)
    {
        uint8_t *p = lfn + (size_t)(slots - seq) * 32u;
        size_t base = (size_t)(seq - 1) * 13;
        static const uint8_t pos[13] = {
            1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
        };
        int j;

        memset(p, 0, 32);
        p[0] = (uint8_t)((seq == slots) ?
                         (LFN_LAST | (unsigned)seq) : (unsigned)seq);
        p[11] = ATTR_LFN;
        p[13] = chk;
        for (j = 0; j < 13; j++)
        {
            size_t idx = base + (size_t)j;
            uint8_t ch = (idx < len) ? (uint8_t)name[idx] : 0;

            p[pos[j]] = ch;                 /* case preserved */
            p[pos[j] + 1] = 0;
        }
    }
    for (seq = 0; seq < slots; seq++)
    {
        if (pwrite_full(ctx->fd, lfn + (size_t)seq * 32u, 32,
                        slot + (uint64_t)seq * 32u) != 0)
        {
            return -1;
        }
    }

    {
        uint8_t ent[32];
        uint32_t d;
        uint32_t t;

        fat_time_encode(mtime, &d, &t);
        memset(ent, 0, 32);
        memcpy(ent, alias, 11);
        ent[11] = attr;
        put_le16(ent + 22, t);
        put_le16(ent + 24, d);
        put_le16(ent + 20, (first_clus >> 16) & 0xFFFF);
        put_le16(ent + 26, first_clus & 0xFFFF);
        put_le32(ent + 28, size);
        if (pwrite_full(ctx->fd, ent, 32,
                        slot + (uint64_t)slots * 32u) != 0)
        {
            return -1;
        }
    }
    return 0;
}

/* Decode an accumulated LFN name (UTF-16LE ASCII subset) to a
 * display string; non-ASCII units become '?'. */
static void
lfn_decode(const uint8_t *acc, char *out, size_t outsz)
{
    size_t o = 0;
    size_t i;

    for (i = 0; i < VMFAT_LFN_MAX; i++)
    {
        uint8_t lo = acc[2 * i];
        uint8_t hi = acc[2 * i + 1];

        if (lo == 0 && hi == 0)
        {
            break;
        }
        if (hi != 0 || lo < 0x20 || lo >= 0x7F)
        {
            if (o + 1 < outsz)
            {
                out[o++] = '?';
            }
            continue;
        }
        if (o + 1 < outsz)
        {
            out[o++] = (char)lo;
        }
    }
    out[(o < outsz) ? o : outsz - 1] = '\0';
}

/* Parse a raw 8.3 entry into "NAME.EXT" display form. */
static void
short_name(const uint8_t *ent, char *out, size_t outsz)
{
    char stem[9];
    char ext[4];
    size_t o = 0;
    int si = 0;
    int ei = 0;
    int i;

    for (i = 0; i < 8 && ent[i] != ' '; i++)
    {
        stem[si++] = (char)ent[i];
    }
    stem[si] = '\0';
    for (i = 8; i < 11 && ent[i] != ' '; i++)
    {
        ext[ei++] = (char)ent[i];
    }
    ext[ei] = '\0';

    for (i = 0; stem[i] != '\0' && o + 1 < outsz; i++)
    {
        out[o++] = stem[i];
    }
    if (ei > 0 && o + 1 < outsz)
    {
        out[o++] = '.';
    }
    for (i = 0; ext[i] != '\0' && o + 1 < outsz; i++)
    {
        out[o++] = ext[i];
    }
    out[o] = '\0';
}

/* ---------------- public: list / stat / mkdir ---------------- */

int
vmfat_list(int fd, uint64_t part_off, uint64_t part_size,
           const char *dir_path, VMFAT_ENT *out, int max, int *count,
           char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t dir = FAT_ROOT_CLUS;
    uint8_t lfn_acc[VMFAT_LFN_MAX * 2 + 4];
    int have_run = 0;
    uint8_t run_chk = 0;
    int n = 0;
    uint32_t clus;

    *count = 0;
    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(dir_path, "/") != 0)
    {
        uint8_t ent[32];
        uint64_t off;
        uint32_t c;

        if (vmfat_valid_path(dir_path, err, errsz) != 0)
        {
            return -1;
        }
        if (path_lookup(&ctx, dir_path, ent, &off) != 0)
        {
            return fail_errno(err, errsz, ENOENT, "directory not found");
        }
        if ((ent[11] & ATTR_DIR) == 0)
        {
            return fail_errno(err, errsz, ENOTDIR, "not a directory");
        }
        c = ((uint32_t)get_le16(ent + 20) << 16) | get_le16(ent + 26);
        dir = (c >= 2) ? c : FAT_ROOT_CLUS;
    }

    memset(lfn_acc, 0, sizeof(lfn_acc));
    clus = dir;
    while (clus >= 2 && clus < FAT_EOC)
    {
        uint32_t s;

        for (s = 0; s < ctx.spc; s++)
        {
            uint8_t sec[FAT_SECTOR];
            uint64_t base = clus_off(&ctx, clus) + (uint64_t)s * FAT_SECTOR;
            uint32_t e;

            if (pread_full(fd, sec, sizeof(sec), base) != 0)
            {
                return fail_errno(err, errsz, EIO,
                                  "reading directory failed");
            }
            for (e = 0; e < FAT_SECTOR / 32u; e++)
            {
                uint8_t *p = sec + (size_t)e * 32u;
                char name[VMFAT_NAME_MAX];

                if (p[0] == 0x00)
                {
                    goto finished;          /* end of directory */
                }
                if (p[0] == 0xE5)
                {
                    have_run = 0;
                    continue;
                }
                if ((p[11] & ATTR_LFN) == ATTR_LFN)
                {
                    int seq = p[0] & 0x1F;

                    if ((p[0] & LFN_LAST) != 0)
                    {
                        memset(lfn_acc, 0, sizeof(lfn_acc));
                        run_chk = p[13];
                        have_run = 1;
                    }
                    if (!have_run || p[13] != run_chk ||
                        seq < 1 || seq > (int)VMFAT_LFN_MAX)
                    {
                        have_run = 0;
                        continue;
                    }
                    {
                        size_t base2 = (size_t)(seq - 1) * 13;
                        static const uint8_t pos[13] = {
                            1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
                        };
                        int j;

                        for (j = 0; j < 13; j++)
                        {
                            size_t idx = base2 + (size_t)j;

                            if (idx < sizeof(lfn_acc) / 2)
                            {
                                lfn_acc[2 * idx] = p[pos[j]];
                                lfn_acc[2 * idx + 1] = p[pos[j] + 1];
                            }
                        }
                    }
                    continue;
                }
                if ((p[11] & ATTR_VOLUME) != 0)
                {
                    have_run = 0;
                    continue;
                }

                if (have_run)
                {
                    lfn_decode(lfn_acc, name, sizeof(name));
                }
                else
                {
                    short_name(p, name, sizeof(name));
                }
                if (name[0] == '\0')
                {
                    have_run = 0;
                    continue;
                }
                if (n >= max)
                {
                    *count = n;
                    return fail_errno(err, errsz, EOVERFLOW,
                                      "directory listing buffer too small");
                }
                memset(&out[n], 0, sizeof(out[n]));
                snprintf(out[n].name, sizeof(out[n].name), "%s", name);
                out[n].is_dir = (p[11] & ATTR_DIR) != 0;
                out[n].size = out[n].is_dir ? 0 : get_le32(p + 28);
                out[n].first_cluster =
                    ((uint32_t)get_le16(p + 20) << 16) | get_le16(p + 26);
                out[n].mtime = fat_time_decode(get_le16(p + 24),
                                               get_le16(p + 22));
                n++;
                have_run = 0;
            }
        }
        if (clus == FAT_ROOT_CLUS)
        {
            break;
        }
        if (fat_get(&ctx, clus, &clus) != 0)
        {
            return fail_errno(err, errsz, EIO, "broken directory chain");
        }
    }

finished:
    *count = n;
    return 0;
}

int
vmfat_stat(int fd, uint64_t part_off, uint64_t part_size,
           const char *path, VMFAT_ENT *out,
           char *err, size_t errsz)
{
    FATCTX ctx;
    uint8_t ent[32];
    uint64_t off;
    const char *leaf;

    memset(out, 0, sizeof(*out));
    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(path, "/") == 0)
    {
        snprintf(out->name, sizeof(out->name), "/");
        out->is_dir = 1;
        return 0;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_lookup(&ctx, path, ent, &off) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "path not found");
    }
    leaf = strrchr(path, '/');
    snprintf(out->name, sizeof(out->name), "%s", leaf ? leaf + 1 : path);
    out->is_dir = (ent[11] & ATTR_DIR) != 0;
    out->size = out->is_dir ? 0 : get_le32(ent + 28);
    out->first_cluster = ((uint32_t)get_le16(ent + 20) << 16) |
                         get_le16(ent + 26);
    out->mtime = fat_time_decode(get_le16(ent + 24), get_le16(ent + 22));
    return 0;
}

int
vmfat_mkdir(int fd, uint64_t part_off, uint64_t part_size,
            const char *path, char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t parent;
    char leaf[256];
    uint8_t alias[11];
    uint8_t dummy[32];
    uint64_t doff;
    uint32_t clus = 0;
    uint64_t slot = 0;
    int slots;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(path, "/") == 0)
    {
        return fail_errno(err, errsz, EEXIST, "already exists");
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 0, &parent, leaf, sizeof(leaf)) != 0)
    {
        return fail_errno(err, errsz, ENOENT,
                          "parent directory not found");
    }
    if (strlen(leaf) > VMFAT_LFN_MAX)
    {
        return fail_errno(err, errsz, ENAMETOOLONG, "name too long");
    }
    if (dir_lookup(&ctx, parent, leaf, &doff, dummy) == 0)
    {
        return fail_errno(err, errsz, EEXIST, "already exists");
    }
    if (make_alias(&ctx, parent, leaf, alias) != 0)
    {
        return fail_errno(err, errsz, ENOSPC, "cannot allocate 8.3 alias");
    }
    if (fat_alloc_chain(&ctx, 1, &clus) != 0)
    {
        return fail_errno(err, errsz, ENOSPC,
                          "not enough free space on the EFI volume");
    }
    if (zero_clusters(&ctx, clus, 1) != 0)
    {
        return fail_errno(err, errsz, EIO, "initialising directory failed");
    }
    slots = (int)((strlen(leaf) + 12) / 13);
    if (dir_alloc_slots(&ctx, parent, slots + 1, &slot) != 0)
    {
        return fail_errno(err, errsz, ENOSPC, "directory is full");
    }
    if (write_entry_set(&ctx, slot, leaf, alias, ATTR_DIR, clus, 0,
                        (int64_t)time(NULL)) != 0)
    {
        return fail_errno(err, errsz, EIO, "writing directory entry failed");
    }
    return 0;
}

/* ---------------- public: remove / rename ---------------- */

/* Mark an entry set (LFN run + short entry) as deleted. */
static int
mark_deleted(const FATCTX *ctx, const FATLOOKUP *lk)
{
    uint8_t del = 0xE5;

    if (lk->has_lfn)
    {
        uint64_t o;

        for (o = lk->lfn_first; o < lk->short_off; o += 32)
        {
            if (pwrite_full(ctx->fd, &del, 1, o) != 0)
            {
                return -1;
            }
        }
    }
    return pwrite_full(ctx->fd, &del, 1, lk->short_off);
}

/* Delete one entry: mark it deleted FIRST (a crash then only leaks
 * clusters, never leaves a live entry pointing at freed clusters),
 * then free the chain. */
static int
remove_entry(int fd, uint64_t part_off, uint64_t part_size,
             const char *path, int want_dir, char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t parent;
    char leaf[256];
    FATLOOKUP lk;
    uint32_t first;
    uint32_t freed = 0;
    int is_dir;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(path, "/") == 0)
    {
        return fail_errno(err, errsz, want_dir ? EBUSY : EISDIR,
                          "cannot remove the volume root");
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 0, &parent, leaf, sizeof(leaf)) != 0 ||
        dir_find_full(&ctx, parent, leaf, &lk) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "path not found");
    }
    is_dir = (lk.ent[11] & ATTR_DIR) != 0;
    if (is_dir != want_dir)
    {
        return fail_errno(err, errsz, is_dir ? EISDIR : ENOTDIR,
                          is_dir ? "is a directory" : "not a directory");
    }
    first = ((uint32_t)get_le16(lk.ent + 20) << 16) |
            get_le16(lk.ent + 26);
    if (is_dir)
    {
        int empty = (first >= 2) ? dir_is_empty(&ctx, first) : 1;

        if (empty == 0)
        {
            return fail_errno(err, errsz, ENOTEMPTY, "directory not empty");
        }
        if (empty < 0)
        {
            return fail_errno(err, errsz, EIO, "scanning directory failed");
        }
    }
    if (mark_deleted(&ctx, &lk) != 0)
    {
        return fail_errno(err, errsz, EIO, "deleting entry failed");
    }
    if (first >= 2 && free_chain(&ctx, first, &freed) != 0)
    {
        return fail_errno(err, errsz, EIO, "freeing cluster chain failed");
    }
    return 0;
}

int
vmfat_remove_file(int fd, uint64_t part_off, uint64_t part_size,
                  const char *path, char *err, size_t errsz)
{
    return remove_entry(fd, part_off, part_size, path, 0, err, errsz);
}

int
vmfat_remove_dir(int fd, uint64_t part_off, uint64_t part_size,
                 const char *path, char *err, size_t errsz)
{
    return remove_entry(fd, part_off, part_size, path, 1, err, errsz);
}

int
vmfat_rename(int fd, uint64_t part_off, uint64_t part_size,
             const char *from, const char *to, int no_replace,
             char *err, size_t errsz)
{
    FATCTX ctx;
    uint32_t sp;
    uint32_t dp;
    char sleaf[256];
    char dleaf[256];
    FATLOOKUP src;
    FATLOOKUP dst;
    uint32_t first;
    int is_dir;
    int same_entry = 0;
    int dst_exists;
    uint8_t alias[11];
    uint64_t slot = 0;
    int slots;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(from, err, errsz) != 0 ||
        vmfat_valid_path(to, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(from, to) == 0)
    {
        return 0;
    }
    if (path_walk(&ctx, from, 0, &sp, sleaf, sizeof(sleaf)) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "source not found");
    }
    if (path_walk(&ctx, to, 0, &dp, dleaf, sizeof(dleaf)) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "target parent not found");
    }
    if (strlen(dleaf) > VMFAT_LFN_MAX)
    {
        return fail_errno(err, errsz, ENAMETOOLONG, "name too long");
    }
    if (dir_find_full(&ctx, sp, sleaf, &src) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "source not found");
    }
    is_dir = (src.ent[11] & ATTR_DIR) != 0;

    dst_exists = (dir_find_full(&ctx, dp, dleaf, &dst) == 0);
    if (dst_exists && sp == dp && dst.short_off == src.short_off)
    {
        same_entry = 1;                     /* case-only rename */
    }
    if (dst_exists && !same_entry)
    {
        int dst_dir = (dst.ent[11] & ATTR_DIR) != 0;

        if (no_replace)
        {
            return fail_errno(err, errsz, EEXIST, "target exists");
        }
        if (is_dir || dst_dir)
        {
            return fail_errno(err, errsz, EEXIST,
                              "cannot replace a directory");
        }
        /* replace a file: delete the old target first, then move
         * the source entry into place */
        if (mark_deleted(&ctx, &dst) != 0)
        {
            return fail_errno(err, errsz, EIO, "replacing target failed");
        }
        {
            uint32_t tfirst = ((uint32_t)get_le16(dst.ent + 20) << 16) |
                              get_le16(dst.ent + 26);
            uint32_t freed = 0;

            if (tfirst >= 2 && free_chain(&ctx, tfirst, &freed) != 0)
            {
                return fail_errno(err, errsz, EIO,
                                  "freeing replaced file failed");
            }
        }
    }

    if (make_alias(&ctx, dp, dleaf, alias) != 0)
    {
        return fail_errno(err, errsz, ENOSPC, "cannot allocate 8.3 alias");
    }
    slots = (int)((strlen(dleaf) + 12) / 13);
    if (dir_alloc_slots(&ctx, dp, slots + 1, &slot) != 0)
    {
        return fail_errno(err, errsz, ENOSPC, "directory is full");
    }

    first = ((uint32_t)get_le16(src.ent + 20) << 16) |
            get_le16(src.ent + 26);
    /* publish the NEW entry first, then delete the old one: a crash
     * in between leaves both (duplicate), never neither */
    if (write_entry_set(&ctx, slot, dleaf, alias,
                        (uint8_t)(src.ent[11] & (ATTR_DIR | ATTR_RO |
                                                 ATTR_HIDDEN | ATTR_SYS)),
                        first, get_le32(src.ent + 28),
                        fat_time_decode(get_le16(src.ent + 24),
                                        get_le16(src.ent + 22))) != 0)
    {
        return fail_errno(err, errsz, EIO, "writing new entry failed");
    }
    if (mark_deleted(&ctx, &src) != 0)
    {
        return fail_errno(err, errsz, EIO, "deleting old entry failed");
    }
    return 0;
}

/* ---------------- public: truncate / streamed I/O ---------------- */

int
vmfat_truncate(int fd, uint64_t part_off, uint64_t part_size,
               const char *path, uint64_t new_len,
               char *err, size_t errsz)
{
    FATCTX ctx;
    FATLOOKUP lk;
    uint32_t parent;
    char leaf[256];
    uint32_t first;
    uint32_t old_size;
    uint64_t clus_bytes;

    if (new_len > 0xFFFFFFFEull)
    {
        return fail_errno(err, errsz, EFBIG, "file too large for FAT32");
    }
    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 0, &parent, leaf, sizeof(leaf)) != 0 ||
        dir_find_full(&ctx, parent, leaf, &lk) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "path not found");
    }
    if ((lk.ent[11] & ATTR_DIR) != 0)
    {
        return fail_errno(err, errsz, EISDIR, "is a directory");
    }

    first = ((uint32_t)get_le16(lk.ent + 20) << 16) |
            get_le16(lk.ent + 26);
    old_size = get_le32(lk.ent + 28);
    if (new_len == old_size)
    {
        return 0;
    }
    clus_bytes = (uint64_t)ctx.spc * FAT_SECTOR;

    if (new_len < old_size)
    {
        if (new_len == 0)
        {
            uint32_t freed = 0;

            if (first >= 2 && free_chain(&ctx, first, &freed) != 0)
            {
                return fail_errno(err, errsz, EIO, "freeing clusters failed");
            }
            first = 0;
        }
        else
        {
            uint32_t keep = (uint32_t)
                            ((new_len + clus_bytes - 1) / clus_bytes);
            uint32_t c = first;
            uint32_t i;
            uint32_t rest;
            uint32_t freed = 0;

            if (first < 2)
            {
                return fail_errno(err, errsz, EIO, "broken cluster chain");
            }
            for (i = 1; i < keep; i++)
            {
                uint32_t nv;

                if (fat_get(&ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
                {
                    return fail_errno(err, errsz, EIO,
                                      "broken cluster chain");
                }
                c = nv;
            }
            if (fat_get(&ctx, c, &rest) != 0 ||
                fat_set(&ctx, c, FAT_EOC) != 0)
            {
                return fail_errno(err, errsz, EIO, "truncating chain failed");
            }
            if (rest >= 2 && rest < FAT_EOC &&
                free_chain(&ctx, rest, &freed) != 0)
            {
                return fail_errno(err, errsz, EIO, "freeing clusters failed");
            }
        }
    }
    else
    {
        uint32_t need = (uint32_t)
                        ((new_len + clus_bytes - 1) / clus_bytes);
        uint32_t have = 0;
        uint32_t extra;
        uint32_t add = 0;

        if (first >= 2 && chain_len(&ctx, first, &have) != 0)
        {
            return fail_errno(err, errsz, EIO, "broken cluster chain");
        }
        extra = need - have;
        if (extra > 0)
        {
            if (fat_alloc_chain(&ctx, extra, &add) != 0)
            {
                return fail_errno(err, errsz, ENOSPC,
                                  "not enough free space on the EFI volume");
            }
            if (have == 0)
            {
                first = add;
            }
            else
            {
                uint32_t c = first;

                for (;;)
                {
                    uint32_t nv;

                    if (fat_get(&ctx, c, &nv) != 0)
                    {
                        return fail_errno(err, errsz, EIO,
                                          "broken cluster chain");
                    }
                    if (nv >= FAT_EOC)
                    {
                        if (fat_set(&ctx, c, add) != 0)
                        {
                            return fail_errno(err, errsz, EIO,
                                              "linking chain failed");
                        }
                        break;
                    }
                    c = nv;
                }
            }
            if (zero_clusters(&ctx, add, extra) != 0)
            {
                return fail_errno(err, errsz, EIO, "zeroing clusters failed");
            }
        }
        /* POSIX: bytes between the old and new end read as zeros,
         * also when the extension stays inside the last cluster */
        if (old_size > 0 &&
            zero_range(&ctx, first, old_size, new_len) != 0)
        {
            return fail_errno(err, errsz, EIO,
                              "zeroing extended region failed");
        }
    }

    {
        uint32_t d;
        uint32_t t;

        fat_time_encode((int64_t)time(NULL), &d, &t);
        put_le16(lk.ent + 20, (first >> 16) & 0xFFFF);
        put_le16(lk.ent + 26, first & 0xFFFF);
        put_le16(lk.ent + 22, t);
        put_le16(lk.ent + 24, d);
        put_le32(lk.ent + 28, (uint32_t)new_len);
        if (pwrite_full(fd, lk.ent, 32, lk.short_off) != 0)
        {
            return fail_errno(err, errsz, EIO, "updating entry failed");
        }
    }
    return 0;
}

int
vmfat_write_file_from_fd(int fd, uint64_t part_off, uint64_t part_size,
                         const char *path, int srcfd, uint64_t len,
                         int allow_overwrite,
                         char *err, size_t errsz)
{
    FATCTX ctx;
    FATLOOKUP lk;
    uint32_t parent;
    char leaf[256];
    int have;
    uint32_t old_first = 0;
    uint32_t new_first = 0;
    uint64_t clus_bytes;
    int64_t now;

    if (len > 0xFFFFFFFEull)
    {
        return fail_errno(err, errsz, EFBIG, "file too large for FAT32");
    }
    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_walk(&ctx, path, 0, &parent, leaf, sizeof(leaf)) != 0)
    {
        return fail_errno(err, errsz, ENOENT,
                          "parent directory not found");
    }
    if (strlen(leaf) > VMFAT_LFN_MAX)
    {
        return fail_errno(err, errsz, ENAMETOOLONG, "name too long");
    }
    have = (dir_find_full(&ctx, parent, leaf, &lk) == 0);
    if (have)
    {
        if ((lk.ent[11] & ATTR_DIR) != 0)
        {
            return fail_errno(err, errsz, EISDIR, "is a directory");
        }
        if (!allow_overwrite)
        {
            return fail_errno(err, errsz, EEXIST, "already exists");
        }
        old_first = ((uint32_t)get_le16(lk.ent + 20) << 16) |
                    get_le16(lk.ent + 26);
    }

    clus_bytes = (uint64_t)ctx.spc * FAT_SECTOR;
    if (len > 0)
    {
        uint32_t need = (uint32_t)
                        ((len + clus_bytes - 1) / clus_bytes);
        uint8_t *img;                       /* buffer for image data  */
        uint8_t *src;                       /* buffer for source data */
        uint64_t done = 0;
        uint32_t c;

        img = malloc((size_t)clus_bytes * 2u);
        if (img == NULL)
        {
            return fail_errno(err, errsz, ENOMEM, "out of memory");
        }
        src = img + clus_bytes;
        if (fat_alloc_chain(&ctx, need, &new_first) != 0)
        {
            free(img);
            return fail_errno(err, errsz, ENOSPC,
                              "not enough free space on the EFI volume");
        }

        /* 1. fill the chain from srcfd */
        c = new_first;
        while (done < len)
        {
            size_t chunk = (size_t)clus_bytes;

            if ((uint64_t)chunk > len - done)
            {
                chunk = (size_t)(len - done);
            }
            if (pread_full(srcfd, img, chunk, done) != 0 ||
                pwrite_full(fd, img, chunk, clus_off(&ctx, c)) != 0)
            {
                free(img);
                return fail_errno(err, errsz, EIO, "writing file data failed");
            }
            done += chunk;
            if (done < len)
            {
                uint32_t nv;

                if (fat_get(&ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
                {
                    free(img);
                    return fail_errno(err, errsz, EIO,
                                      "broken chain during write");
                }
                c = nv;
            }
        }

        /* 2. read the chain back and compare against srcfd */
        done = 0;
        c = new_first;
        while (done < len)
        {
            size_t chunk = (size_t)clus_bytes;
            int mismatch;

            if ((uint64_t)chunk > len - done)
            {
                chunk = (size_t)(len - done);
            }
            if (pread_full(fd, img, chunk, clus_off(&ctx, c)) != 0 ||
                pread_full(srcfd, src, chunk, done) != 0)
            {
                free(img);
                return fail_errno(err, errsz, EIO,
                                  "read-back verification failed");
            }
            mismatch = (memcmp(img, src, chunk) != 0);
            if (mismatch)
            {
                free(img);
                return fail_errno(err, errsz, EIO,
                                  "read-back verification failed");
            }
            done += chunk;
            if (done < len)
            {
                uint32_t nv;

                if (fat_get(&ctx, c, &nv) != 0 || nv < 2 || nv >= FAT_EOC)
                {
                    free(img);
                    return fail_errno(err, errsz, EIO,
                                      "broken chain during verify");
                }
                c = nv;
            }
        }
        free(img);
    }

    now = (int64_t)time(NULL);
    if (have)
    {
        uint32_t d;
        uint32_t t;

        fat_time_encode(now, &d, &t);
        put_le16(lk.ent + 20, (new_first >> 16) & 0xFFFF);
        put_le16(lk.ent + 26, new_first & 0xFFFF);
        put_le16(lk.ent + 22, t);
        put_le16(lk.ent + 24, d);
        put_le32(lk.ent + 28, (uint32_t)len);
        if (pwrite_full(fd, lk.ent, 32, lk.short_off) != 0)
        {
            return fail_errno(err, errsz, EIO, "publishing entry failed");
        }
        if (old_first >= 2 && old_first != new_first)
        {
            uint32_t freed = 0;

            (void)free_chain(&ctx, old_first, &freed);
        }
    }
    else
    {
        uint8_t alias[11];
        uint64_t slot = 0;
        int slots;

        if (make_alias(&ctx, parent, leaf, alias) != 0)
        {
            return fail_errno(err, errsz, ENOSPC, "cannot allocate 8.3 alias");
        }
        slots = (int)((strlen(leaf) + 12) / 13);
        if (dir_alloc_slots(&ctx, parent, slots + 1, &slot) != 0)
        {
            return fail_errno(err, errsz, ENOSPC, "directory is full");
        }
        if (write_entry_set(&ctx, slot, leaf, alias, 0x20,
                            new_first, (uint32_t)len, now) != 0)
        {
            return fail_errno(err, errsz, EIO,
                              "writing directory entry failed");
        }
    }
    return 0;
}

int
vmfat_read_file_to_fd(int fd, uint64_t part_off, uint64_t part_size,
                      const char *path, int dstfd,
                      char *err, size_t errsz)
{
    FATCTX ctx;
    uint8_t ent[32];
    uint64_t off;
    uint32_t first;
    uint64_t size;
    uint64_t clus_bytes;
    uint64_t done = 0;
    uint8_t *buf;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_lookup(&ctx, path, ent, &off) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "path not found");
    }
    if ((ent[11] & ATTR_DIR) != 0)
    {
        return fail_errno(err, errsz, EISDIR, "is a directory");
    }
    first = ((uint32_t)get_le16(ent + 20) << 16) | get_le16(ent + 26);
    size = get_le32(ent + 28);
    clus_bytes = (uint64_t)ctx.spc * FAT_SECTOR;
    if (size == 0)
    {
        return 0;
    }
    if (first < 2)
    {
        return fail_errno(err, errsz, EIO, "file has no data clusters");
    }
    buf = malloc((size_t)clus_bytes);
    if (buf == NULL)
    {
        return fail_errno(err, errsz, ENOMEM, "out of memory");
    }
    {
        uint32_t c = first;

        while (done < size)
        {
            size_t chunk = (size_t)clus_bytes;
            uint32_t nv;

            if ((uint64_t)chunk > size - done)
            {
                chunk = (size_t)(size - done);
            }
            if (c < 2 || c >= FAT_EOC ||
                pread_full(fd, buf, chunk, clus_off(&ctx, c)) != 0 ||
                write_all(dstfd, buf, chunk) != 0)
            {
                free(buf);
                return fail_errno(err, errsz, EIO, "reading file data failed");
            }
            done += chunk;
            if (done < size)
            {
                if (fat_get(&ctx, c, &nv) != 0)
                {
                    free(buf);
                    return fail_errno(err, errsz, EIO, "broken file chain");
                }
                c = nv;
            }
        }
    }
    free(buf);
    return 0;
}

/* ---------------- public: mtime / statistics ---------------- */

int
vmfat_set_mtime(int fd, uint64_t part_off, uint64_t part_size,
                const char *path, int64_t when,
                char *err, size_t errsz)
{
    FATCTX ctx;
    uint8_t ent[32];
    uint64_t off;
    uint32_t d;
    uint32_t t;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    if (strcmp(path, "/") == 0)
    {
        return 0;                           /* no entry to patch */
    }
    if (vmfat_valid_path(path, err, errsz) != 0)
    {
        return -1;
    }
    if (path_lookup(&ctx, path, ent, &off) != 0)
    {
        return fail_errno(err, errsz, ENOENT, "path not found");
    }
    fat_time_encode(when, &d, &t);
    put_le16(ent + 22, t);
    put_le16(ent + 24, d);
    if (pwrite_full(fd, ent, 32, off) != 0)
    {
        return fail_errno(err, errsz, EIO, "updating timestamp failed");
    }
    return 0;
}

int
vmfat_fsstat(int fd, uint64_t part_off, uint64_t part_size,
             VMFAT_FSSTAT *out, char *err, size_t errsz)
{
    FATCTX ctx;
    uint8_t fsi[FAT_SECTOR];
    uint32_t free_cnt = 0xFFFFFFFFu;

    if (fat_load(fd, part_off, part_size, &ctx, err, errsz) != 0)
    {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->cluster_size = ctx.spc * FAT_SECTOR;
    out->total_clusters = (ctx.cluster_count > 0) ?
                          ctx.cluster_count - 1 : 0;    /* root uses one */
    out->total_bytes = out->total_clusters * out->cluster_size;

    if (pread_full(fd, fsi, sizeof(fsi), part_off + FAT_SECTOR) == 0 &&
        get_le32(fsi) == 0x41615252u &&
        get_le32(fsi + 484) == 0x61417272u)
    {
        free_cnt = get_le32(fsi + 488);
    }
    if (free_cnt == 0xFFFFFFFFu || free_cnt > out->total_clusters)
    {
        /* count free entries from FAT copy 1 (root excluded) */
        uint32_t n = 0;
        uint32_t c;

        for (c = 3; c < ctx.cluster_count + 2; c++)
        {
            uint32_t v;

            if (fat_get(&ctx, c, &v) != 0)
            {
                return fail_errno(err, errsz, EIO, "scanning FAT failed");
            }
            if (v == 0)
            {
                n++;
            }
        }
        free_cnt = n;
    }
    out->free_clusters = free_cnt;
    out->free_bytes = free_cnt * out->cluster_size;
    return 0;
}
