/*
 * ============================================================
 * Nebulon VM - deferred job queue (JOB)
 *
 * File:
 * vm/include/job.h
 *
 * Purpose:
 * Stage (source host file) -> (partition, destination path)
 * operations without touching the image.  Only `job push`
 * executes them.  The queue is a directory of per-job state files
 * that survives process death; every mutation is written with
 * tmp-file + rename.
 *
 * Destination identity is the pair (partition ID, normalized
 * destination path).  The partition is part of the identity, so
 * "EFI + /a/b" and "SYSTEM + /a/b" are different destinations.
 *
 * States (computed at load where noted):
 *
 *   QUEUED    recorded, not yet winning any destination
 *   CONFLICT  computed: >=2 different payloads target one
 *             destination and no single --force candidate yet
 *   READY     computed: sole candidate (or single --force winner)
 *   RUNNING   push is writing this job right now
 *   SUCCEEDED pushed (or already present with identical content)
 *   FAILED    last push attempt failed; retried by the next push
 *
 * Storage layout (default ./VM/queue, env NEBVM_QUEUE_DIR):
 *
 *   <dir>/state            next job id
 *   <dir>/job-000001.job   one key=value file per job
 * ============================================================
 */

#ifndef JOB_H
#define JOB_H

#include <stdint.h>
#include <stddef.h>

#define JOB_PATH_MAX    4096
#define JOB_ERR_MAX     256
#define JOB_SHA256_HEX  65

typedef enum
{
    JOB_STATE_QUEUED = 0,
    JOB_STATE_CONFLICT,
    JOB_STATE_READY,
    JOB_STATE_RUNNING,
    JOB_STATE_SUCCEEDED,
    JOB_STATE_FAILED
} JOB_STATE;

typedef struct
{
    unsigned long id;
    int           stored_state;          /* QUEUED/RUNNING/SUCCEEDED/FAILED */
    char          src[JOB_PATH_MAX];
    char          dst[JOB_PATH_MAX];
    char          part[16];
    uint64_t      size;
    int64_t       mtime_ns;
    char          sha256[JOB_SHA256_HEX];
    int           force;
    unsigned long superseded_by;         /* 0 = not superseded */
    char          error[JOB_ERR_MAX];
} JOB;

typedef struct
{
    char dir[JOB_PATH_MAX];
} JOB_STORE;

const char *job_state_name(JOB_STATE s);

/* Open (creating if needed, mode 0700) the store directory. */
int job_store_open(JOB_STORE *store, const char *dir, char *err, size_t errsz);

/* Persist one job (atomic tmp+rename).  Public so tools and tests
 * can simulate interruptions. */
int job_save(const JOB_STORE *store, const JOB *job);

/* Load every stored job; *out is malloc'd array, caller frees.
 * Returns count (0 for empty queue) or -1. */
int job_load_all(const JOB_STORE *store, JOB **out, char *err, size_t errsz);

/* Validate + record one queue request.
 *  - validates arg counts/syntax at the CLI layer; here: source is
 *    an existing readable regular file, partition id is EFI|SYSTEM,
 *    destination is valid for that partition and normalized
 *  - records size/mtime_ns/sha256 of the source now
 *  - deduplicates: identical (part, dst, sha256) already queued ->
 *    *dedup_id set, nothing new stored
 *  - different sha256 for the same (part, dst) -> both stay queued;
 *    the computed state becomes CONFLICT
 * Returns 0 (new id in *new_id, or dedup id in *dedup_id), -1 error. */
int job_queue_add(JOB_STORE *store,
                  const char *src, const char *part, const char *dst,
                  int force,
                  unsigned long *new_id, unsigned long *dedup_id,
                  char *err, size_t errsz);

/* Compute READY/CONFLICT for the loaded set in place: for each
 * destination group with >=2 different payloads, a single force
 * candidate wins (READY), everything else is CONFLICT.  Returns the
 * number of still-unresolved conflict destinations. */
int job_compute_states(JOB *jobs, int n);

/* Remove SUCCEEDED and FAILED jobs from the store.  Returns count
 * removed. */
int job_clear_done(JOB_STORE *store, char *err, size_t errsz);

/* Execute the plan.  image_path is the VM disk image; interactive
 * enables the stdin prompt when >=2 force candidates target one
 * destination.  job_push():
 *   1. computes states; unresolved conflicts or >=2 force
 *      candidates (non-interactive) abort before anything is written
 *   2. verifies every winner's source still matches size+mtime+sha
 *   3. verifies the image (vmimg_verify) and probes the EFI writer
 *   4. executes EFI winners in id order (RUNNING -> write -> verify
 *      -> SUCCEEDED / FAILED); SYSTEM jobs are reported and left
 *      unexecuted (no filesystem, never formatted)
 * results is an optional malloc'd array of per-job outcome strings
 * (caller frees each).  Returns 0 when every executed job succeeded
 * and nothing was skipped; 1 otherwise. */
int job_push(JOB_STORE *store, const char *image_path,
             int interactive, char *err, size_t errsz);

/* Normalization + validation helpers (also used by tests). */

/* Normalize an absolute destination path in place: collapse '//',
 * strip a trailing '/', reject anything else invalid for the given
 * partition.  0 = ok. */
int job_normalize_dst(const char *part, const char *in, char *out,
                      size_t outsz, char *err, size_t errsz);

/* SHA-256 of a file (hex, 64 chars + NUL).  0 = ok. */
int job_sha256_file(const char *path, char hex[JOB_SHA256_HEX],
                    uint64_t *size, int64_t *mtime_ns,
                    char *err, size_t errsz);

const char *job_queue_dir_default(void);
const char *job_image_default(void);

#endif /* JOB_H */
