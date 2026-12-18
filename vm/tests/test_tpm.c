/*
 * test_tpm.c - master test suite for the software virtual TPM
 * (vm/src/vtpm.c + vm/tools/tpm).
 *
 * Runs entirely against temporary state directories under
 * /tmp/opencode (env NEB_VTPM_DIR points every child at an isolated
 * store); it never touches the repository, never touches the VM
 * image and never touches the boot chain.
 *
 * This suite exercises a SOFTWARE emulator.  It makes no
 * hardware-TPM claim and no host-attacker-protection claim; it
 * verifies behaviour only (wording, permissions, duplicate
 * rejection, fail-safe corruption handling, removal, and that key
 * material never reaches an output stream).
 *
 * Build: make -C vm test  ->  tests/test_tpm
 */

#include "vtpm.h"

#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>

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

#ifndef TPM_BINDIR
#define TPM_BINDIR "."
#endif

#define TPM_BIN (TPM_BINDIR "/tpm")

static char g_tmpdir[512];          /* store A: NEB_VTPM_DIR        */
static char g_tmpdir2[512];         /* store B: default-dir test    */
static char g_store[600];

/* Every byte every child ever printed, scanned at the end against
 * the actual key material. */
static char g_all[1048576];
static char g_secret_priv1[4096];
static char g_secret_priv2[4096];
static char g_secret_pub[4096];

/* ---------------- child process runner ---------------- */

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
    /* accumulate for the final no-secrets scan */
    if (out != NULL && out[0] != '\0')
    {
        strncat(g_all, out, sizeof(g_all) - strlen(g_all) - 1);
    }
    return rc;
}

/* ---------------- file helpers ---------------- */

static int
file_mode(const char *path, mode_t *mode)
{
    struct stat st;

    if (stat(path, &st) != 0)
    {
        return -1;
    }
    *mode = st.st_mode & 07777;
    return 0;
}

static long
file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0)
    {
        return -1;
    }
    return (long)st.st_size;
}

static int
read_all(const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    int fd = open(path, O_RDONLY);
    size_t got = 0;

    if (fd < 0)
    {
        return -1;
    }
    for (;;)
    {
        ssize_t r = read(fd, buf + got, cap - got);

        if (r <= 0)
        {
            break;
        }
        got += (size_t)r;
        if (got == cap)
        {
            break;
        }
    }
    close(fd);
    *len = got;
    return 0;
}

/* read a whole small text file into a buffer (NUL-terminated) */
static int
read_text(const char *path, char *buf, size_t cap)
{
    uint8_t tmp[65536];
    size_t len = 0;

    if (cap > sizeof(tmp))
    {
        return -1;
    }
    if (read_all(path, tmp, sizeof(tmp), &len) != 0)
    {
        return -1;
    }
    if (len >= cap)
    {
        return -1;
    }
    memcpy(buf, tmp, len);
    buf[len] = '\0';
    return 0;
}

static int
write_text(const char *path, const char *text)
{
    size_t len = strlen(text);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

    if (fd < 0)
    {
        return -1;
    }
    if (write(fd, text, len) != (ssize_t)len)
    {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static int
copy_file(const char *src, const char *dst, mode_t mode)
{
    uint8_t buf[65536];
    size_t len = 0;
    int fd;

    if (read_all(src, buf, sizeof(buf), &len) != 0)
    {
        return -1;
    }
    fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0)
    {
        return -1;
    }
    if (write(fd, buf, len) != (ssize_t)len)
    {
        close(fd);
        return -1;
    }
    close(fd);
    if (chmod(dst, mode) != 0)
    {
        return -1;
    }
    return 0;
}

static int
count_files(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;

    if (d == NULL)
    {
        return -1;
    }
    while ((e = readdir(d)) != NULL)
    {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
        {
            continue;
        }
        n++;
    }
    closedir(d);
    return n;
}

/* second line of a PEM file = the base64 body (must never be
 * printed by the tool) */
static int
pem_body(const char *path, char *out, size_t outsz)
{
    char buf[8192];
    char *start;
    char *end;
    size_t len;

    if (read_text(path, buf, sizeof(buf)) != 0)
    {
        return -1;
    }
    start = strchr(buf, '\n');
    if (start == NULL)
    {
        return -1;
    }
    start++;
    end = strchr(start, '\n');
    if (end == NULL)
    {
        return -1;
    }
    len = (size_t)(end - start);
    if (len == 0 || len >= outsz)
    {
        return -1;
    }
    memcpy(out, start, len);
    out[len] = '\0';
    return 0;
}

/* path join into a static buffer */
static const char *
p2(const char *a, const char *b)
{
    static char buf[1200];

    snprintf(buf, sizeof(buf), "%s/%s", a, b);
    return buf;
}

static const char *
p3(const char *a, const char *b, const char *c)
{
    static char buf[1200];

    snprintf(buf, sizeof(buf), "%s/%s/%s", a, b, c);
    return buf;
}

/* ---------------- tests ---------------- */

static void
section_help_and_wording(void)
{
    char out[16384];
    int rc;

    printf("[help and honest wording]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "help", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "Usage:") != NULL,
          "help exits 0 with usage");
    CHECK(strstr(out, "SOFTWARE emulator") != NULL,
          "help labels itself a software emulator");
    CHECK(strstr(out, "not a hardware TPM") != NULL,
          "help says NOT a hardware TPM");
    CHECK(strstr(out, "boot chain") != NULL,
          "help states it does not modify the boot chain");
    CHECK(strstr(out, "host attacker") != NULL,
          "help disclaims host-attacker protection");
    CHECK(strstr(out, "key add <name>") != NULL &&
          strstr(out, "key list") != NULL &&
          strstr(out, "key remove <name>") != NULL &&
          strstr(out, "verify") != NULL,
          "help documents all four commands");
    CHECK(strstr(out, "State directory:") != NULL &&
          strstr(out, g_store) != NULL,
          "help shows the effective state directory");
}

static void
section_fresh_store(void)
{
    char out[16384];
    mode_t m;
    int rc;

    printf("[fresh store]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not initialised") != NULL,
          "verify on a missing store fails clearly");
    CHECK(strstr(out, "SOFTWARE emulator") != NULL &&
          strstr(out, "not a hardware TPM") != NULL &&
          strstr(out, "boot chain") != NULL &&
          strstr(out, "host attacker") != NULL,
          "verify carries the full software-emulator disclaimer");
    CHECK(file_mode(g_store, &m) != 0,
          "verify alone does not create the state dir");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "no keys in") != NULL,
          "list on an absent store reports no keys");
    CHECK(file_mode(g_store, &m) != 0,
          "list does not create the state dir");
}

static void
section_add(void)
{
    char out[8192];
    char idx[8192];
    mode_t m;
    int rc;

    printf("[key add]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "sig1",
             (char *)NULL);
    CHECK(rc == 0, "key add exits 0");
    CHECK(strstr(out, "added key 'sig1'") != NULL,
          "add reports the created key");
    CHECK(strstr(out, "key id ") != NULL,
          "add prints a key-id fingerprint");
    CHECK(strstr(out, "software store") != NULL,
          "add states the store is software-only");

    CHECK(file_mode(g_store, &m) == 0 && m == 0700,
          "state dir is created with mode 0700");
    CHECK(file_mode(p2(g_store, "keys"), &m) == 0 && m == 0700,
          "keys dir is created with mode 0700");
    CHECK(file_mode(p2(g_store, "index"), &m) == 0 && m == 0600,
          "index file is mode 0600");
    CHECK(file_mode(p3(g_store, "keys", "sig1.priv.pem"), &m) == 0 &&
          m == 0600, "private key file is mode 0600");
    CHECK(file_mode(p3(g_store, "keys", "sig1.pub.pem"), &m) == 0 &&
          m == 0644, "public key file is mode 0644");
    CHECK(file_size(p3(g_store, "keys", "sig1.priv.pem")) > 0 &&
          file_size(p3(g_store, "keys", "sig1.pub.pem")) > 0,
          "key files are non-empty");

    CHECK(read_text(p2(g_store, "index"), idx, sizeof(idx)) == 0 &&
          strncmp(idx, "sig1|", 5) == 0,
          "index records the key name first");
    {
        const char *kid = idx + 5;
        int i;
        int ok = 1;
        int bars = 0;

        for (i = 0; i < 16; i++)
        {
            char c = kid[i];

            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            {
                ok = 0;
            }
        }
        CHECK(ok && kid[16] == '|',
              "key id in index is exactly 16 hex chars");
        for (i = 0; idx[i] != '\0' && idx[i] != '\n'; i++)
        {
            if (idx[i] == '|')
            {
                bars++;
            }
        }
        CHECK(bars == 2, "index record has exactly three fields");
    }
}

static void
section_list(void)
{
    char out[8192];
    int rc;

    printf("[key list]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") != NULL,
          "list shows the key");
    CHECK(strstr(out, "KEY-ID") != NULL && strstr(out, "CREATED") != NULL,
          "list has fingerprint and timestamp columns");
}

static void
section_verify_healthy(void)
{
    char out[8192];
    int rc;

    printf("[verify: healthy]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "verify OK") != NULL,
          "verify reports a healthy store");
    CHECK(strstr(out, "1 key(s)") != NULL,
          "verify counts the stored key");
    CHECK(strstr(out, "mode 0700") != NULL,
          "verify reports the state dir mode");
    CHECK(strstr(out, "not a hardware TPM") != NULL,
          "verify carries the NOT-hardware disclaimer");
}

static void
section_duplicates_and_validation(void)
{
    char out[8192];
    char idx_before[8192];
    char idx_after[8192];
    char name65[80];
    int rc;
    int before_files;

    printf("[duplicates and name validation]\n");
    before_files = count_files(p2(g_store, "keys"));
    CHECK(read_text(p2(g_store, "index"), idx_before,
                    sizeof(idx_before)) == 0,
          "index snapshotted before rejected adds");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "sig1",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "already exists") != NULL,
          "duplicate key name is rejected");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "duplicate rejection writes no files");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "bad name!",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "may only contain") != NULL,
          "name with illegal characters is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "../evil",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "must not start") != NULL,
          "leading-dot path name is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "a/b",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "may only contain") != NULL,
          "embedded-slash path name is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", ".hidden",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "must not start") != NULL,
          "hidden-file name is rejected");

    memset(name65, 'a', 65);
    name65[65] = '\0';
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", name65,
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "longer than 64") != NULL,
          "over-length name is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "add with a missing name prints usage");

    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "no stray files after rejected adds");
    CHECK(read_text(p2(g_store, "index"), idx_after,
                    sizeof(idx_after)) == 0 &&
          strcmp(idx_before, idx_after) == 0,
          "index unchanged after rejected adds");
}

static void
section_permissions(void)
{
    char out[8192];
    int rc;

    printf("[permissions]\n");
    CHECK(chmod(g_store, 0755) == 0, "state dir widened to 0755");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "state directory permissions") != NULL,
          "verify flags a world-accessible state dir");
    CHECK(chmod(g_store, 0700) == 0, "state dir restored to 0700");

    CHECK(chmod(p2(g_store, "keys"), 0755) == 0,
          "keys dir widened to 0755");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "key directory permissions") != NULL,
          "verify flags a world-accessible key dir");
    CHECK(chmod(p2(g_store, "keys"), 0700) == 0,
          "keys dir restored to 0700");

    CHECK(chmod(p3(g_store, "keys", "sig1.priv.pem"), 0644) == 0,
          "private key widened to 0644");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "readable by others") != NULL,
          "verify flags a world-readable private key");
    CHECK(chmod(p3(g_store, "keys", "sig1.priv.pem"), 0600) == 0,
          "private key restored to 0600");

    CHECK(chmod(p2(g_store, "index"), 0644) == 0,
          "index widened to 0644");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "state index permissions") != NULL,
          "verify flags a world-readable index");
    CHECK(chmod(p2(g_store, "index"), 0600) == 0,
          "index restored to 0600");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0, "store healthy after permission restore");
}

static void
section_no_secrets(void)
{
    char out[8192];
    int rc;

    printf("[no secrets in output]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "scan1",
             (char *)NULL);
    CHECK(rc == 0, "second key add runs for the secrets scan");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0, "list runs for the secrets scan");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0, "verify runs for the secrets scan");

    /* capture the material the final scan must never find */
    CHECK(pem_body(p3(g_store, "keys", "sig1.priv.pem"),
                   g_secret_priv1, sizeof(g_secret_priv1)) == 0 &&
          g_secret_priv1[0] != '\0',
          "first private key body captured for the final scan");
    CHECK(pem_body(p3(g_store, "keys", "scan1.priv.pem"),
                   g_secret_priv2, sizeof(g_secret_priv2)) == 0 &&
          g_secret_priv2[0] != '\0',
          "second private key body captured for the final scan");
    CHECK(pem_body(p3(g_store, "keys", "sig1.pub.pem"),
                   g_secret_pub, sizeof(g_secret_pub)) == 0 &&
          g_secret_pub[0] != '\0',
          "public key body captured for the final scan");
}

static void
section_persistence(void)
{
    char out[16384];
    int rc;

    printf("[persistence across processes]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") != NULL &&
          strstr(out, "scan1") != NULL,
          "a fresh process sees every key created earlier");
}

static void
section_corruption(void)
{
    char out[8192];
    char idx[8192];
    char backup[1200];
    int rc;
    int before_files;

    printf("[corruption: fail safe]\n");
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "index.bak"));
    CHECK(copy_file(p2(g_store, "index"), backup, 0600) == 0,
          "index backup copied");

    CHECK(write_text(p2(g_store, "index"), "garbage!!!\n") == 0,
          "index overwritten with garbage");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "FAILED") != NULL &&
          strstr(out, "corrupt") != NULL,
          "verify reports a corrupt index and exits non-zero");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "corrupt") != NULL &&
          strstr(out, "sig1") == NULL,
          "list refuses to show a partial inventory");

    before_files = count_files(p2(g_store, "keys"));
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "newsig",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "corrupt") != NULL,
          "add refuses to write into a corrupt store");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "no files are created while the store is corrupt");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove", "sig1",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "corrupt") != NULL,
          "remove refuses to touch a corrupt store");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "no files are deleted while the store is corrupt");

    CHECK(copy_file(backup, p2(g_store, "index"), 0600) == 0,
          "index restored");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") != NULL,
          "store is usable again after restoration");

    /* the same record listed twice is corruption too */
    CHECK(read_text(p2(g_store, "index"), idx, sizeof(idx)) == 0,
          "index read for the duplicate-record test");
    {
        char line[512];
        char two[1200];
        char *nl = strchr(idx, '\n');
        int wrote = 0;

        if (nl != NULL)
        {
            size_t ll = (size_t)(nl - idx);

            if (ll < sizeof(line))
            {
                memcpy(line, idx, ll);
                line[ll] = '\0';
                snprintf(two, sizeof(two), "%s\n%s\n", line, line);
                wrote = (write_text(p2(g_store, "index"), two) == 0);
            }
        }
        CHECK(wrote, "index written with the same record twice");
    }
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "twice") != NULL,
          "verify rejects a duplicated index record");
    CHECK(copy_file(backup, p2(g_store, "index"), 0600) == 0,
          "index restored after the duplicate test");

    /* a key listed by the index but missing on disk */
    CHECK(rename(p3(g_store, "keys", "sig1.priv.pem"),
                 p2(g_store, "sig1.priv.bak")) == 0,
          "private key moved away");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "missing") != NULL,
          "verify detects a missing key file");
    CHECK(rename(p2(g_store, "sig1.priv.bak"),
                 p3(g_store, "keys", "sig1.priv.pem")) == 0,
          "private key moved back");

    CHECK(rename(p3(g_store, "keys", "sig1.pub.pem"),
                 p2(g_store, "sig1.pub.bak")) == 0,
          "public key moved away");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "public key") != NULL,
          "verify detects a missing public key");
    CHECK(rename(p2(g_store, "sig1.pub.bak"),
                 p3(g_store, "keys", "sig1.pub.pem")) == 0,
          "public key moved back");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0, "store healthy again after restore");
}

static void
section_remove(void)
{
    char out[8192];
    char idx[8192];
    int rc;

    printf("[key remove]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove", "sig1",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "removed key 'sig1'") != NULL,
          "remove reports the deleted key");
    CHECK(file_size(p3(g_store, "keys", "sig1.priv.pem")) < 0 &&
          file_size(p3(g_store, "keys", "sig1.pub.pem")) < 0,
          "remove deletes both key files");
    CHECK(read_text(p2(g_store, "index"), idx, sizeof(idx)) == 0 &&
          strstr(idx, "sig1") == NULL,
          "index no longer lists the removed key");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") == NULL &&
          strstr(out, "scan1") != NULL,
          "list no longer shows the removed key");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove", "sig1",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not found") != NULL,
          "removing an unknown key is refused");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove",
             "bad name!", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "may only contain") != NULL,
          "removing with an invalid name is refused");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove", "scan1",
             (char *)NULL);
    CHECK(rc == 0, "second key removed");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "sig1",
             (char *)NULL);
    CHECK(rc == 0, "a removed name can be added again");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "1 key(s)") != NULL,
          "store healthy with the re-added key");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove", "sig1",
             (char *)NULL);
    CHECK(rc == 0, "re-added key removed");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "no keys in") != NULL,
          "store is empty again");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "0 key(s)") != NULL,
          "verify reports an empty healthy store");
}

static void
section_uncreatable_path(void)
{
    char out[8192];
    char file_path[700];
    int rc;

    printf("[uncreatable state path]\n");
    snprintf(file_path, sizeof(file_path), "%s/afile", g_tmpdir);
    {
        int fd = open(file_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

        CHECK(fd >= 0, "regular file created as a state-path obstacle");
        if (fd >= 0)
        {
            close(fd);
        }
    }
    setenv("NEB_VTPM_DIR", file_path, 1);
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "x1",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not a directory") != NULL,
          "add fails clearly when the state path is a file");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not a directory") != NULL,
          "verify reports the file-in-the-way store");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "index") != NULL,
          "list fails clearly on an unreadable state path");
    setenv("NEB_VTPM_DIR", g_store, 1);
}

static void
section_default_dir(void)
{
    char out[16384];
    int rc;

    printf("[default state directory]\n");
    unsetenv("NEB_VTPM_DIR");
    if (chdir(g_tmpdir2) != 0)
    {
        CHECK(0, "chdir to store B");
        return;
    }
    rc = run(NULL, out, sizeof(out), TPM_BIN, "help", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "./vm/tpm-state") != NULL,
          "help shows ./vm/tpm-state when the env is unset");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add", "d1",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "./vm/tpm-state") != NULL,
          "add uses ./vm/tpm-state when the env is unset");
    {
        mode_t dm = 0;

        CHECK(file_mode("./vm/tpm-state", &dm) == 0 && dm == 0700,
              "default state dir materialised inside store B");
    }
    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "verify OK") != NULL,
          "verify works against the default state dir");

    (void)chdir(g_tmpdir);
    setenv("NEB_VTPM_DIR", g_store, 1);
}

static void
section_cli_surface(void)
{
    char out[8192];
    int rc;

    printf("[CLI surface]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "no command prints usage and exits non-zero");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "frobnicate",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "unknown command") != NULL,
          "unknown command is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "add, list, remove") != NULL,
          "'key' without a subcommand is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "add",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "'key add' without a name prints usage");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "remove",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "'key remove' without a name prints usage");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "list", "extra",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "no arguments") != NULL,
          "'key list' with an extra argument is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "verify", "extra",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "no arguments") != NULL,
          "'verify' with an extra argument is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "key", "bogus", "x",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "unknown key command") != NULL,
          "unknown key subcommand is rejected");
}

int
main(void)
{
    printf("test_tpm: software virtual TPM suite\n");
    printf("NOTE: this suite exercises a SOFTWARE emulator; it makes\n"
           "      no hardware-TPM or host-attacker-protection claims.\n\n");

    snprintf(g_tmpdir, sizeof(g_tmpdir),
             "/tmp/opencode/neb-tpm-a-XXXXXX");
    snprintf(g_tmpdir2, sizeof(g_tmpdir2),
             "/tmp/opencode/neb-tpm-b-XXXXXX");
    if (mkdtemp(g_tmpdir) == NULL || mkdtemp(g_tmpdir2) == NULL)
    {
        perror("mkdtemp");
        return 1;
    }
    snprintf(g_store, sizeof(g_store), "%s/store", g_tmpdir);
    setenv("NEB_VTPM_DIR", g_store, 1);
    g_all[0] = '\0';

    section_help_and_wording();
    section_fresh_store();
    section_add();
    section_list();
    section_verify_healthy();
    section_duplicates_and_validation();
    section_permissions();
    section_no_secrets();
    section_persistence();
    section_corruption();
    section_remove();
    section_uncreatable_path();
    section_default_dir();
    section_cli_surface();

    printf("\n[final: no key material in any output]\n");
    CHECK(g_secret_priv1[0] != '\0' &&
          strstr(g_all, g_secret_priv1) == NULL,
          "the first private key body never appears in any output");
    CHECK(g_secret_priv2[0] != '\0' &&
          strstr(g_all, g_secret_priv2) == NULL,
          "the second private key body never appears in any output");
    CHECK(g_secret_pub[0] != '\0' &&
          strstr(g_all, g_secret_pub) == NULL,
          "the public key body never appears in any output");
    CHECK(strstr(g_all, "key id ") != NULL ||
          strstr(g_all, "KEY-ID") != NULL,
          "fingerprints are still shown (they are hashes)");

    printf("\n%d checks, %d passed, %d failed\n",
           g_pass + g_fail, g_pass, g_fail);

    /* best-effort cleanup of the temp stores */
    {
        char cmd[2400];

        snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s' >/dev/null 2>&1",
                 g_tmpdir, g_tmpdir2);
        if (system(cmd) != 0)
        {
            /* cleanup is best effort only */
        }
    }
    return (g_fail == 0) ? 0 : 1;
}
