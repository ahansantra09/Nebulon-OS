/*
 * vmfs_fuse.c - FUSE presentation of the image's EFI partition.
 *
 * Model:
 *   - one mount per process, single-threaded (-s), no locks needed
 *   - every opened file is staged in a host-side anonymous file
 *     ($TMPDIR): reads are served from the staging copy, writes go
 *     there first
 *   - a file's content reaches the image on FLUSH/FSYNC (i.e. when
 *     it is closed), through vmfat_write_file_from_fd, which keeps
 *     the image's "data first, publish last" guarantee: a file never
 *     appears half-written, and a crash mid-copy leaves only orphan
 *     clusters
 *   - newly created files are invisible in the image until close;
 *     getattr already reports the staging size while they are open
 *   - directories carry no on-disk "." / ".." (see vmfat.h); readdir
 *     synthesises them
 *   - FAT has no permissions: files read 0644, dirs 0755, chmod and
 *     chown are not implemented (ENOSYS)
 *
 * Only the EFI partition is ever opened; SYSTEM stays raw.
 */

#define FUSE_USE_VERSION 31

#include "vmfs.h"
#include "vmfat.h"
#include "vmimg.h"

#include <fuse3/fuse.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <sys/wait.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1u << 0)
#endif

#define VMFS_ERRSZ      512     /* vmfat message buffer               */

typedef struct VMFS_HANDLE
{
    struct VMFS_HANDLE *next;
    char     path[VMFAT_MAX_PATH];
    int      tmpfd;             /* staging file (already unlinked)    */
    int      dirty;             /* staging differs from the image     */
    int      published;         /* entry exists in the image          */
    int      dead;              /* entry was removed/renamed away     */
} VMFS_HANDLE;

typedef struct
{
    int      fd;                /* image, opened O_RDWR + locked      */
    uint64_t part_off;
    uint64_t part_size;
    VMFS_HANDLE *handles;
} VMFS_STATE;

static VMFS_STATE g_state;

static VMFS_STATE *
state(void)
{
    return (VMFS_STATE *)fuse_get_context()->private_data;
}

/* Map a failed vmfat_* call (errno set) to a negative errno. */
static int
vfs_err(int fallback)
{
    return (errno != 0) ? -errno : -fallback;
}

/* Synthetic but stable inode number for a path (FNV-1a 64; never 0
 * or 1, which are reserved for invalid and the root).  Needed so
 * CREATE/LOOKUP replies carry a usable nodeid. */
static uint64_t
path_ino(const char *path)
{
    uint64_t h = 1469598103934665603ull;
    const unsigned char *p = (const unsigned char *)path;

    while (*p != '\0')
    {
        h ^= (uint64_t)*p++;
        h *= 1099511628211ull;
    }
    if (h <= 1)
    {
        h += 2;
    }
    return h;
}

/* Current size of a handle's staging file. */
static off_t
staging_size(const VMFS_HANDLE *h)
{
    struct stat ts;

    if (h->tmpfd >= 0 && fstat(h->tmpfd, &ts) == 0)
    {
        return ts.st_size;
    }
    return 0;
}

/* ---------------- staging files ---------------- */

static int
staging_open(void)
{
    const char *dir = getenv("TMPDIR");
    char tpl[4096];
    int fd;

    if (dir == NULL || dir[0] == '\0')
    {
        dir = "/tmp";
    }
    if (snprintf(tpl, sizeof(tpl), "%s/vmfs-XXXXXX", dir) >=
        (int)sizeof(tpl))
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    fd = mkstemp(tpl);
    if (fd >= 0)
    {
        (void)unlink(tpl);      /* anonymous: no path left behind */
    }
    return fd;
}

static VMFS_HANDLE *
handle_new(VMFS_STATE *s, const char *path)
{
    VMFS_HANDLE *h = calloc(1, sizeof *h);

    if (h == NULL)
    {
        return NULL;
    }
    snprintf(h->path, sizeof h->path, "%s", path);
    h->tmpfd = staging_open();
    if (h->tmpfd < 0)
    {
        free(h);
        return NULL;
    }
    h->next = s->handles;
    s->handles = h;
    return h;
}

static VMFS_HANDLE *
handle_find(VMFS_STATE *s, const char *path)
{
    VMFS_HANDLE *h;

    for (h = s->handles; h != NULL; h = h->next)
    {
        if (strcmp(h->path, path) == 0)
        {
            return h;
        }
    }
    return NULL;
}

static void
handle_drop(VMFS_STATE *s, VMFS_HANDLE *h)
{
    VMFS_HANDLE **pp = &s->handles;

    while (*pp != NULL && *pp != h)
    {
        pp = &(*pp)->next;
    }
    if (*pp == h)
    {
        *pp = h->next;
    }
    if (h->tmpfd >= 0)
    {
        (void)close(h->tmpfd);
    }
    free(h);
}

static void
handles_mark_dead(VMFS_STATE *s, const char *path, int is_dir)
{
    VMFS_HANDLE *h;
    size_t len = strlen(path);

    for (h = s->handles; h != NULL; h = h->next)
    {
        if (strcmp(h->path, path) == 0)
        {
            h->dead = 1;
        }
        else if (is_dir && strncmp(h->path, path, len) == 0 &&
                 h->path[len] == '/')
        {
            h->dead = 1;
        }
    }
}

/* After a rename: handles for a replaced target die, handles for the
 * source (or its subtree) follow the new name. */
static void
handles_on_rename(VMFS_STATE *s, const char *from, const char *to,
                  int src_is_dir)
{
    VMFS_HANDLE *h;
    size_t len = strlen(from);

    for (h = s->handles; h != NULL; h = h->next)
    {
        if (strcmp(h->path, to) == 0)
        {
            h->dead = 1;
        }
        if (strcmp(h->path, from) == 0)
        {
            snprintf(h->path, sizeof h->path, "%s", to);
        }
        else if (src_is_dir && strncmp(h->path, from, len) == 0 &&
                 h->path[len] == '/')
        {
            char tail[VMFAT_MAX_PATH];

            snprintf(tail, sizeof tail, "%s", h->path + len);
            snprintf(h->path, sizeof h->path, "%s%s", to, tail);
        }
    }
}

/* Push a dirty, live handle's staging content into the image. */
static int
handle_publish(VMFS_STATE *s, VMFS_HANDLE *h)
{
    char err[VMFS_ERRSZ];
    off_t sz;

    if (h->dead || !h->dirty)
    {
        return 0;
    }
    sz = lseek(h->tmpfd, 0, SEEK_END);
    if (sz < 0)
    {
        return -EIO;
    }
    err[0] = '\0';
    errno = 0;
    if (vmfat_write_file_from_fd(s->fd, s->part_off, s->part_size,
                                 h->path, h->tmpfd, (uint64_t)sz,
                                 1, err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    h->dirty = 0;
    h->published = 1;
    return 0;
}

/* ---------------- FUSE operations ---------------- */

static int
vmfs_getattr(const char *path, struct stat *sb,
             struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFAT_ENT e;
    char err[VMFS_ERRSZ];
    VMFS_HANDLE *h;

    (void)fi;
    memset(sb, 0, sizeof *sb);
    if (strcmp(path, "/") == 0)
    {
        sb->st_ino = 1;
        sb->st_mode = S_IFDIR | 0755;
        sb->st_nlink = 2;
        return 0;
    }
    sb->st_ino = (ino_t)path_ino(path);

    err[0] = '\0';
    errno = 0;
    if (vmfat_stat(s->fd, s->part_off, s->part_size, path, &e,
                   err, sizeof err) != 0)
    {
        if (errno != ENOENT)
        {
            return vfs_err(EIO);
        }
        /* Not in the image yet: libfuse stats a file right after
         * op.create (to build the CREATE reply), and a created file
         * only reaches the image when it is closed.  Serve the
         * staged handle instead of failing the whole CREATE. */
        h = handle_find(s, path);
        if (h == NULL || h->dead || h->published)
        {
            return -ENOENT;
        }
        sb->st_mode = S_IFREG | 0644;
        sb->st_nlink = 1;
        sb->st_size = staging_size(h);
        sb->st_blocks = (blkcnt_t)((sb->st_size + 511) / 512);
        sb->st_atime = (time_t)time(NULL);
        sb->st_ctime = sb->st_atime;
        sb->st_mtime = sb->st_atime;
        return 0;
    }
    if (e.is_dir)
    {
        sb->st_mode = S_IFDIR | 0755;
        sb->st_nlink = 2;
    }
    else
    {
        sb->st_mode = S_IFREG | 0644;
        sb->st_nlink = 1;
        sb->st_size = (off_t)e.size;
        sb->st_blocks = (blkcnt_t)((e.size + 511u) / 512u);
    }
    sb->st_atime = (time_t)e.mtime;
    sb->st_ctime = (time_t)e.mtime;
    sb->st_mtime = (time_t)e.mtime;

    /* an open, unflushed file reports its staging size */
    h = handle_find(s, path);
    if (h != NULL && h->dirty && !h->dead && !e.is_dir)
    {
        sb->st_size = staging_size(h);
        sb->st_blocks = (blkcnt_t)((sb->st_size + 511) / 512);
    }
    return 0;
}

static int
vmfs_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
             off_t off, struct fuse_file_info *fi,
             enum fuse_readdir_flags flags)
{
    VMFS_STATE *s = state();
    VMFAT_ENT *ents = NULL;
    int max = 64;
    int count = 0;
    int i;
    char err[VMFS_ERRSZ];

    (void)off;
    (void)fi;
    (void)flags;

    if (filler(buf, ".", NULL, 0, 0) != 0 ||
        filler(buf, "..", NULL, 0, 0) != 0)
    {
        return 0;
    }

    for (;;)
    {
        VMFAT_ENT *grown = realloc(ents, (size_t)max * sizeof *ents);

        if (grown == NULL)
        {
            free(ents);
            return -ENOMEM;
        }
        ents = grown;
        err[0] = '\0';
        errno = 0;
        if (vmfat_list(s->fd, s->part_off, s->part_size, path,
                       ents, max, &count, err, sizeof err) == 0)
        {
            break;
        }
        if (errno == EOVERFLOW && count >= 0 && max < 65536)
        {
            max = count + 64;
            continue;
        }
        free(ents);
        return vfs_err(EIO);
    }
    for (i = 0; i < count; i++)
    {
        if (filler(buf, ents[i].name, NULL, 0, 0) != 0)
        {
            free(ents);
            return 0;
        }
    }

    /* files created here but not closed yet are not in the image
     * yet; list them anyway so the tree is never missing an entry
     * that getattr already serves */
    {
        VMFS_HANDLE *h;
        size_t plen = strlen(path);

        for (h = s->handles; h != NULL; h = h->next)
        {
            const char *leaf;
            size_t skip;
            int seen = 0;

            if (h->dead || h->published)
            {
                continue;
            }
            if (strncmp(h->path, path, plen) != 0)
            {
                continue;
            }
            /* the separator: path "/" already ends in one, other
             * directories do not */
            skip = plen;
            if (path[plen - 1] != '/')
            {
                if (h->path[skip] != '/')
                {
                    continue;
                }
                skip++;
            }
            leaf = h->path + skip;
            if (leaf[0] == '\0' || strchr(leaf, '/') != NULL)
            {
                continue;           /* the dir itself, or deeper */
            }
            for (i = 0; i < count; i++)
            {
                if (strcmp(ents[i].name, leaf) == 0)
                {
                    seen = 1;
                    break;
                }
            }
            if (!seen && filler(buf, leaf, NULL, 0, 0) != 0)
            {
                break;
            }
        }
    }
    free(ents);
    return 0;
}

static int
vmfs_open(const char *path, struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFAT_ENT e;
    char err[VMFS_ERRSZ];
    VMFS_HANDLE *h;
    int acc = fi->flags & O_ACCMODE;

    err[0] = '\0';
    errno = 0;
    if (vmfat_stat(s->fd, s->part_off, s->part_size, path, &e,
                   err, sizeof err) != 0)
    {
        return vfs_err(ENOENT);
    }
    if (e.is_dir)
    {
        if (acc != O_RDONLY)
        {
            return -EISDIR;
        }
        fi->fh = 0;
        return 0;
    }

    h = handle_new(s, path);
    if (h == NULL)
    {
        return -ENOMEM;
    }
    if ((fi->flags & O_TRUNC) == 0 && e.size > 0)
    {
        err[0] = '\0';
        errno = 0;
        if (vmfat_read_file_to_fd(s->fd, s->part_off, s->part_size,
                                  path, h->tmpfd, err, sizeof err) != 0)
        {
            int rc = vfs_err(EIO);

            handle_drop(s, h);
            return rc;
        }
    }
    if ((fi->flags & O_TRUNC) != 0)
    {
        h->dirty = 1;           /* publish the empty file on close */
    }
    h->published = 1;
    fi->fh = (uint64_t)(uintptr_t)h;
    return 0;
}

static int
vmfs_create(const char *path, mode_t mode, struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFAT_ENT e;
    char err[VMFS_ERRSZ];
    VMFS_HANDLE *h;

    (void)mode;
    err[0] = '\0';
    errno = 0;
    if (vmfat_stat(s->fd, s->part_off, s->part_size, path, &e,
                   err, sizeof err) == 0)
    {
        return -EEXIST;
    }
    if (errno != ENOENT)
    {
        return vfs_err(EIO);
    }
    h = handle_new(s, path);
    if (h == NULL)
    {
        return -ENOMEM;
    }
    h->dirty = 1;               /* materialise on close, even empty */
    h->published = 0;
    fi->fh = (uint64_t)(uintptr_t)h;
    return 0;
}

static int
vmfs_read(const char *path, char *buf, size_t size, off_t off,
          struct fuse_file_info *fi)
{
    VMFS_HANDLE *h = (VMFS_HANDLE *)(uintptr_t)fi->fh;
    ssize_t n;

    (void)path;
    if (h == NULL || h->tmpfd < 0)
    {
        return -EBADF;
    }
    n = pread(h->tmpfd, buf, size, off);
    if (n < 0)
    {
        return -EIO;
    }
    return (int)n;
}

static int
vmfs_write(const char *path, const char *buf, size_t size, off_t off,
           struct fuse_file_info *fi)
{
    VMFS_HANDLE *h = (VMFS_HANDLE *)(uintptr_t)fi->fh;
    ssize_t n;

    (void)path;
    if (h == NULL || h->tmpfd < 0)
    {
        return -EBADF;
    }
    n = pwrite(h->tmpfd, buf, size, off);
    if (n < 0)
    {
        return -EIO;
    }
    h->dirty = 1;
    return (int)n;
}

static int
vmfs_truncate(const char *path, off_t length, struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFS_HANDLE *h = NULL;
    char err[VMFS_ERRSZ];

    if (length < 0)
    {
        return -EINVAL;
    }
    if (fi != NULL && fi->fh != 0)
    {
        h = (VMFS_HANDLE *)(uintptr_t)fi->fh;
    }
    if (h == NULL)
    {
        h = handle_find(s, path);       /* some other fd has it open */
    }
    if (h != NULL)
    {
        if (ftruncate(h->tmpfd, length) != 0)
        {
            return -EIO;
        }
        h->dirty = 1;
        return 0;
    }
    err[0] = '\0';
    errno = 0;
    if (vmfat_truncate(s->fd, s->part_off, s->part_size, path,
                       (uint64_t)length, err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    return 0;
}

static int
vmfs_flush(const char *path, struct fuse_file_info *fi)
{
    VMFS_HANDLE *h = (fi != NULL) ? (VMFS_HANDLE *)(uintptr_t)fi->fh : NULL;

    (void)path;
    if (h == NULL)
    {
        return 0;
    }
    return handle_publish(state(), h);
}

static int
vmfs_release(const char *path, struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFS_HANDLE *h = (VMFS_HANDLE *)(uintptr_t)fi->fh;

    (void)path;
    if (h == NULL)
    {
        return 0;
    }
    (void)handle_publish(s, h);     /* safety net; FLUSH reports errors */
    handle_drop(s, h);
    return 0;
}

static int
vmfs_fsync(const char *path, int datasync, struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFS_HANDLE *h = (fi != NULL) ? (VMFS_HANDLE *)(uintptr_t)fi->fh : NULL;
    int rc = 0;

    (void)path;
    (void)datasync;
    if (h != NULL)
    {
        rc = handle_publish(s, h);
    }
    if (rc == 0 && fsync(s->fd) != 0)
    {
        rc = -EIO;
    }
    return rc;
}

static int
vmfs_unlink(const char *path)
{
    VMFS_STATE *s = state();
    char err[VMFS_ERRSZ];

    err[0] = '\0';
    errno = 0;
    if (vmfat_remove_file(s->fd, s->part_off, s->part_size, path,
                          err, sizeof err) != 0)
    {
        /* not in the image yet (still open here): deleting it means
         * marking the staged handle dead */
        if (errno == ENOENT)
        {
            VMFS_HANDLE *h = handle_find(s, path);

            if (h != NULL && !h->dead && !h->published)
            {
                h->dead = 1;
                return 0;
            }
        }
        return vfs_err(EIO);
    }
    handles_mark_dead(s, path, 0);
    return 0;
}

static int
vmfs_rmdir(const char *path)
{
    VMFS_STATE *s = state();
    char err[VMFS_ERRSZ];

    err[0] = '\0';
    errno = 0;
    if (vmfat_remove_dir(s->fd, s->part_off, s->part_size, path,
                         err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    handles_mark_dead(s, path, 1);
    return 0;
}

static int
vmfs_mkdir(const char *path, mode_t mode)
{
    VMFS_STATE *s = state();
    char err[VMFS_ERRSZ];

    (void)mode;
    err[0] = '\0';
    errno = 0;
    if (vmfat_mkdir(s->fd, s->part_off, s->part_size, path,
                    err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    return 0;
}

static int
vmfs_rename(const char *from, const char *to, unsigned int flags)
{
    VMFS_STATE *s = state();
    VMFAT_ENT e;
    int src_is_dir;
    char err[VMFS_ERRSZ];

    if ((flags & ~RENAME_NOREPLACE) != 0u)
    {
        return -EINVAL;                 /* no RENAME_EXCHANGE / WHITEOUT */
    }
    err[0] = '\0';
    errno = 0;
    if (vmfat_stat(s->fd, s->part_off, s->part_size, from, &e,
                   err, sizeof err) != 0)
    {
        return vfs_err(ENOENT);
    }
    src_is_dir = e.is_dir;

    err[0] = '\0';
    errno = 0;
    if (vmfat_rename(s->fd, s->part_off, s->part_size, from, to,
                     (flags & RENAME_NOREPLACE) != 0u ? 1 : 0,
                     err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    handles_on_rename(s, from, to, src_is_dir);
    return 0;
}

static int
vmfs_utimens(const char *path, const struct timespec tv[2],
             struct fuse_file_info *fi)
{
    VMFS_STATE *s = state();
    VMFS_HANDLE *h;
    char err[VMFS_ERRSZ];
    int64_t when;

    (void)fi;
    if (tv == NULL)
    {
        when = (int64_t)time(NULL);
    }
    else if (tv[1].tv_nsec == UTIME_OMIT)
    {
        return 0;
    }
    else if (tv[1].tv_nsec == UTIME_NOW)
    {
        when = (int64_t)time(NULL);
    }
    else if (tv[1].tv_nsec < 0 || tv[1].tv_nsec >= 1000000000L)
    {
        return -EINVAL;
    }
    else
    {
        when = (int64_t)tv[1].tv_sec;
    }

    h = handle_find(s, path);
    if (h != NULL && !h->published)
    {
        return 0;               /* not in the image yet: accept, the
                                 * publish step stamps its own time */
    }
    err[0] = '\0';
    errno = 0;
    if (vmfat_set_mtime(s->fd, s->part_off, s->part_size, path, when,
                        err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    return 0;
}

static int
vmfs_statfs(const char *path, struct statvfs *sv)
{
    VMFS_STATE *s = state();
    VMFAT_FSSTAT f;
    char err[VMFS_ERRSZ];

    (void)path;
    memset(sv, 0, sizeof *sv);
    err[0] = '\0';
    errno = 0;
    if (vmfat_fsstat(s->fd, s->part_off, s->part_size, &f,
                     err, sizeof err) != 0)
    {
        return vfs_err(EIO);
    }
    sv->f_bsize = f.cluster_size;
    sv->f_frsize = f.cluster_size;
    sv->f_blocks = f.total_clusters;
    sv->f_bfree = f.free_clusters;
    sv->f_bavail = f.free_clusters;
    sv->f_files = 0;
    sv->f_ffree = 0;
    sv->f_favail = 0;
    sv->f_namemax = 255;
    return 0;
}

static const struct fuse_operations vmfs_ops =
{
    .getattr  = vmfs_getattr,
    .readdir  = vmfs_readdir,
    .open     = vmfs_open,
    .create   = vmfs_create,
    .read     = vmfs_read,
    .write    = vmfs_write,
    .truncate = vmfs_truncate,
    .flush    = vmfs_flush,
    .release  = vmfs_release,
    .fsync    = vmfs_fsync,
    .unlink   = vmfs_unlink,
    .rmdir    = vmfs_rmdir,
    .mkdir    = vmfs_mkdir,
    .rename   = vmfs_rename,
    .utimens  = vmfs_utimens,
    .statfs   = vmfs_statfs,
};

/* ---------------- mount / umount commands ---------------- */

int
vmfs_cmd_mount(const char *image, const char *mountpoint, int foreground,
               int debug)
{
    VMIMAGE_INFO info;
    VMPART efi;
    char err[VMFS_ERRSZ];
    char opts[256];
    char *fargv[10];
    int fargc = 0;
    struct stat mst;

    if (stat(mountpoint, &mst) != 0)
    {
        fprintf(stderr, "vmfs: cannot access mountpoint '%s': %s\n",
                mountpoint, strerror(errno));
        return 1;
    }
    if (!S_ISDIR(mst.st_mode))
    {
        fprintf(stderr, "vmfs: mountpoint '%s' is not a directory\n",
                mountpoint);
        return 1;
    }

    err[0] = '\0';
    if (vmimg_info(image, &info, err, sizeof err) != 0)
    {
        fprintf(stderr, "vmfs: %s: %s\n", image,
                (err[0] != '\0') ? err : "cannot read image layout");
        return 1;
    }
    if (vmimg_find_partition(&info, "EFI", &efi) != 0)
    {
        fprintf(stderr, "vmfs: %s: no EFI partition\n", image);
        return 1;
    }

    memset(&g_state, 0, sizeof g_state);
    g_state.fd = open(image, O_RDWR);
    if (g_state.fd < 0)
    {
        fprintf(stderr, "vmfs: cannot open %s: %s\n",
                image, strerror(errno));
        return 1;
    }
    if (flock(g_state.fd, LOCK_EX | LOCK_NB) != 0)
    {
        fprintf(stderr, "vmfs: %s is already in use "
                "(mounted twice?)\n", image);
        (void)close(g_state.fd);
        return 1;
    }
    g_state.part_off = efi.first_lba * VMIMG_SECTOR;
    g_state.part_size = efi.size_sectors * VMIMG_SECTOR;

    err[0] = '\0';
    if (vmfat_probe(g_state.fd, g_state.part_off, g_state.part_size,
                    err, sizeof err) != 0)
    {
        fprintf(stderr, "vmfs: EFI partition of %s is not a writable "
                "FAT32 volume: %s\n", image,
                (err[0] != '\0') ? err : "probe failed");
        (void)close(g_state.fd);
        return 1;
    }

    if (foreground)
    {
        printf("vmfs: mounting %s (EFI) on %s - Ctrl-C or "
               "'vmfs umount %s'\n", image, mountpoint, mountpoint);
    }

    /* no attribute/entry caching: changes are visible immediately */
    snprintf(opts, sizeof opts,
             "fsname=vmfs,subtype=vmfs,"
             "entry_timeout=0,attr_timeout=0,negative_timeout=0");

    fargv[fargc++] = (char *)"vmfs";
    fargv[fargc++] = (char *)mountpoint;
    if (debug)
    {
        fargv[fargc++] = (char *)"-d";      /* foreground + op log */
    }
    else if (foreground)
    {
        fargv[fargc++] = (char *)"-f";
    }
    fargv[fargc++] = (char *)"-s";          /* single-threaded */
    fargv[fargc++] = (char *)"-o";
    fargv[fargc++] = opts;
    fargv[fargc] = NULL;

    return fuse_main(fargc, fargv, &vmfs_ops, &g_state);
}

int
vmfs_cmd_umount(const char *mountpoint)
{
    pid_t pid;
    int status = 0;

    pid = fork();
    if (pid == 0)
    {
        execlp("fusermount3", "fusermount3", "-u", mountpoint,
               (char *)NULL);
        perror("vmfs: exec fusermount3");
        _exit(127);
    }
    if (pid > 0 && waitpid(pid, &status, 0) == pid &&
        WIFEXITED(status) && WEXITSTATUS(status) == 0)
    {
        printf("unmounted %s\n", mountpoint);
        return 0;
    }
    if (umount2(mountpoint, 0) == 0 ||
        umount2(mountpoint, MNT_DETACH) == 0)
    {
        printf("unmounted %s\n", mountpoint);
        return 0;
    }
    fprintf(stderr, "vmfs: cannot unmount %s: %s\n",
            mountpoint, strerror(errno));
    return 1;
}
