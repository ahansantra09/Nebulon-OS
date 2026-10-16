/*
 * hostfile.h - shared file helpers for the NBM host tools.
 *
 * HOST-ONLY. Freestanding boot code never touches stdio; this header
 * is compiled exclusively into the binaries under boot/nbm/tools/.
 *
 * Used by nbm-sign, nbm-verify, nbm-encrypt and nbm-decrypt so that
 * error reporting and NBM extension handling stay identical across
 * all four tools.
 */

#ifndef NEB_HOSTFILE_H
#define NEB_HOSTFILE_H

#include <stddef.h>
#include <stdint.h>

/*
 * Read the whole file into a malloc'd buffer. Returns NULL on failure
 * with a message already printed to stderr. *out_size receives the
 * byte count (never 0 — empty files are rejected).
 */
uint8_t *
neb_host_read_file(const char *path, size_t *out_size);

/*
 * Write size bytes to path, creating or truncating it.
 * Returns 0 on success, -1 on failure (message printed to stderr).
 */
int
neb_host_write_file(const char *path, const uint8_t *data, size_t size);

/*
 * Case-insensitive final-extension test. ext includes the dot
 * (e.g. ".nbm"). Returns 1 on match, 0 otherwise.
 */
int
neb_host_has_ext(const char *path, const char *ext);

/*
 * Copy path into out with a trailing ext removed (case-insensitive).
 * Returns 0 on success; -1 if the suffix is absent or out is too small.
 */
int
neb_host_drop_ext(const char *path, const char *ext,
                  char *out, size_t out_size);

/*
 * Read the first len bytes of path into buf (e.g. the 4-byte NBM
 * magic).  Returns 0 on success; -1 if the file is missing, empty or
 * shorter than len (message printed to stderr).
 */
int
neb_host_read_head(const char *path, void *buf, size_t len);

#endif /* NEB_HOSTFILE_H */
