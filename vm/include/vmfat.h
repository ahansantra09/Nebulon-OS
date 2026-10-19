/*
 * ============================================================
 * Nebulon VM - host-side FAT32 writer (VMFAT)
 *
 * File:
 * vm/include/vmfat.h
 *
 * Purpose:
 * Format and write files into a FAT32 partition that lives inside
 * the VM disk image, WITHOUT ever mounting anything.  Used to
 * format the EFI partition at image creation and by `job push` to
 * deliver files into it.
 *
 * Scope (honest limits, also in vm/spec.md):
 *   - 512-byte sectors, single volume per call, FAT32 only
 *   - LFN (long file names) + unique 8.3 aliases
 *   - directory creation on demand
 *   - file write is "data first, publish last": clusters are
 *     allocated and filled, the read-back hash is verified, and only
 *     THEN is the directory entry created.  An interrupted write can
 *     leave orphaned clusters (documented, harmless) but can never
 *     leave a half-written file visible under the final name.
 *   - NO deletion API, NO chmod/attributes, NO exFAT, NO journaling
 *     (FAT copies are both updated per entry; a power cut between
 *     the two writes can diverge them - documented honestly)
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

#endif /* VMFAT_H */
