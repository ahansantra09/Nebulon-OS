/*
 * test_tpm_virtual.c - master test suite for the software virtual
 * TPM (tpm/src/vtpm.c + tools/tpm.virtual).
 *
 * Runs entirely against temporary state directories under
 * /tmp/opencode (env NEB_VTPM_DIR points every child at an isolated
 * store); it never touches the repository's TPM/ directory and never
 * touches the boot chain.
 *
 * Build: make -C tpm test  ->  tests/test_tpm_virtual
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

#define TPM_BIN (TPM_BINDIR "/tpm.virtual")

static char g_tmpdir[512];          /* store A: NEB_VTPM_DIR        */
static char g_tmpdir2[512];         /* store B: default-dir test    */
static char g_store[600];
static char g_store2[600];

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
    memcpy(buf, tmp, len);
    buf[len] = '\0';
    return 0;
}

static void
hex_encode(const uint8_t *data, size_t len, char *out)
{
    size_t i;

    for (i = 0; i < len; i++)
    {
        snprintf(out + 2 * i, 3, "%02x", data[i]);
    }
    out[2 * len] = '\0';
}

static int
flip_byte(const char *path, long off, uint8_t val)
{
    int fd = open(path, O_WRONLY);

    if (fd < 0)
    {
        return -1;
    }
    if (pwrite(fd, &val, 1, (off_t)off) != 1)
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
test_status_fresh(void)
{
    char out[16384];
    mode_t m;
    int rc;

    printf("[status: fresh store]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 0, "status on uninitialised dir exits 0");
    CHECK(strstr(out, "SOFTWARE emulator") != NULL,
          "status labels itself a software emulator");
    CHECK(strstr(out, "not a hardware TPM") != NULL,
          "status says NOT a hardware TPM");
    CHECK(strstr(out, "boot chain") != NULL,
          "status states it does not modify the boot chain");
    CHECK(strstr(out, "host attacker") != NULL,
          "status disclaims host-attacker protection");
    CHECK(strstr(out, "not initialised") != NULL,
          "status reports the store as not initialised");
    CHECK(file_mode(g_store, &m) != 0,
          "status alone does not create the state dir");
}

static void
test_add_signing(void)
{
    char out[8192];
    char idx[8192];
    mode_t m;
    int rc;

    printf("[add: signing key]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "sig1",
             "signing", (char *)NULL);
    CHECK(rc == 0, "add signing key exits 0");
    CHECK(strstr(out, "added signing key 'sig1'") != NULL,
          "add reports the created signing key");
    CHECK(strstr(out, "key id ") != NULL,
          "add prints a key-id fingerprint");

    CHECK(file_mode(g_store, &m) == 0 && m == 0700,
          "state dir is created with mode 0700");
    CHECK(file_mode(p2(g_store, "keys"), &m) == 0 && m == 0700,
          "keys dir is created with mode 0700");
    CHECK(file_mode(p2(g_store, "index"), &m) == 0 && m == 0600,
          "index file is mode 0600");
    CHECK(file_mode(p3(g_store, "keys", "sig1.priv.pem"), &m) == 0 &&
          m == 0600, "signing private key file is mode 0600");
    CHECK(file_mode(p3(g_store, "keys", "sig1.pub.pem"), &m) == 0,
          "signing public key file exists");
    CHECK(file_size(p3(g_store, "keys", "sig1.priv.pem")) > 0,
          "signing private key file is non-empty");

    CHECK(read_text(p2(g_store, "index"), idx, sizeof(idx)) == 0 &&
          strncmp(idx, "sig1|signing|", 13) == 0,
          "index records the signing key with its type");
    {
        /* the key_id field must be exactly 16 hex chars */
        const char *kid = idx + 13;
        int i;
        int ok = 1;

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
    }
}

static void
test_list_and_status_count(void)
{
    char out[16384];
    int rc;

    printf("[list/status after first key]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", "key",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") != NULL &&
          strstr(out, "signing") != NULL,
          "list key shows the signing key with its type");
    CHECK(strstr(out, "WRAPPED-BY") != NULL,
          "list key has a wrapped-by column");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "1 total (1 signing") != NULL,
          "status counts 1 signing key");
    CHECK(strstr(out, "healthy") != NULL,
          "status reports the store as healthy");
}

static void
test_duplicates_and_validation(void)
{
    char out[8192];
    char idx[8192];
    char name65[80];
    int rc;
    int before_files;

    printf("[duplicates and name validation]\n");
    before_files = count_files(p2(g_store, "keys"));

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "sig1",
             "storage", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "already exists") != NULL,
          "duplicate key name is rejected");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "duplicate rejection writes no files");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key",
             "bad name!", "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "may only contain") != NULL,
          "name with illegal characters is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "../evil",
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "must not start") != NULL,
          "leading-dot path name is rejected");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "a/b",
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "may only contain") != NULL,
          "embedded-slash path name is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", ".hidden",
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "must not start") != NULL,
          "hidden-file name is rejected");

    memset(name65, 'a', 65);
    name65[65] = '\0';
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", name65,
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "longer than 64") != NULL,
          "over-length name is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "k1",
             "Signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "must be signing") != NULL,
          "unknown key type (wrong case) is rejected");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "onlyname",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "add with missing args prints usage");

    CHECK(read_text(p2(g_store, "index"), idx, sizeof(idx)) == 0 &&
          strncmp(idx, "sig1|signing|", 13) == 0 && idx[13] != '\n',
          "index is unchanged after rejected adds");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "no stray files after rejected adds");
}

static void
test_wrapping(void)
{
    char out[8192];
    uint8_t blob[VTPM_WRAP_SIZE];
    size_t blen = 0;
    mode_t m;
    int rc;

    printf("[wrapping: KWK + wrapped storage]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "kwk1",
             "wrapping", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "added wrapping key 'kwk1'") != NULL,
          "add wrapping key exits 0");
    CHECK(file_mode(p3(g_store, "keys", "kwk1.key"), &m) == 0 &&
          m == 0600, "wrapping key material file is mode 0600");
    CHECK(file_size(p3(g_store, "keys", "kwk1.key")) == 32,
          "wrapping key material is exactly 32 bytes");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "kwk2",
             "wrapping", (char *)NULL);
    CHECK(rc == 0, "second wrapping key exits 0");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "vol1",
             "storage", "--wrap", "kwk1", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "wrapped under wrapping key 'kwk1'")
          != NULL, "storage key wraps under the named KWK");
    CHECK(file_mode(p3(g_store, "keys", "vol1.wrap"), &m) == 0 &&
          m == 0600, "wrap blob file is mode 0600");
    CHECK(file_size(p3(g_store, "keys", "vol1.wrap")) ==
          (long)VTPM_WRAP_SIZE, "wrap blob has the exact format size");
    CHECK(read_all(p3(g_store, "keys", "vol1.wrap"), blob,
                   sizeof(blob), &blen) == 0 && blen == sizeof(blob) &&
          memcmp(blob, VTPM_WRAP_MAGIC, 4) == 0,
          "wrap blob carries the VTWP magic");
    CHECK(file_size(p3(g_store, "keys", "vol1.key")) < 0,
          "wrapped storage key stores no raw .key file");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "raw1",
             "storage", (char *)NULL);
    CHECK(rc == 0 && file_size(p3(g_store, "keys", "raw1.key")) == 32,
          "unwrapped storage key stores 32 raw bytes");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", "key",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "vol1") != NULL &&
          strstr(out, "kwk1") != NULL,
          "list shows vol1 wrapped by kwk1");
    CHECK(strstr(out, "raw1") != NULL,
          "list shows the unwrapped storage key");
}

static void
test_unwrap(void)
{
    char out[8192];
    char backup[1200];
    int rc;

    printf("[unwrap verification]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "verified") != NULL,
          "unwrap round-trip verifies under the right KWK");
    CHECK(strstr(out, "not printed") != NULL,
          "unwrap states that material was not printed");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk2", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "wrapped under") != NULL,
          "unwrap under a different KWK name is refused");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "sig1",
             "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not a wrapped storage key") != NULL,
          "unwrap refuses non-storage targets");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "nokey",
             "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not found") != NULL,
          "unwrap refuses unknown targets");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "nokwk", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not found") != NULL,
          "unwrap refuses unknown wrapping keys");

    /* corrupt the GCM tag inside the blob -> authenticated failure */
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "vol1.bak"));
    CHECK(copy_file(p3(g_store, "keys", "vol1.wrap"), backup, 0600) == 0,
          "wrap blob backup copied");
    CHECK(flip_byte(p3(g_store, "keys", "vol1.wrap"), 20, 0x5a) == 0,
          "wrap blob tag byte flipped");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "tag mismatch") != NULL,
          "corrupted blob fails the GCM tag check");
    CHECK(copy_file(backup, p3(g_store, "keys", "vol1.wrap"), 0600) == 0,
          "wrap blob restored");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 0, "restored blob verifies again");

    /* truncated blob -> clear length error */
    CHECK(flip_byte(p3(g_store, "keys", "vol1.wrap"), 5, 0x00) == 0 &&
          truncate(p3(g_store, "keys", "vol1.wrap"), 10) == 0,
          "wrap blob truncated to 10 bytes");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "truncated") != NULL,
          "truncated blob reports a clear error");
    CHECK(copy_file(backup, p3(g_store, "keys", "vol1.wrap"), 0600) == 0,
          "wrap blob restored after truncation test");

    /* corrupt the wrapping key material -> tag mismatch */
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "kwk1.bak"));
    CHECK(copy_file(p3(g_store, "keys", "kwk1.key"), backup, 0600) == 0,
          "KWK material backup copied");
    CHECK(flip_byte(p3(g_store, "keys", "kwk1.key"), 0, 0xff) == 0,
          "KWK material byte flipped");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "tag mismatch") != NULL,
          "corrupted KWK material fails the tag check");
    CHECK(copy_file(backup, p3(g_store, "keys", "kwk1.key"), 0600) == 0,
          "KWK material restored");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             "kwk1", (char *)NULL);
    CHECK(rc == 0, "restored KWK verifies again");
}

static void
test_wrap_argument_errors(void)
{
    char out[8192];
    int rc;

    printf("[--wrap argument validation]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "s2",
             "storage", "--wrap", "vol1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not a wrapping key") != NULL,
          "--wrap must name a wrapping-type key");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "s3",
             "storage", "--wrap", "nokey", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not found") != NULL,
          "--wrap with an unknown KWK is refused");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "s4",
             "signing", "--wrap", "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "only valid for storage") != NULL,
          "--wrap on a signing key is refused");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "s5",
             "storage", "--wrap", (char *)NULL);
    CHECK(rc == 1, "--wrap without a value is refused");
}

static void
test_no_secrets_in_output(void)
{
    char all[65536];
    char chunk[8192];
    uint8_t kwk[64];
    uint8_t pem[4096];
    uint8_t wrapb[VTPM_WRAP_SIZE];
    size_t kwk_len = 0;
    size_t pem_len = 0;
    size_t wrap_len = 0;
    char kwk_hex[131];
    char wrap_hex[2 * VTPM_WRAP_SIZE + 1];
    char *pem_line2;
    int rc;

    printf("[no secrets in output]\n");
    all[0] = '\0';
    rc = run(NULL, chunk, sizeof(chunk), TPM_BIN, "status",
             (char *)NULL);
    strncat(all, chunk, sizeof(all) - strlen(all) - 1);
    CHECK(rc == 0, "status runs for the secrets scan");
    rc = run(NULL, chunk, sizeof(chunk), TPM_BIN, "list", "key",
             (char *)NULL);
    strncat(all, chunk, sizeof(all) - strlen(all) - 1);
    rc = run(NULL, chunk, sizeof(chunk), TPM_BIN, "unwrap", "key",
             "vol1", "kwk1", (char *)NULL);
    strncat(all, chunk, sizeof(all) - strlen(all) - 1);
    rc = run(NULL, chunk, sizeof(chunk), TPM_BIN, "add", "key",
             "scan1", "storage", (char *)NULL);
    strncat(all, chunk, sizeof(all) - strlen(all) - 1);
    CHECK(rc == 0, "add (storage) runs for the secrets scan");

    CHECK(read_all(p3(g_store, "keys", "kwk1.key"), kwk, sizeof(kwk),
                   &kwk_len) == 0 && kwk_len == 32,
          "KWK material readable for the scan");
    hex_encode(kwk, 32, kwk_hex);
    CHECK(strstr(all, kwk_hex) == NULL,
          "raw KWK material hex never appears in any output");

    CHECK(read_all(p3(g_store, "keys", "scan1.key"), kwk,
                   sizeof(kwk), &kwk_len) == 0 && kwk_len == 32,
          "fresh storage material readable for the scan");
    hex_encode(kwk, 32, kwk_hex);
    CHECK(strstr(all, kwk_hex) == NULL,
          "raw storage-key hex never appears in any output");

    CHECK(read_all(p3(g_store, "keys", "vol1.wrap"), wrapb,
                   sizeof(wrapb), &wrap_len) == 0 &&
          wrap_len == sizeof(wrapb),
          "wrap blob readable for the scan");
    hex_encode(wrapb, sizeof(wrapb), wrap_hex);
    CHECK(strstr(all, wrap_hex) == NULL,
          "wrap blob bytes never appear in any output");

    CHECK(read_all(p3(g_store, "keys", "sig1.priv.pem"), pem,
                   sizeof(pem) - 1, &pem_len) == 0 && pem_len > 64,
          "signing private PEM readable for the scan");
    pem[pem_len] = '\0';
    /* second line of the PEM is base64 key material */
    pem_line2 = (char *)pem + strcspn((char *)pem, "\n") + 1;
    *strchr(pem_line2, '\n') = '\0';
    CHECK(strstr(all, pem_line2) == NULL,
          "signing private PEM body never appears in any output");

    /* key-id fingerprints are fine (they are hashes, not material) */
    CHECK(strstr(all, "key id ") != NULL || strstr(all, "KEY-ID")
          != NULL, "fingerprints are still shown (they are hashes)");
}

static void
test_corruption_failsafe(void)
{
    char out[8192];
    char backup[1200];
    int rc;
    int before_files;

    printf("[corruption: fail safe]\n");
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "index.bak"));
    CHECK(copy_file(p2(g_store, "index"), backup, 0600) == 0,
          "index backup copied");

    {
        int fd = open(p2(g_store, "index"), O_WRONLY | O_TRUNC);

        CHECK(fd >= 0 &&
              write(fd, "garbage!!!\n", 11) == 11,
              "index overwritten with garbage");
        if (fd >= 0)
        {
            close(fd);
        }
    }

    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "UNHEALTHY") != NULL &&
          strstr(out, "corrupt") != NULL,
          "status reports a corrupt store and exits non-zero");

    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", "key",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "corrupt") != NULL &&
          strstr(out, "sig1") == NULL,
          "list refuses to show a partial inventory");

    before_files = count_files(p2(g_store, "keys"));
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "newsig",
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "corrupt") != NULL,
          "add refuses to write into a corrupt store");
    CHECK(count_files(p2(g_store, "keys")) == before_files,
          "no files are created while the store is corrupt");

    CHECK(copy_file(backup, p2(g_store, "index"), 0600) == 0,
          "index restored");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", "key",
             (char *)NULL);
    CHECK(rc == 0 && strstr(out, "sig1") != NULL,
          "store is usable again after restoration");

    /* missing key file for a listed key */
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "sig1.bak"));
    CHECK(rename(p3(g_store, "keys", "sig1.priv.pem"), backup) == 0,
          "signing private key moved away");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "missing") != NULL,
          "status detects a missing key file");
    CHECK(rename(backup, p3(g_store, "keys", "sig1.priv.pem")) == 0,
          "signing private key moved back");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 0, "status healthy again after restore");
}

static void
test_permissions_reporting(void)
{
    char out[8192];
    int rc;

    printf("[permissions reporting]\n");
    CHECK(chmod(g_store, 0755) == 0, "state dir widened to 0755");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "too open") != NULL,
          "status flags a world-accessible state dir");
    CHECK(chmod(g_store, 0700) == 0, "state dir restored to 0700");

    CHECK(chmod(p3(g_store, "keys", "kwk1.key"), 0644) == 0,
          "KWK file widened to 0644");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "others") != NULL,
          "status flags a world-readable key file");
    CHECK(chmod(p3(g_store, "keys", "kwk1.key"), 0600) == 0,
          "KWK file restored to 0600");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 0, "status healthy after permission restore");
}

static void
test_uncreatable_state_path(void)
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
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "x1",
             "signing", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "not a directory") != NULL,
          "add fails clearly when the state path is a file");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "UNHEALTHY") != NULL,
          "status reports the file-in-the-way store as unhealthy");
    setenv("NEB_VTPM_DIR", g_store, 1);
}

static void
test_wrap_missing_kwk_file(void)
{
    char out[8192];
    char backup[1200];
    int rc;

    printf("[missing KWK material at wrap time]\n");
    snprintf(backup, sizeof(backup), "%s", p2(g_store, "kwk1.bak2"));
    CHECK(rename(p3(g_store, "keys", "kwk1.key"), backup) == 0,
          "KWK material moved away");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "s6",
             "storage", "--wrap", "kwk1", (char *)NULL);
    CHECK(rc == 1 && strstr(out, "cannot read wrapping key material")
          != NULL, "wrap fails clearly when the KWK file is missing");
    CHECK(file_size(p3(g_store, "keys", "s6.wrap")) < 0 &&
          file_size(p3(g_store, "keys", "s6.key")) < 0,
          "no half-written files after a failed wrap");
    CHECK(rename(backup, p3(g_store, "keys", "kwk1.key")) == 0,
          "KWK material moved back");
}

static void
test_persistence_and_default_dir(void)
{
    char out[16384];
    int rc;
    int lines = 0;
    const char *s;

    printf("[persistence and default directory]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", "key",
             (char *)NULL);
    for (s = out; *s != '\0'; s++)
    {
        if (*s == '\n')
        {
            lines++;
        }
    }
    CHECK(rc == 0 && lines >= 7,
          "a fresh process sees every key created earlier "
          "(state persists)");

    /* default dir: unset the env var and run from store B */
    unsetenv("NEB_VTPM_DIR");
    if (chdir(g_tmpdir2) != 0)
    {
        CHECK(0, "chdir to store B");
        return;
    }
    rc = run(NULL, out, sizeof(out), TPM_BIN, "status", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "./TPM/virtual") != NULL,
          "default state dir is ./TPM/virtual when the env is unset");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "key", "d1",
             "signing", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "./TPM/virtual") != NULL,
          "add works in the default state dir");
    {
        mode_t dm = 0;

        CHECK(file_mode("./TPM/virtual", &dm) == 0 && dm == 0700,
              "default state dir materialised inside store B");
    }
    (void)chdir(g_tmpdir);
    setenv("NEB_VTPM_DIR", g_store, 1);
}

static void
test_cli_surface(void)
{
    char out[8192];
    int rc;

    printf("[CLI surface]\n");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "help", (char *)NULL);
    CHECK(rc == 0 && strstr(out, "Usage:") != NULL,
          "help exits 0 with usage");
    CHECK(strstr(out, "SOFTWARE emulator") != NULL,
          "help carries the software-emulator disclaimer");
    rc = run(NULL, out, sizeof(out), TPM_BIN, (char *)NULL);
    CHECK(rc == 1 && strstr(out, "Usage:") != NULL,
          "no command prints usage and exits non-zero");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "frobnicate",
             (char *)NULL);
    CHECK(rc == 1 && strstr(out, "unknown command") != NULL,
          "unknown command is rejected");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "add", "noun",
             (char *)NULL);
    CHECK(rc == 1, "'add' without 'key' is rejected");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "list", (char *)NULL);
    CHECK(rc == 1, "'list' without 'key' is rejected");
    rc = run(NULL, out, sizeof(out), TPM_BIN, "unwrap", "key", "vol1",
             (char *)NULL);
    CHECK(rc == 1, "'unwrap' with missing args is rejected");
}

int
main(void)
{
    printf("test_tpm_virtual: software virtual TPM suite\n");
    printf("NOTE: this suite exercises a SOFTWARE emulator; it makes\n"
           "      no hardware-TPM or host-attacker-protection claims.\n\n");

    snprintf(g_tmpdir, sizeof(g_tmpdir), "/tmp/opencode/tvtpm-a-XXXXXX");
    snprintf(g_tmpdir2, sizeof(g_tmpdir2), "/tmp/opencode/tvtpm-b-XXXXXX");
    if (mkdtemp(g_tmpdir) == NULL || mkdtemp(g_tmpdir2) == NULL)
    {
        perror("mkdtemp");
        return 1;
    }
    snprintf(g_store, sizeof(g_store), "%s/TPM", g_tmpdir);
    snprintf(g_store2, sizeof(g_store2), "%s/TPM", g_tmpdir2);
    setenv("NEB_VTPM_DIR", g_store, 1);

    test_status_fresh();
    test_add_signing();
    test_list_and_status_count();
    test_duplicates_and_validation();
    test_wrapping();
    test_unwrap();
    test_wrap_argument_errors();
    test_no_secrets_in_output();
    test_corruption_failsafe();
    test_permissions_reporting();
    test_uncreatable_state_path();
    test_wrap_missing_kwk_file();
    test_persistence_and_default_dir();
    test_cli_surface();

    printf("\n%d checks, %d passed, %d failed\n",
           g_pass + g_fail, g_pass, g_fail);

    /* best-effort cleanup of the temp stores */
    {
        char cmd[1200];

        snprintf(cmd, sizeof(cmd),
                 "rm -rf '%s' '%s' >/dev/null 2>&1",
                 g_tmpdir, g_tmpdir2);
        if (system(cmd) != 0)
        {
            /* cleanup is best effort only */
        }
    }
    return (g_fail == 0) ? 0 : 1;
}
