/*
 * test_vmfs.c - FUSE integration suite for the vmfs tool.
 *
 * Drives the vmfs binary as a child process, performs real POSIX
 * operations through the mountpoint, and verifies that the bytes
 * really reached the image with direct vmfat reads (bypassing the
 * page cache of the mount).  Ends with mkvmimg verify.
 *
 * Skips honestly (exit 0, zero checks) when the host cannot mount
 * FUSE at all: no /dev/fuse or no fusermount3 helper.
 *
 * Build: make -C vm test   ->  tests/test_vmfs
 */

#include "vmimg.h"
#include "vmfat.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef VM_BINDIR
#define VM_BINDIR "."
#endif

#define VMFS_BIN  (VM_BINDIR "/vmfs")
#define MKVMIMG   (VM_BINDIR "/mkvmimg")

#define EFI_OFF (VMIMG_EFI_START * VMIMG_SECTOR)
#define EFI_SZ  (VMIMG_EFI_SIZE * VMIMG_SECTOR)

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, name)                                              \
    do {                                                               \
        if (cond) {                                                    \
            g_pass++;                                                 \
            printf("  PASS  %s\n", name);                             \
        } else {                                                       \
            g_fail++;                                                 \
            printf("  FAIL  %s\n", name);                             \
        }                                                              \
    } while (0)

static char g_tmpdir[512];
static char g_image[600];
static char g_mnt[600];
static char g_mnt2[600];

/* ---------------- process helper ---------------- */

/* Run <prog> (NULL-terminated argv), capture stdout+stderr, return
 * the exit status.  Pass out == NULL to skip reading the output
 * (needed for the daemonising mount, whose child keeps the pipe's
 * write end open). */
static int
run(const char *stdin_data, char *out, size_t outsz,
    const char *prog, ...)
{
    va_list ap;
    const char *argv[32];
    int argc = 0;
    int pipe_out[2];
    int pipe_in[2];
    pid_t pid;
    int rc = -1;
    size_t got = 0;

    va_start(ap, prog);
    argv[argc++] = prog;                    /* argv[0] */
    while (argc < 30)
    {
        const char *a = va_arg(ap, const char *);

        argv[argc++] = a;
        if (a == NULL)
        {
            break;
        }
    }
    va_end(ap);

    if (pipe(pipe_out) != 0 || pipe(pipe_in) != 0)
    {
        return -1;
    }
    pid = fork();
    if (pid < 0)
    {
        return -1;
    }
    if (pid == 0)
    {
        dup2(pipe_out[1], STDOUT_FILENO);
        dup2(pipe_out[1], STDERR_FILENO);
        dup2(pipe_in[0], STDIN_FILENO);
        close(pipe_out[0]);
        close(pipe_out[1]);
        close(pipe_in[0]);
        close(pipe_in[1]);
        execv(prog, (char *const *)(uintptr_t)argv);
        _exit(127);
    }
    close(pipe_out[1]);
    close(pipe_in[0]);
    if (stdin_data != NULL)
    {
        (void)write(pipe_in[1], stdin_data, strlen(stdin_data));
    }
    close(pipe_in[1]);
    if (out != NULL && outsz > 0)
    {
        for (;;)
        {
            ssize_t r = read(pipe_out[0], out + got, outsz - got - 1);

            if (r <= 0)
            {
                break;
            }
            got += (size_t)r;
            if (got + 1 >= outsz)
            {
                break;
            }
        }
        out[got] = '\0';
    }
    close(pipe_out[0]);
    {
        int st;

        if (waitpid(pid, &st, 0) == pid && WIFEXITED(st))
        {
            rc = WEXITSTATUS(st);
        }
    }
    return rc;
}

/* ---------------- mount state ---------------- */

static int
is_mounted(void)
{
    FILE *f = fopen("/proc/mounts", "r");
    char line[2048];
    int found = 0;

    if (f == NULL)
    {
        return 0;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char src[1024];
        char tgt[1024];
        char type[256];

        if (sscanf(line, "%1023s %1023s %255s", src, tgt, type) == 3 &&
            strcmp(tgt, g_mnt) == 0 && strstr(type, "fuse") != NULL)
        {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static void
sleep_ms(int ms)
{
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
}

/* Poll until the mount state matches <want>; returns the final
 * state. */
static int
wait_mounted(int want)
{
    int i;

    for (i = 0; i < 100; i++)               /* up to 10 s */
    {
        if (is_mounted() == want)
        {
            return want;
        }
        sleep_ms(100);
    }
    return is_mounted();
}

/* ---------------- file helpers ---------------- */

static int
read_file_at(const char *path, char *out, size_t outsz, size_t *len)
{
    int fd = open(path, O_RDONLY);
    ssize_t got;

    if (fd < 0)
    {
        return -1;
    }
    got = read(fd, out, outsz - 1);
    close(fd);
    if (got < 0)
    {
        return -1;
    }
    out[got] = '\0';
    *len = (size_t)got;
    return 0;
}

static int
write_file_at(const char *path, const char *content, int extra_flags)
{
    int fd = open(path, O_WRONLY | O_CREAT | extra_flags, 0644);
    size_t len = strlen(content);
    ssize_t put;

    if (fd < 0)
    {
        return -1;
    }
    put = write(fd, content, len);
    close(fd);
    return (put == (ssize_t)len) ? 0 : -1;
}

/* List <path> (without . and ..) into names[]; returns 0 on
 * success, stores the count in *count. */
static int
listdir(const char *path, char names[][256], int max, int *count)
{
    DIR *d = opendir(path);
    struct dirent *de;
    int n = 0;

    if (d == NULL)
    {
        return -1;
    }
    while ((de = readdir(d)) != NULL)
    {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
        {
            continue;
        }
        if (n < max)
        {
            snprintf(names[n], 256, "%s", de->d_name);
        }
        n++;
    }
    closedir(d);
    *count = n;
    return 0;
}

static int
list_has(char names[][256], int count, const char *name)
{
    int i;

    for (i = 0; i < count && i < 64; i++)
    {
        if (strcmp(names[i], name) == 0)
        {
            return 1;
        }
    }
    return 0;
}

/* ---------------- direct image checks (bypass the mount) ---------------- */

static int
img_read(const char *path, char *out, size_t outsz, size_t *len)
{
    int fd = open(g_image, O_RDONLY);
    uint8_t *buf = NULL;
    size_t blen = 0;
    char err[128];
    int rc;

    if (fd < 0)
    {
        return -1;
    }
    rc = vmfat_read_file(fd, EFI_OFF, EFI_SZ, path, &buf, &blen,
                         err, sizeof(err));
    close(fd);
    if (rc != 0)
    {
        free(buf);
        return -1;
    }
    if (blen + 1 > outsz)
    {
        free(buf);
        return -1;
    }
    memcpy(out, buf, blen);
    out[blen] = '\0';
    *len = blen;
    free(buf);
    return 0;
}

/* vmfat_stat on the image, preserving errno across close(). */
static int
img_stat(const char *path, VMFAT_ENT *e)
{
    int fd = open(g_image, O_RDONLY);
    char err[128];
    int rc;
    int saved;

    if (fd < 0)
    {
        return -1;
    }
    errno = 0;
    rc = vmfat_stat(fd, EFI_OFF, EFI_SZ, path, e, err, sizeof(err));
    saved = errno;
    close(fd);
    errno = saved;
    return rc;
}

/* ---------------- the suite ---------------- */

int
main(void)
{
    char out[4096];
    char buf[512];
    char names[64][256];
    char tmpl[512];
    int n = 0;
    size_t rn = 0;
    int fd;
    int rc;
    VMFAT_ENT e;
    struct stat st;
    struct statvfs sv;

    printf("== vmfs FUSE test suite ==\n");

    /* honest skip: the host cannot mount FUSE at all */
    if (access("/dev/fuse", R_OK | W_OK) != 0)
    {
        printf("[vmfs] skipped: /dev/fuse not available\n");
        return 0;
    }
    if (system("command -v fusermount3 >/dev/null 2>&1") != 0)
    {
        printf("[vmfs] skipped: fusermount3 not found in PATH\n");
        return 0;
    }
    CHECK(access(VMFS_BIN, X_OK) == 0, "vmfs binary is executable");
    CHECK(access(MKVMIMG, X_OK) == 0, "mkvmimg binary is executable");
    if (g_fail != 0)
    {
        return 1;
    }

    /* workspace under /tmp/opencode, never the repository */
    (void)mkdir("/tmp/opencode", 0700);
    snprintf(tmpl, sizeof(tmpl), "/tmp/opencode/vmfs-test-XXXXXX");
    if (mkdtemp(tmpl) == NULL)
    {
        perror("mkdtemp");
        return 1;
    }
    snprintf(g_tmpdir, sizeof(g_tmpdir), "%s", tmpl);
    snprintf(g_image, sizeof(g_image), "%s/img.img", g_tmpdir);
    snprintf(g_mnt, sizeof(g_mnt), "%s/mnt", g_tmpdir);
    snprintf(g_mnt2, sizeof(g_mnt2), "%s/mnt2", g_tmpdir);
    (void)mkdir(g_mnt, 0700);
    (void)mkdir(g_mnt2, 0700);

    /* ---------- CLI surface ---------- */
    printf("[vmfs CLI]\n");
    rc = run(NULL, out, sizeof(out), VMFS_BIN, "help", NULL);
    CHECK(rc == 0 && strstr(out, "Usage") != NULL, "vmfs help succeeds");
    rc = run(NULL, out, sizeof(out), VMFS_BIN, NULL);
    CHECK(rc != 0, "vmfs without a command fails");
    rc = run(NULL, out, sizeof(out), VMFS_BIN, "frobnicate", NULL);
    CHECK(rc != 0, "vmfs rejects an unknown command");

    /* ---------- image + mount ---------- */
    printf("[mount]\n");
    rc = run(NULL, out, sizeof(out), MKVMIMG, "create", g_image, NULL);
    CHECK(rc == 0, "mkvmimg create succeeds");

    rc = run(NULL, NULL, 0, VMFS_BIN, "mount", g_image, g_mnt, NULL);
    CHECK(rc == 0, "vmfs mount returns success (daemonised)");
    CHECK(wait_mounted(1) == 1, "mountpoint appears in /proc/mounts");

    /* the image flock refuses a second mount */
    rc = run(NULL, out, sizeof(out), VMFS_BIN, "mount", g_image, g_mnt2,
             NULL);
    CHECK(rc != 0, "a second mount of the same image is refused");
    CHECK(is_mounted(), "the first mount is unaffected");

    if (!is_mounted())
    {
        printf("[vmfs] aborting: mount never appeared\n");
        printf("\n== result: %d checks, %d passed, %d failed ==\n",
               g_pass + g_fail, g_pass, g_fail);
        return 1;
    }

    /* ---------- operations through the mountpoint ---------- */
    printf("[operations through the mount]\n");
    CHECK(listdir(g_mnt, names, 64, &n) == 0 && n == 0,
          "fresh image root is empty");

    /* create + write + close publishes the file */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/hello.txt", g_mnt);
        CHECK(write_file_at(path, "Hello EFI mount!", O_TRUNC) == 0,
              "create + write through the mount");
    }
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/hello.txt", g_mnt);
        CHECK(read_file_at(path, buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "Hello EFI mount!") == 0 && rn == 16,
              "read back through the mount");
        CHECK(stat(path, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_size == 16,
              "stat reports a regular file of 16 bytes");
        rc = chmod(path, 0777);
        CHECK(rc != 0 && errno == ENOSYS,
              "chmod fails with ENOSYS (FAT has no permissions)");
        errno = 0;
        CHECK(img_read("/hello.txt", buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "Hello EFI mount!") == 0,
              "content reached the image after close");
    }

    /* directories */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/dir", g_mnt);
        CHECK(mkdir(path, 0755) == 0, "mkdir through the mount");
        snprintf(path, sizeof(path), "%s/dir/nested.bin", g_mnt);
        CHECK(write_file_at(path, "nested-payload", O_TRUNC) == 0,
              "write a nested file");
        errno = 0;
        CHECK(img_read("/dir/nested.bin", buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "nested-payload") == 0,
              "nested file content reached the image");
    }

    /* statfs */
    CHECK(statvfs(g_mnt, &sv) == 0 && sv.f_bsize >= 512 &&
          sv.f_blocks > 0 && sv.f_bavail <= sv.f_blocks &&
          sv.f_namemax == 255 && sv.f_files == 0 && sv.f_ffree == 0,
          "statfs: sane block numbers, 0 inodes (FAT has none)");

    /* append + truncate-through-open + ftruncate grow */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/hello.txt", g_mnt);
        fd = open(path, O_WRONLY | O_APPEND);
        CHECK(fd >= 0 && write(fd, "-MORE", 5) == 5 && close(fd) == 0,
              "append through O_APPEND");
        CHECK(read_file_at(path, buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "Hello EFI mount!-MORE") == 0,
              "appended content reads back");

        /* O_TRUNC overwrite */
        CHECK(write_file_at(path, "short", O_TRUNC) == 0,
              "O_TRUNC overwrites an existing file");
        CHECK(read_file_at(path, buf, sizeof(buf), &rn) == 0 && rn == 5 &&
              strcmp(buf, "short") == 0,
              "truncated content reads back");

        /* ftruncate grow on the open handle exposes zeros */
        fd = open(path, O_RDWR);
        CHECK(fd >= 0 && ftruncate(fd, 32) == 0, "ftruncate grow succeeds");
        if (fd >= 0)
        {
            ssize_t got = read(fd, buf, sizeof(buf));
            int zeros = (got == 32 && memcmp(buf, "short", 5) == 0);
            int i;

            for (i = 5; i < got; i++)
            {
                if (buf[i] != '\0')
                {
                    zeros = 0;
                }
            }
            close(fd);
            CHECK(zeros, "grown region reads as zeros through the mount");
        }
    }

    /* rename (with the file closed) */
    {
        char from[800];
        char to[800];

        snprintf(from, sizeof(from), "%s/hello.txt", g_mnt);
        snprintf(to, sizeof(to), "%s/dir/renamed.txt", g_mnt);
        CHECK(rename(from, to) == 0, "rename through the mount");
        errno = 0;
        CHECK(img_stat("/hello.txt", &e) != 0 && errno == ENOENT,
              "old name is gone in the image");
        errno = 0;
        CHECK(img_read("/dir/renamed.txt", buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "short") == 0,
              "renamed content preserved in the image");

        /* mtime through utimens */
        {
            struct timespec tv[2];

            tv[0].tv_sec = 1600000000;
            tv[0].tv_nsec = 0;
            tv[1].tv_sec = 1600000000;
            tv[1].tv_nsec = 0;
            CHECK(utimensat(AT_FDCWD, to, tv, 0) == 0,
                  "utimensat through the mount");
            CHECK(stat(to, &st) == 0 && st.st_mtime == 1600000000,
                  "stat reports the new mtime");
        }
    }

    /* missing files fail honestly */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/no-such-file", g_mnt);
        errno = 0;
        CHECK(open(path, O_RDONLY) < 0 && errno == ENOENT,
              "opening a missing file fails with ENOENT");
    }

    /* an open-but-unclosed file is already visible (staging) */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/staged.txt", g_mnt);
        fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
        CHECK(fd >= 0 && write(fd, "abc", 3) == 3,
              "create a file and keep it open");
        if (fd >= 0)
        {
            CHECK(listdir(g_mnt, names, 64, &n) == 0 &&
                  list_has(names, n, "staged.txt"),
                  "open file is visible in the directory listing");
            CHECK(stat(path, &st) == 0 && st.st_size == 3,
                  "open file reports its staging size");
            CHECK(close(fd) == 0, "closing publishes the file");
        }
        errno = 0;
        CHECK(img_read("/staged.txt", buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "abc") == 0,
              "staged content reached the image after close");
    }

    /* directory removal rules */
    {
        char path[800];

        snprintf(path, sizeof(path), "%s/dir", g_mnt);
        errno = 0;
        CHECK(rmdir(path) != 0 && errno == ENOTEMPTY,
              "rmdir of a non-empty directory fails with ENOTEMPTY");
        snprintf(path, sizeof(path), "%s/dir/renamed.txt", g_mnt);
        CHECK(unlink(path) == 0, "unlink a file in the directory");
        snprintf(path, sizeof(path), "%s/dir/nested.bin", g_mnt);
        CHECK(unlink(path) == 0, "unlink the nested file");
        snprintf(path, sizeof(path), "%s/dir", g_mnt);
        CHECK(rmdir(path) == 0, "rmdir succeeds once empty");
    }

    /* root holds exactly the one staged file now */
    CHECK(listdir(g_mnt, names, 64, &n) == 0 && n == 1 &&
          strcmp(names[0], "staged.txt") == 0,
          "root lists exactly the remaining file");

    /* ---------- unmount + persistence ---------- */
    printf("[unmount and persistence]\n");
    rc = run(NULL, out, sizeof(out), VMFS_BIN, "umount", g_mnt, NULL);
    CHECK(rc == 0 && wait_mounted(0) == 0, "vmfs umount detaches the mount");
    rc = run(NULL, out, sizeof(out), VMFS_BIN, "umount", g_mnt, NULL);
    CHECK(rc != 0, "a second umount reports failure");

    rc = run(NULL, NULL, 0, VMFS_BIN, "mount", g_image, g_mnt, NULL);
    CHECK(rc == 0 && wait_mounted(1) == 1, "remount succeeds");
    if (is_mounted())
    {
        CHECK(listdir(g_mnt, names, 64, &n) == 0 && n == 1 &&
              strcmp(names[0], "staged.txt") == 0,
              "directory content persisted across unmount");
        errno = 0;
        CHECK(img_read("/staged.txt", buf, sizeof(buf), &rn) == 0 &&
              strcmp(buf, "abc") == 0,
              "file content persisted across unmount");
        rc = run(NULL, out, sizeof(out), VMFS_BIN, "umount", g_mnt, NULL);
        CHECK(rc == 0 && wait_mounted(0) == 0, "final unmount");
    }

    /* ---------- final image check ---------- */
    printf("[final image]\n");
    rc = run(NULL, out, sizeof(out), MKVMIMG, "verify", g_image, NULL);
    CHECK(rc == 0 && strstr(out, "OK") != NULL,
          "mkvmimg verify passes after FUSE work");

    /* never leave a mount behind */
    if (is_mounted())
    {
        (void)run(NULL, NULL, 0, VMFS_BIN, "umount", g_mnt, NULL);
        (void)wait_mounted(0);
    }

    printf("\n== result: %d checks, %d passed, %d failed ==\n",
           g_pass + g_fail, g_pass, g_fail);

    /* leave the workspace behind only on failure, for debugging */
    if (g_fail == 0)
    {
        char cmd[700];

        snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_tmpdir);
        if (system(cmd) != 0)
        {
            /* non-fatal */
        }
    }
    return (g_fail == 0) ? 0 : 1;
}
