/*
 * ============================================================
 * Nebulon VM - host-side FAT32 filesystem operations (VMFAT)
 *
 * File:
 * vm/include/vmfat.h
 *
 * Purpose:
 * Operate on the FAT32 volume inside the VM disk image's EFI
 * partition WITHOUT ever mounting anything at this layer: format,
 * probe, read, write, list, stat, mkdir, remove, rename, truncate
 * and free-space queries.  Used at image creation, by the test
 * suites, and as the backend of the `vmfs` FUSE mount tool.
 *
 * Scope (honest limits, also in vm/spec.md):
 *   - 512-byte sectors, single volume per call, FAT32 only
 *   - printable-ASCII names only, case preserved in the LFN, unique
 *     8.3 aliases generated for compatibility
 *   - directories are stored without on-disk "." / ".." entries;
 *     the FUSE layer synthesises them for readdir
 *   - file write is "data first, publish last": clusters are
 *     allocated and filled, the content is read back and verified,
 *     and only THEN is the directory entry created/updated.  An
 *     interrupted write can leave orphaned clusters (documented,
 *     harmless) but can never leave a half-written file visible
 *     under the final name.
 *   - rename writes the new entry first and deletes the old one
 *     afterwards; a crash in between can leave both (documented)
 *   - NO chmod/ownership (FAT has none), NO exFAT, NO journaling
 *     (FAT copies are both updated per entry; a power cut between
 *     the two writes can diverge them - documented honestly)
 *
 * Which functions set errno: the file-operation functions used by
 * the FUSE layer (list/stat/mkdir/remove/rename/truncate/write from
 * fd/read to fd/mtime/fsstat) set errno explicitly so callers can
 * map failures to POSIX error codes.  The original format/probe/
 * write/read helpers only return 0/-1 with a message.
 *
 * SYSTEM is never touched by this library: it has no filesystem.
 * ============================================================
 */

#ifndef VMFAT_H
#define VMFAT_H

#include <stdint.h>
#include <stddef.h>

#define VMFAT_MAX_PATH  1024
#define VMFAT_LFN_MAX   240     /* UTF-16 code units per name      */
#define VMFAT_NAME_MAX  256     /* bytes for display names         */

/* One directory entry, as reported to callers. */
typedef struct
{
    char     name[VMFAT_NAME_MAX];
    int      is_dir;
    uint64_t size;              /* 0 for directories           */
    uint32_t first_cluster;
    int64_t  mtime;             /* unix seconds, 0 when unset  */
} VMFAT_ENT;

/* Volume statistics (statfs). */
typedef struct
{
    uint32_t cluster_size;
    uint64_t total_clusters;    /* data clusters usable        */
    uint64_t free_clusters;
    uint64_t total_bytes;
    uint64_t free_bytes;
} VMFAT_FSSTAT;

/* Format the region [part_off, part_off+part_size) of fd as FAT32.
 * part_size must be >= 33 MiB (FAT32 classification) and a multiple
 * of the 512-byte sector.  0 = success. */
int vmfat_format(int fd, uint64_t part_off, uint64_t part_size,
                 char *err, size_t errsz);

/* Check that the region really is a FAT32 volume we can write.
 * 0 = yes, -1 = no (err filled when provided). */
int vmfat_probe(int fd, uint64_t part_off, uint64_t part_size,
                char *err, size_t errsz);

/* Write dst_path (absolute inside the volume, e.g.
 * "/EFI/NEBULON/Boot/a.nbm") with the given contents.  Parent
 * directories are created as needed.  Refuses to replace existing
 * content that differs unless allow_overwrite is set.
 * 0 = success. */
int vmfat_write_file(int fd, uint64_t part_off, uint64_t part_size,
                     const char *dst_path,
                     const uint8_t *data, size_t len,
                     int allow_overwrite,
                     char *err, size_t errsz);

/* Read a file back.  *out is malloc'd (caller frees).  0 = found. */
int vmfat_read_file(int fd, uint64_t part_off, uint64_t part_size,
                    const char *dst_path,
                    uint8_t **out, size_t *out_len,
                    char *err, size_t errsz);

/* Validate a destination path for a FAT32 volume: absolute,
 * normalized, no traversal, no control chars, FAT-invalid name
 * characters rejected.  0 = acceptable. */
int vmfat_valid_path(const char *path, char *err, size_t errsz);

/* ---- file-operation surface (errno is set on failure) ---- */

/* Enumerate a directory ("/" allowed).  Fills up to `max` entries
 * and sets *count to the number written; more entries than `max`
 * fails with errno EOVERFLOW and *count set to `max` so the caller
 * can grow the buffer and retry.  0 = success. */
int vmfat_list(int fd, uint64_t part_off, uint64_t part_size,
               const char *dir_path, VMFAT_ENT *out, int max, int *count,
               char *err, size_t errsz);

/* Metadata for one path ("/" allowed).  0 = found. */
int vmfat_stat(int fd, uint64_t part_off, uint64_t part_size,
               const char *path, VMFAT_ENT *out,
               char *err, size_t errsz);

/* Create an empty directory.  Parent must exist; an existing entry
 * (of any kind) is refused with EEXIST. */
int vmfat_mkdir(int fd, uint64_t part_off, uint64_t part_size,
                const char *path, char *err, size_t errsz);

/* Remove a file (EISDIR for directories). */
int vmfat_remove_file(int fd, uint64_t part_off, uint64_t part_size,
                      const char *path, char *err, size_t errsz);

/* Remove an empty directory (ENOTDIR for files, ENOTEMPTY when
 * entries remain, EBUSY for the volume root). */
int vmfat_remove_dir(int fd, uint64_t part_off, uint64_t part_size,
                     const char *path, char *err, size_t errsz);

/* Rename/move within the volume.  A file target is replaced unless
 * no_replace is set; directories are never replaced.  The new
 * directory entry is written before the old one is deleted. */
int vmfat_rename(int fd, uint64_t part_off, uint64_t part_size,
                 const char *from, const char *to, int no_replace,
                 char *err, size_t errsz);

/* Set the length of a file: shrinking frees the tail clusters,
 * growing allocates zero-filled clusters.  0 = success. */
int vmfat_truncate(int fd, uint64_t part_off, uint64_t part_size,
                   const char *path, uint64_t new_len,
                   char *err, size_t errsz);

/* Write len bytes from srcfd (read with pread) to dst_path, using
 * the same data-first/publish-last model as vmfat_write_file but
 * without buffering the whole file in memory. */
int vmfat_write_file_from_fd(int fd, uint64_t part_off, uint64_t part_size,
                             const char *dst_path, int srcfd, uint64_t len,
                             int allow_overwrite,
                             char *err, size_t errsz);

/* Copy a file into dstfd (written sequentially from offset 0). */
int vmfat_read_file_to_fd(int fd, uint64_t part_off, uint64_t part_size,
                          const char *dst_path, int dstfd,
                          char *err, size_t errsz);

/* Set the modification time (local time, 2 s FAT resolution).
 * The volume root is accepted and ignored. */
int vmfat_set_mtime(int fd, uint64_t part_off, uint64_t part_size,
                    const char *path, int64_t when,
                    char *err, size_t errsz);

/* Volume statistics; the free count comes from FSInfo when it looks
 * maintained, otherwise from a FAT scan. */
int vmfat_fsstat(int fd, uint64_t part_off, uint64_t part_size,
                 VMFAT_FSSTAT *out, char *err, size_t errsz);

#endif /* VMFAT_H */
