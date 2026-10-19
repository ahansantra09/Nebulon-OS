/*
 * job.c - deferred job queue: staging, conflict resolution and the
 * push pipeline for vm/Nebulon.img.
 *
 * Queue storage: one key=value file per job under the queue
 * directory (default ./vm/queue, env NEBVM_QUEUE_DIR).  Every store
 * is a write-tmp + rename, so a killed process never leaves a torn
 * job file.  Stored states are QUEUED / RUNNING / SUCCEEDED /
 * FAILED; READY and CONFLICT are COMPUTED from the stored set (a
 * destination group of >=2 different payloads has a winner only
 * when exactly one candidate is --force).
 *
 * Push pipeline (nothing is written until every step passes):
 *   1. compute states, abort on unresolved conflicts
 *   2. interactive resolution when >=2 force candidates collide
 *   3. re-validate every winner's source (size+mtime+sha256)
 *   4. verify the image layout (vmimg_verify) + probe the EFI writer
 *   5. execute EFI winners in id order; SYSTEM jobs are reported
 *      and left unexecuted (no filesystem - never formatted)
 */

#include "job.h"
#include "vmimg.h"
#include "vmfat.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <sys/stat.h>

#include <openssl/evp.h>

/* Derived path buffers must hold store->dir (up to PATH_MAX) plus
 * a suffix, without tripping -Wformat-truncation. */
#define JOB_PATHBUF (PATH_MAX + 128)

const char *
job_state_name(JOB_STATE s)
{
    switch (s)
    {
    case JOB_STATE_QUEUED:    return "QUEUED";
    case JOB_STATE_CONFLICT:  return "CONFLICT";
    case JOB_STATE_READY:     return "READY";
    case JOB_STATE_RUNNING:   return "RUNNING";
    case JOB_STATE_SUCCEEDED: return "SUCCEEDED";
    case JOB_STATE_FAILED:    return "FAILED";
    }
    return "?";
}

const char *
job_queue_dir_default(void)
{
    const char *env = getenv("NEBVM_QUEUE_DIR");

    return (env != NULL && env[0] != '\0') ? env : "./vm/queue";
}

const char *
job_image_default(void)
{
    const char *env = getenv("NEBVM_IMAGE");

    return (env != NULL && env[0] != '\0') ? env : "./vm/Nebulon.img";
}

static void
set_err(char *err, size_t errsz, const char *fmt, const char *a)
{
    if (err != NULL && errsz > 0)
    {
        snprintf(err, errsz, fmt, (a != NULL) ? a : "");
    }
}

/* ---------------- store primitives ---------------- */

static int
mkdir_p(const char *path, mode_t mode)
{
    char buf[PATH_MAX];
    char *p;

    if (snprintf(buf, sizeof(buf), "%s", path) >= (int)sizeof(buf))
    {
        return -1;
    }
    for (p = buf + 1; *p != '\0'; p++)
    {
        if (*p == '/')
        {
            *p = '\0';
            if (mkdir(buf, mode) != 0 && errno != EEXIST)
            {
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(buf, mode) != 0 && errno != EEXIST)
    {
        return -1;
    }
    return 0;
}

int
job_store_open(JOB_STORE *store, const char *dir, char *err, size_t errsz)
{
    if (dir == NULL || dir[0] == '\0')
    {
        set_err(err, errsz, "empty queue directory", NULL);
        return -1;
    }
    if (snprintf(store->dir, sizeof(store->dir), "%s", dir) >=
        (int)sizeof(store->dir))
    {
        set_err(err, errsz, "queue directory path too long", NULL);
        return -1;
    }
    if (mkdir_p(store->dir, 0700) != 0)
    {
        set_err(err, errsz, "cannot create queue directory: %s",
                strerror(errno));
        return -1;
    }
    return 0;
}

static void
job_path(const JOB_STORE *store, unsigned long id, char *out, size_t outsz)
{
    snprintf(out, outsz, "%s/job-%06lu.job", store->dir, id);
}

static void
state_path(const JOB_STORE *store, char *out, size_t outsz)
{
    snprintf(out, outsz, "%s/state", store->dir);
}

/* Atomic text file store: tmp + rename. */
static int
write_atomic(const char *path, const char *text)
{
    char tmp[JOB_PATHBUF];
    FILE *f;
    int fd;

    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
    {
        return -1;
    }
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
    {
        return -1;
    }
    f = fdopen(fd, "w");
    if (f == NULL)
    {
        close(fd);
        unlink(tmp);
        return -1;
    }
    if (fputs(text, f) < 0 || fflush(f) != 0 || fsync(fd) != 0)
    {
        fclose(f);
        unlink(tmp);
        return -1;
    }
    fclose(f);
    if (rename(tmp, path) != 0)
    {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int
job_save(const JOB_STORE *store, const JOB *job)
{
    char path[JOB_PATHBUF];
    char text[JOB_PATH_MAX * 2 + 1024];
    int st = job->stored_state;

    /* READY/CONFLICT are COMPUTED states derived from the whole
     * queue; they are never stored.  Persisting one would corrupt
     * the store (the parser rejects unknown state names). */
    if (st == JOB_STATE_CONFLICT || st == JOB_STATE_READY)
    {
        st = JOB_STATE_QUEUED;
    }

    job_path(store, job->id, path, sizeof(path));
    snprintf(text, sizeof(text),
             "id=%lu\n"
             "state=%s\n"
             "part=%s\n"
             "dst=%s\n"
             "src=%s\n"
             "size=%llu\n"
             "mtime_ns=%lld\n"
             "sha256=%s\n"
             "force=%d\n"
             "superseded=%lu\n"
             "error=%s\n",
             job->id,
             job_state_name((JOB_STATE)st),
             job->part,
             job->dst,
             job->src,
             (unsigned long long)job->size,
             (long long)job->mtime_ns,
             job->sha256,
             job->force,
             job->superseded_by,
             job->error);
    return write_atomic(path, text);
}

static unsigned long
load_next_id(const JOB_STORE *store)
{
    char path[JOB_PATHBUF];
    char buf[64];
    int fd;
    unsigned long id = 1;

    state_path(store, path, sizeof(path));
    fd = open(path, O_RDONLY);
    if (fd >= 0)
    {
        ssize_t r = read(fd, buf, sizeof(buf) - 1);

        close(fd);
        if (r > 0)
        {
            buf[r] = '\0';
            id = strtoul(buf, NULL, 10);
            if (id == 0)
            {
                id = 1;
            }
        }
    }
    return id;
}

static int
store_next_id(JOB_STORE *store)
{
    char path[JOB_PATHBUF];
    char buf[64];
    unsigned long id = load_next_id(store);

    state_path(store, path, sizeof(path));
    snprintf(buf, sizeof(buf), "%lu\n", id + 1);
    if (write_atomic(path, buf) != 0)
    {
        return -1;
    }
    return (int)id;
}

static int
state_from_name(const char *s, int *out)
{
    if (strcmp(s, "QUEUED") == 0)    { *out = JOB_STATE_QUEUED;    return 0; }
    if (strcmp(s, "RUNNING") == 0)   { *out = JOB_STATE_RUNNING;   return 0; }
    if (strcmp(s, "SUCCEEDED") == 0) { *out = JOB_STATE_SUCCEEDED; return 0; }
    if (strcmp(s, "FAILED") == 0)    { *out = JOB_STATE_FAILED;    return 0; }
    return -1;
}

static void
copy_bounded(char *dst, size_t dstsz, const char *src)
{
    size_t len = strlen(src);

    if (len >= dstsz)
    {
        len = dstsz - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int
job_parse_file(const char *path, JOB *job)
{
    FILE *f = fopen(path, "r");
    char line[JOB_PATH_MAX + 64];
    int have_id = 0;

    if (f == NULL)
    {
        return -1;
    }
    memset(job, 0, sizeof(*job));
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *nl = strchr(line, '\n');

        if (nl != NULL)
        {
            *nl = '\0';
        }
        if (strncmp(line, "id=", 3) == 0)
        {
            job->id = strtoul(line + 3, NULL, 10);
            have_id = 1;
        }
        else if (strncmp(line, "state=", 6) == 0)
        {
            if (state_from_name(line + 6, &job->stored_state) != 0)
            {
                fclose(f);
                return -1;
            }
        }
        else if (strncmp(line, "part=", 5) == 0)
        {
            copy_bounded(job->part, sizeof(job->part), line + 5);
        }
        else if (strncmp(line, "dst=", 4) == 0)
        {
            copy_bounded(job->dst, sizeof(job->dst), line + 4);
        }
        else if (strncmp(line, "src=", 4) == 0)
        {
            copy_bounded(job->src, sizeof(job->src), line + 4);
        }
        else if (strncmp(line, "size=", 5) == 0)
        {
            job->size = strtoull(line + 5, NULL, 10);
        }
        else if (strncmp(line, "mtime_ns=", 9) == 0)
        {
            job->mtime_ns = strtoll(line + 9, NULL, 10);
        }
        else if (strncmp(line, "sha256=", 7) == 0)
        {
            copy_bounded(job->sha256, sizeof(job->sha256), line + 7);
        }
        else if (strncmp(line, "force=", 6) == 0)
        {
            job->force = atoi(line + 6);
        }
        else if (strncmp(line, "superseded=", 11) == 0)
        {
            job->superseded_by = strtoul(line + 11, NULL, 10);
        }
        else if (strncmp(line, "error=", 6) == 0)
        {
            copy_bounded(job->error, sizeof(job->error), line + 6);
        }
    }
    fclose(f);
    return (have_id && job->part[0] != '\0' && job->dst[0] != '\0' &&
            job->src[0] != '\0' && job->sha256[0] != '\0') ? 0 : -1;
}

int
job_load_all(const JOB_STORE *store, JOB **out, char *err, size_t errsz)
{
    DIR *d;
    struct dirent *de;
    JOB *jobs = NULL;
    int n = 0;
    int cap = 0;

    *out = NULL;
    d = opendir(store->dir);
    if (d == NULL)
    {
        set_err(err, errsz, "cannot open queue directory: %s",
                strerror(errno));
        return -1;
    }
    while ((de = readdir(d)) != NULL)
    {
        char path[JOB_PATHBUF];
        JOB job;
        size_t len = strlen(de->d_name);

        if (strncmp(de->d_name, "job-", 4) != 0 ||
            len < 5 || strcmp(de->d_name + len - 4, ".job") != 0)
        {
            continue;
        }
        if (snprintf(path, sizeof(path), "%s/%s",
                     store->dir, de->d_name) >= (int)sizeof(path))
        {
            closedir(d);
            free(jobs);
            set_err(err, errsz, "queue path too long", NULL);
            return -1;
        }
        if (job_parse_file(path, &job) != 0)
        {
            closedir(d);
            free(jobs);
            set_err(err, errsz,
                    "queue state corrupt (cannot parse %s)", path);
            return -1;
        }
        if (n == cap)
        {
            int ncap = (cap == 0) ? 8 : cap * 2;
            JOB *nj = realloc(jobs, (size_t)ncap * sizeof(JOB));

            if (nj == NULL)
            {
                closedir(d);
                free(jobs);
                set_err(err, errsz, "out of memory", NULL);
                return -1;
            }
            jobs = nj;
            cap = ncap;
        }
        jobs[n++] = job;
    }
    closedir(d);

    /* deterministic order: id */
    {
        int i;
        int j;

        for (i = 0; i < n; i++)
        {
            for (j = i + 1; j < n; j++)
            {
                if (jobs[j].id < jobs[i].id)
                {
                    JOB t = jobs[i];

                    jobs[i] = jobs[j];
                    jobs[j] = t;
                }
            }
        }
    }
    *out = jobs;
    return n;
}

/* ---------------- hashing ---------------- */

int
job_sha256_file(const char *path, char hex[JOB_SHA256_HEX],
                uint64_t *size, int64_t *mtime_ns,
                char *err, size_t errsz)
{
    FILE *f = fopen(path, "rb");
    EVP_MD_CTX *ctx = NULL;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int dlen = 0;
    unsigned char buf[65536];
    struct stat st;
    int rc = -1;

    if (f == NULL)
    {
        set_err(err, errsz, "cannot open source: %s", strerror(errno));
        return -1;
    }
    if (fstat(fileno(f), &st) != 0)
    {
        set_err(err, errsz, "cannot stat source: %s", strerror(errno));
        fclose(f);
        return -1;
    }
    if (!S_ISREG(st.st_mode))
    {
        set_err(err, errsz, "source is not a regular file", NULL);
        fclose(f);
        return -1;
    }

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1)
    {
        set_err(err, errsz, "hashing unavailable (EVP)", NULL);
        goto out;
    }
    for (;;)
    {
        size_t r = fread(buf, 1, sizeof(buf), f);

        if (r == 0)
        {
            break;
        }
        if (EVP_DigestUpdate(ctx, buf, r) != 1)
        {
            set_err(err, errsz, "hashing failed", NULL);
            goto out;
        }
    }
    if (EVP_DigestFinal_ex(ctx, digest, &dlen) != 1 || dlen != 32)
    {
        set_err(err, errsz, "hashing finalization failed", NULL);
        goto out;
    }
    {
        unsigned int i;

        for (i = 0; i < 32; i++)
        {
            snprintf(hex + 2 * i, 3, "%02x", digest[i]);
        }
        hex[64] = '\0';
    }
    if (size != NULL)
    {
        *size = (uint64_t)st.st_size;
    }
    if (mtime_ns != NULL)
    {
        *mtime_ns = (int64_t)st.st_mtim.tv_sec * 1000000000LL +
                    (int64_t)st.st_mtim.tv_nsec;
    }
    rc = 0;
out:
    EVP_MD_CTX_free(ctx);
    fclose(f);
    return rc;
}

/* ---------------- destination validation ---------------- */

int
job_normalize_dst(const char *part, const char *in, char *out,
                  size_t outsz, char *err, size_t errsz)
{
    char norm[JOB_PATH_MAX];
    size_t o = 0;
    size_t i;
    size_t in_len;
    int last_slash = 0;

    if (strcmp(part, "EFI") != 0 && strcmp(part, "SYSTEM") != 0)
    {
        set_err(err, errsz,
                "partition id must be EFI or SYSTEM (got '%s')", part);
        return -1;
    }
    if (in == NULL || in[0] != '/')
    {
        set_err(err, errsz,
                "destination must be an absolute path starting "
                "with '/'", NULL);
        return -1;
    }
    in_len = strlen(in);
    if (in_len >= (int)sizeof(norm))
    {
        set_err(err, errsz, "destination path too long", NULL);
        return -1;
    }

    /* collapse '//', strip one trailing '/', reject traversal */
    for (i = 0; i < in_len; i++)
    {
        char c = in[i];

        if (c == '/')
        {
            if (last_slash)
            {
                continue;                   /* collapse */
            }
            last_slash = 1;
        }
        else
        {
            last_slash = 0;
        }
        norm[o++] = c;
    }
    while (o > 1 && norm[o - 1] == '/')
    {
        o--;                                /* strip trailing */
    }
    norm[o] = '\0';

    if (o < 2)
    {
        set_err(err, errsz,
                "destination must name a file inside the partition",
                NULL);
        return -1;
    }
    if (strcmp(norm, "/.") == 0 || strcmp(norm, "/..") == 0 ||
        strstr(norm, "/../") != NULL || strstr(norm, "/./") != NULL ||
        (o >= 2 && strcmp(norm + o - 2, "/.") == 0) ||
        (o >= 3 && strcmp(norm + o - 3, "/..") == 0))
    {
        set_err(err, errsz,
                "path traversal outside the destination namespace "
                "rejected", NULL);
        return -1;
    }
    /* component sanity shared by both partitions */
    {
        size_t start = 1;
        size_t k;

        for (k = 1; k <= o; k++)
        {
            if (k == o || norm[k] == '/')
            {
                size_t clen = k - start;
                size_t j;

                if (clen == 0)
                {
                    set_err(err, errsz, "empty path component", NULL);
                    return -1;
                }
                if (clen > 255)
                {
                    set_err(err, errsz,
                            "path component longer than 255 bytes",
                            NULL);
                    return -1;
                }
                for (j = start; j < k; j++)
                {
                    unsigned char c = (unsigned char)norm[j];

                    if (c < 0x20 || c >= 0x7F ||
                        strchr("\\:*?\"<>|", c) != NULL)
                    {
                        set_err(err, errsz,
                                "destination contains a forbidden "
                                "character", NULL);
                        return -1;
                    }
                }
                start = k + 1;
            }
        }
    }

    if (snprintf(out, outsz, "%s", norm) >= (int)outsz)
    {
        set_err(err, errsz, "destination path too long", NULL);
        return -1;
    }
    return 0;
}

/* ---------------- queue add / dedup / conflict ---------------- */

int
job_queue_add(JOB_STORE *store,
              const char *src, const char *part, const char *dst,
              int force,
              unsigned long *new_id, unsigned long *dedup_id,
              char *err, size_t errsz)
{
    JOB job;
    JOB *jobs = NULL;
    int n;
    int i;
    char norm[JOB_PATH_MAX];
    struct stat st;

    if (new_id != NULL)
    {
        *new_id = 0;
    }
    if (dedup_id != NULL)
    {
        *dedup_id = 0;
    }

    if (src == NULL || src[0] != '/')
    {
        set_err(err, errsz,
                "source must be an absolute host path", NULL);
        return -1;
    }
    if (job_normalize_dst(part, dst, norm, sizeof(norm),
                          err, errsz) != 0)
    {
        return -1;
    }
    if (stat(src, &st) != 0)
    {
        set_err(err, errsz, "source not accessible: %s",
                strerror(errno));
        return -1;
    }
    if (!S_ISREG(st.st_mode))
    {
        set_err(err, errsz, "source is not a regular file", NULL);
        return -1;
    }
    if (access(src, R_OK) != 0)
    {
        set_err(err, errsz, "source is not readable: %s",
                strerror(errno));
        return -1;
    }

    memset(&job, 0, sizeof(job));
    snprintf(job.src, sizeof(job.src), "%s", src);
    snprintf(job.dst, sizeof(job.dst), "%s", norm);
    snprintf(job.part, sizeof(job.part), "%s", part);
    job.force = force ? 1 : 0;
    job.stored_state = JOB_STATE_QUEUED;

    if (job_sha256_file(src, job.sha256, &job.size, &job.mtime_ns,
                        err, errsz) != 0)
    {
        return -1;
    }

    n = job_load_all(store, &jobs, err, errsz);
    if (n < 0)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        if (strcmp(jobs[i].part, job.part) == 0 &&
            strcmp(jobs[i].dst, job.dst) == 0 &&
            strcmp(jobs[i].sha256, job.sha256) == 0)
        {
            /* rule 1/5: identical payload to same destination */
            if (dedup_id != NULL)
            {
                *dedup_id = jobs[i].id;
            }
            /* allow upgrading an existing candidate to --force */
            if (force && jobs[i].force == 0)
            {
                jobs[i].force = 1;
                (void)job_save(store, &jobs[i]);
            }
            free(jobs);
            return 0;
        }
    }
    /* rule 2: different content to same destination stays queued as
     * a CONFLICT candidate (computed at load); never overwrite. */
    free(jobs);

    {
        int id = store_next_id(store);

        if (id < 0)
        {
            set_err(err, errsz, "cannot allocate a job id", NULL);
            return -1;
        }
        job.id = (unsigned long)id;
        if (job_save(store, &job) != 0)
        {
            set_err(err, errsz, "cannot persist job: %s",
                    strerror(errno));
            return -1;
        }
    }
    if (new_id != NULL)
    {
        *new_id = job.id;
    }
    return 0;
}

/* Group candidates: jobs participating in conflict computation are
 * QUEUED / RUNNING / FAILED (retryable), not SUCCEEDED. */
static int
dest_group(const JOB *jobs, int n, int i, int *members, int *nmembers)
{
    int j;
    int distinct = 1;                       /* focal payload counts */
    const char *shas[64];
    int m = 0;

    shas[0] = jobs[i].sha256;
    for (j = 0; j < n; j++)
    {
        if (j == i || jobs[j].stored_state == JOB_STATE_SUCCEEDED ||
            jobs[j].superseded_by != 0)
        {
            continue;
        }
        if (strcmp(jobs[j].part, jobs[i].part) == 0 &&
            strcmp(jobs[j].dst, jobs[i].dst) == 0)
        {
            members[m++] = j;
        }
    }
    *nmembers = m;
    for (j = 0; j < m; j++)
    {
        int k;
        int seen = 0;

        for (k = 0; k < distinct; k++)
        {
            if (strcmp(shas[k], jobs[members[j]].sha256) == 0)
            {
                seen = 1;
                break;
            }
        }
        if (!seen && distinct < 64)
        {
            shas[distinct++] = jobs[members[j]].sha256;
        }
    }
    return distinct;                        /* distinct payloads */
}

int
job_compute_states(JOB *jobs, int n)
{
    int unresolved = 0;
    int i;

    for (i = 0; i < n; i++)
    {
        int members[64];
        int m = 0;
        int distinct;
        int fi;
        int nforce = 0;
        int force_idx = -1;

        if (jobs[i].stored_state == JOB_STATE_SUCCEEDED ||
            jobs[i].superseded_by != 0)
        {
            continue;
        }
        distinct = dest_group(jobs, n, i, members, &m);
        if (distinct < 2 && m < 1)
        {
            continue;                       /* sole candidate */
        }
        if (distinct < 2)
        {
            continue;                       /* sole payload */
        }

        for (fi = 0; fi < m; fi++)
        {
            if (jobs[members[fi]].force)
            {
                nforce++;
                force_idx = members[fi];
            }
        }
        if (jobs[i].force)
        {
            nforce++;
            force_idx = i;
        }
        /* members[] excludes i; recount properly */
        nforce = 0;
        force_idx = -1;
        if (jobs[i].force)
        {
            nforce++;
            force_idx = i;
        }
        for (fi = 0; fi < m; fi++)
        {
            if (jobs[members[fi]].force)
            {
                nforce++;
                force_idx = members[fi];
            }
        }

        if (nforce == 1)
        {
            /* rule 3: single force candidate wins */
            if (force_idx == i)
            {
                continue;                   /* stays READY-ish */
            }
            jobs[i].stored_state = JOB_STATE_CONFLICT;
        }
        else
        {
            jobs[i].stored_state = JOB_STATE_CONFLICT;
            if (nforce == 0 || nforce >= 2)
            {
                unresolved = 1;             /* needs action */
            }
        }
    }

    /* count still-conflicting destinations for the return value */
    unresolved = 0;
    for (i = 0; i < n; i++)
    {
        int members[64];
        int m = 0;
        int distinct;
        int fi;
        int nforce = 0;

        if (jobs[i].stored_state != JOB_STATE_CONFLICT)
        {
            continue;
        }
        /* only report once per destination: on the lowest id */
        {
            int j;
            int lowest = i;

            for (j = 0; j < n; j++)
            {
                if (jobs[j].stored_state != JOB_STATE_CONFLICT)
                {
                    continue;
                }
                if (strcmp(jobs[j].part, jobs[i].part) == 0 &&
                    strcmp(jobs[j].dst, jobs[i].dst) == 0 &&
                    jobs[j].id < jobs[lowest].id)
                {
                    lowest = j;
                }
            }
            if (lowest != i)
            {
                continue;
            }
        }
        distinct = dest_group(jobs, n, i, members, &m);
        if (jobs[i].force)
        {
            nforce++;
        }
        for (fi = 0; fi < m; fi++)
        {
            if (jobs[members[fi]].force)
            {
                nforce++;
            }
        }
        if (distinct >= 2 && nforce != 1)
        {
            unresolved++;
        }
    }
    return unresolved;
}

int
job_clear_done(JOB_STORE *store, char *err, size_t errsz)
{
    JOB *jobs = NULL;
    int n;
    int i;
    int removed = 0;

    n = job_load_all(store, &jobs, err, errsz);
    if (n < 0)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        if (jobs[i].stored_state == JOB_STATE_SUCCEEDED ||
            jobs[i].stored_state == JOB_STATE_FAILED)
        {
            char path[JOB_PATHBUF];

            job_path(store, jobs[i].id, path, sizeof(path));
            if (unlink(path) == 0)
            {
                removed++;
            }
        }
    }
    free(jobs);
    return removed;
}

/* ---------------- push ---------------- */

static void
print_plan(const JOB *jobs, int n, FILE *out)
{
    int i;

    fprintf(out, "planned operations:\n");
    for (i = 0; i < n; i++)
    {
        if (jobs[i].stored_state == JOB_STATE_SUCCEEDED)
        {
            continue;
        }
        fprintf(out, "  job %-6lu %-11s %s -> %s:%s%s\n",
                jobs[i].id,
                job_state_name((JOB_STATE)jobs[i].stored_state),
                jobs[i].src, jobs[i].part, jobs[i].dst,
                jobs[i].force ? "  [--force]" : "");
    }
    fprintf(out, "\n");
}

/* Interactive resolution of >=2 force candidates on one
 * destination (rule 4).  Returns the winning index into cand[], or
 * -1 to abort. */
static int
ask_force_choice(const JOB *jobs, const int *cand, int nc, FILE *in,
                 FILE *out)
{
    char line[64];
    int i;

    fprintf(out,
            "conflict: %d --force candidates target %s:%s\n",
            nc, jobs[cand[0]].part, jobs[cand[0]].dst);
    for (i = 0; i < nc; i++)
    {
        const JOB *j = &jobs[cand[i]];

        fprintf(out, "  [%d] job %lu  %s\n"
                     "        size=%llu bytes  sha256=%s  mtime_ns=%lld\n",
                i + 1, j->id, j->src,
                (unsigned long long)j->size, j->sha256,
                (long long)j->mtime_ns);
    }
    fprintf(out, "choose the candidate to keep [1-%d]: ", nc);
    fflush(out);

    if (fgets(line, sizeof(line), in) == NULL)
    {
        fprintf(out, "\nno selection received; aborting "
                     "(nothing was written)\n");
        return -1;
    }
    {
        long v = strtol(line, NULL, 10);

        if (v >= 1 && v <= nc)
        {
            return (int)(v - 1);
        }
    }
    fprintf(out, "invalid selection; aborting (nothing was written)\n");
    return -1;
}

int
job_push(JOB_STORE *store, const char *image_path, int interactive,
         char *err, size_t errsz)
{
    JOB *jobs = NULL;
    int n;
    int i;
    int j;
    int failures = 0;
    int skipped = 0;
    int succeeded = 0;
    int unresolved;
    char *sel = NULL;
    VMIMAGE_INFO info;
    VMPART efi;
    char verr[256];
    int img_fd = -1;
    int writer_ok = 0;

    n = job_load_all(store, &jobs, err, errsz);
    if (n < 0)
    {
        return 1;
    }
    if (n == 0)
    {
        printf("queue is empty; nothing to push\n");
        free(jobs);
        return 0;
    }

    sel = calloc((size_t)n, 1);
    if (sel == NULL)
    {
        snprintf(err, errsz, "out of memory");
        free(jobs);
        return 1;
    }

    /* Drop stale superseded marks (winner gone, superseded itself,
     * or moved to another destination). */
    for (i = 0; i < n; i++)
    {
        int found = 0;

        if (jobs[i].superseded_by == 0)
        {
            continue;
        }
        for (j = 0; j < n; j++)
        {
            if (jobs[j].id == jobs[i].superseded_by &&
                jobs[j].superseded_by == 0 &&
                strcmp(jobs[j].part, jobs[i].part) == 0 &&
                strcmp(jobs[j].dst, jobs[i].dst) == 0)
            {
                found = 1;
                break;
            }
        }
        if (!found)
        {
            jobs[i].superseded_by = 0;
            (void)job_save(store, &jobs[i]);
        }
    }

    /* Step 1: compute states; report the plan. */
    unresolved = job_compute_states(jobs, n);
    print_plan(jobs, n, stdout);

    /* rule 4: >=2 force candidates on one destination */
    for (i = 0; i < n; i++)
    {
        int cand[64];
        int nc = 0;
        int fi;

        if (jobs[i].stored_state != JOB_STATE_CONFLICT)
        {
            continue;
        }
        for (j = 0; j < n; j++)
        {
            if (jobs[j].stored_state != JOB_STATE_CONFLICT ||
                !jobs[j].force)
            {
                continue;
            }
            if (strcmp(jobs[j].part, jobs[i].part) != 0 ||
                strcmp(jobs[j].dst, jobs[i].dst) != 0)
            {
                continue;
            }
            cand[nc++] = j;
        }
        /* dedupe cand by destination: only handle the lowest id */
        {
            int k;
            int lowest = i;

            for (k = 0; k < n; k++)
            {
                if (jobs[k].stored_state == JOB_STATE_CONFLICT &&
                    jobs[k].force &&
                    strcmp(jobs[k].part, jobs[i].part) == 0 &&
                    strcmp(jobs[k].dst, jobs[i].dst) == 0 &&
                    jobs[k].id < jobs[lowest].id)
                {
                    lowest = k;
                }
            }
            if (lowest != i)
            {
                continue;
            }
        }
        if (nc >= 2)
        {
            int pick;

            if (!interactive)
            {
                snprintf(err, errsz,
                         "%d --force candidates target %s:%s; run "
                         "'job push' interactively to choose one",
                         nc, jobs[i].part, jobs[i].dst);
                free(sel);
                free(jobs);
                return 1;
            }
            pick = ask_force_choice(jobs, cand, nc, stdin, stdout);
            if (pick < 0)
            {
                snprintf(err, errsz, "conflict unresolved by user");
                free(sel);
                free(jobs);
                return 1;
            }
            for (fi = 0; fi < nc; fi++)
            {
                if (fi != pick)
                {
                    jobs[cand[fi]].superseded_by =
                        jobs[cand[pick]].id;
                }
                (void)job_save(store, &jobs[cand[fi]]);
            }
        }
    }

    /* Recompute after interactive resolution: a picked conflict is
     * now resolved and must not abort the push. */
    unresolved = job_compute_states(jobs, n);

    if (unresolved > 0)
    {
        fprintf(stdout, "unresolved destination conflicts:\n");
        for (i = 0; i < n; i++)
        {
            int k;
            int first = 1;

            if (jobs[i].stored_state != JOB_STATE_CONFLICT)
            {
                continue;
            }
            for (k = 0; k < i; k++)
            {
                if (jobs[k].stored_state == JOB_STATE_CONFLICT &&
                    strcmp(jobs[k].part, jobs[i].part) == 0 &&
                    strcmp(jobs[k].dst, jobs[i].dst) == 0)
                {
                    first = 0;
                    break;
                }
            }
            if (!first)
            {
                continue;
            }
            /* skip groups already resolved by a single --force
             * candidate (their losers show CONFLICT but will be
             * superseded, not fought over) */
            {
                int fi;
                int nforce = 0;

                if (jobs[i].force)
                {
                    nforce++;
                }
                for (fi = 0; fi < n; fi++)
                {
                    if (fi != i &&
                        jobs[fi].stored_state != JOB_STATE_SUCCEEDED &&
                        strcmp(jobs[fi].part, jobs[i].part) == 0 &&
                        strcmp(jobs[fi].dst, jobs[i].dst) == 0 &&
                        jobs[fi].force)
                    {
                        nforce++;
                    }
                }
                if (nforce == 1)
                {
                    continue;
                }
            }
            fprintf(stdout, "  %s:%s\n", jobs[i].part, jobs[i].dst);
            for (k = 0; k < n; k++)
            {
                if (jobs[k].stored_state == JOB_STATE_CONFLICT &&
                    strcmp(jobs[k].part, jobs[i].part) == 0 &&
                    strcmp(jobs[k].dst, jobs[i].dst) == 0)
                {
                    fprintf(stdout,
                            "    job %lu  %s  size=%llu  sha256=%s  "
                            "force=%d\n",
                            jobs[k].id, jobs[k].src,
                            (unsigned long long)jobs[k].size,
                            jobs[k].sha256, jobs[k].force);
                }
            }
        }
        snprintf(err, errsz,
                 "%d destination conflict(s) unresolved; mark exactly "
                 "one candidate with 'job queue --force ...' or run "
                 "'job push' interactively with competing --force "
                 "candidates (nothing was written)", unresolved);
        free(sel);
        free(jobs);
        return 1;
    }

    /* Selection: exactly one winner per destination.  Superseded
     * jobs never execute; a destination group with several payloads
     * executes only its single --force winner (rules 3/6/7). */
    for (i = 0; i < n; i++)
    {
        int group[64];
        int gm = 0;
        int fi;
        int nforce = 0;
        int force_idx = -1;

        if (jobs[i].stored_state == JOB_STATE_SUCCEEDED ||
            jobs[i].superseded_by != 0)
        {
            continue;
        }
        for (j = 0; j < n; j++)
        {
            if (jobs[j].stored_state == JOB_STATE_SUCCEEDED ||
                jobs[j].superseded_by != 0 || j == i)
            {
                continue;
            }
            if (strcmp(jobs[j].part, jobs[i].part) == 0 &&
                strcmp(jobs[j].dst, jobs[i].dst) == 0)
            {
                group[gm++] = j;
            }
        }
        if (gm == 0)
        {
            sel[i] = 1;                     /* sole candidate */
            continue;
        }
        /* group with other payloads: only a force winner executes */
        if (jobs[i].force)
        {
            nforce++;
            force_idx = i;
        }
        for (fi = 0; fi < gm; fi++)
        {
            if (jobs[group[fi]].force)
            {
                nforce++;
                force_idx = group[fi];
            }
        }
        if (nforce == 1)
        {
            sel[i] = (force_idx == i) ? 1 : 0;
            if (force_idx != i &&
                jobs[i].superseded_by == 0)
            {
                jobs[i].superseded_by = jobs[force_idx].id;
                (void)job_save(store, &jobs[i]);
                printf("job %lu superseded by force candidate "
                       "job %lu (%s:%s); not executed\n",
                       jobs[i].id, jobs[force_idx].id,
                       jobs[i].part, jobs[i].dst);
            }
        }
        /* nforce != 1 with gm > 0 cannot occur here: unresolved
         * conflicts already aborted the push */
    }

    /* Step 2: validate every selected job's source BEFORE writing.
     * A planned (QUEUED/READY) job with a drifted source aborts the
     * entire push; a FAILED retry whose source drifted cannot be a
     * valid retry, so it is dropped from THIS push with a recorded
     * error and the remaining plan proceeds. */
    for (i = 0; i < n; i++)
    {
        char hex[JOB_SHA256_HEX];
        uint64_t size;
        int64_t mtime;

        if (!sel[i])
        {
            continue;
        }
        verr[0] = '\0';
        if (job_sha256_file(jobs[i].src, hex, &size, &mtime,
                            verr, sizeof(verr)) == 0 &&
            size == jobs[i].size && mtime == jobs[i].mtime_ns &&
            strcmp(hex, jobs[i].sha256) == 0)
        {
            continue;                       /* validated */
        }
        if (verr[0] == '\0')
        {
            snprintf(verr, sizeof(verr),
                     "source changed after queueing");
        }
        if (jobs[i].stored_state == JOB_STATE_FAILED)
        {
            snprintf(jobs[i].error, sizeof(jobs[i].error),
                     "retry dropped: %s", verr);
            (void)job_save(store, &jobs[i]);
            printf("job %-6lu dropped from this push: %s\n",
                   jobs[i].id, jobs[i].error);
            sel[i] = 0;
            continue;
        }
        /* planned job with a drifted source: record the failure on
         * the job (so later pushes treat it as a droppable retry)
         * and abort this push with nothing written */
        snprintf(jobs[i].error, sizeof(jobs[i].error), "%s", verr);
        jobs[i].stored_state = JOB_STATE_FAILED;
        (void)job_save(store, &jobs[i]);
        snprintf(err, errsz,
                 "source validation failed for job %lu: %s "
                 "(nothing was written)",
                 jobs[i].id, verr);
        free(sel);
        free(jobs);
        return 1;
    }

    /* Step 3: verify the image layout. */
    if (vmimg_verify(image_path, verr, sizeof(verr)) != 0)
    {
        snprintf(err, errsz, "image verification failed: %s", verr);
        free(sel);
        free(jobs);
        return 1;
    }
    if (vmimg_info(image_path, &info, verr, sizeof(verr)) != 0 ||
        vmimg_find_partition(&info, "EFI", &efi) != 0)
    {
        snprintf(err, errsz, "cannot read image layout: %s", verr);
        free(sel);
        free(jobs);
        return 1;
    }

    /* Step 4: writer availability. */
    img_fd = open(image_path, O_RDWR);
    if (img_fd < 0)
    {
        snprintf(err, errsz, "cannot open image for writing: %s",
                 strerror(errno));
        free(sel);
        free(jobs);
        return 1;
    }
    if (vmfat_probe(img_fd, efi.first_lba * VMIMG_SECTOR,
                    efi.size_sectors * VMIMG_SECTOR,
                    verr, sizeof(verr)) == 0)
    {
        writer_ok = 1;
    }

    /* Step 5: execute. */
    for (i = 0; i < n; i++)
    {
        JOB *job = &jobs[i];
        uint8_t *data = NULL;
        size_t len = 0;
        char jerr[256];

        if (!sel[i])
        {
            continue;
        }

        if (strcmp(job->part, "SYSTEM") == 0)
        {
            /* limitation, not corruption: leave unexecuted */
            printf("job %-6lu SKIPPED  SYSTEM:%s - no filesystem "
                   "writer (SYSTEM is unformatted by design and is "
                   "never written)\n", job->id, job->dst);
            skipped++;
            continue;
        }
        if (!writer_ok)
        {
            job->stored_state = JOB_STATE_FAILED;
            snprintf(job->error, sizeof(job->error),
                     "EFI writer unavailable (volume not FAT32?)");
            (void)job_save(store, job);
            printf("job %-6lu FAILED   %s\n", job->id, job->error);
            failures++;
            continue;
        }

        job->stored_state = JOB_STATE_RUNNING;
        job->error[0] = '\0';
        (void)job_save(store, job);

        {
            FILE *f = fopen(job->src, "rb");

            if (f == NULL)
            {
                snprintf(jerr, sizeof(jerr), "cannot reopen source: %s",
                         strerror(errno));
                goto job_fail;
            }
            data = malloc(job->size > 0 ? (size_t)job->size : 1);
            if (data == NULL ||
                (job->size > 0 &&
                 fread(data, 1, (size_t)job->size, f) != (size_t)job->size))
            {
                fclose(f);
                snprintf(jerr, sizeof(jerr), "cannot read source");
                goto job_fail;
            }
            len = (size_t)job->size;
            fclose(f);
        }

        if (vmfat_write_file(img_fd,
                             efi.first_lba * VMIMG_SECTOR,
                             efi.size_sectors * VMIMG_SECTOR,
                             job->dst, data, len, job->force,
                             jerr, sizeof(jerr)) != 0)
        {
            goto job_fail;
        }

        /* verify by reading back from the image */
        {
            uint8_t *back = NULL;
            size_t back_len = 0;

            if (vmfat_read_file(img_fd,
                                efi.first_lba * VMIMG_SECTOR,
                                efi.size_sectors * VMIMG_SECTOR,
                                job->dst, &back, &back_len,
                                jerr, sizeof(jerr)) != 0 ||
                back_len != len || memcmp(back, data, len) != 0)
            {
                free(back);
                snprintf(jerr, sizeof(jerr),
                         "post-write verification failed");
                goto job_fail;
            }
            free(back);
        }

        free(data);
        data = NULL;
        job->stored_state = JOB_STATE_SUCCEEDED;
        (void)job_save(store, job);
        printf("job %-6lu SUCCEEDED %s -> %s:%s (%llu bytes)\n",
               job->id, job->src, job->part, job->dst,
               (unsigned long long)len);
        succeeded++;
        continue;

job_fail:
        free(data);
        job->stored_state = JOB_STATE_FAILED;
        snprintf(job->error, sizeof(job->error), "%s", jerr);
        (void)job_save(store, job);
        printf("job %-6lu FAILED   %s:%s - %s\n",
               job->id, job->part, job->dst, jerr);
        failures++;
    }

    close(img_fd);
    printf("\npush summary: %d succeeded, %d failed, %d skipped\n",
           succeeded, failures, skipped);

    free(sel);
    free(jobs);
    if (failures > 0 || skipped > 0)
    {
        return 1;
    }
    return 0;
}
