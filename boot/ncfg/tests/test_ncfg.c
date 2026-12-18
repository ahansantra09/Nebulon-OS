/*
 * ============================================================
 * Nebulon Configuration (NCFG)
 *
 * File:
 * boot/ncfg/tests/test_ncfg.c
 *
 * Purpose:
 * The single master NCFG test suite. One compiled C binary, built
 * by `make -C boot/ncfg test`, covering the whole NCFG surface:
 *
 *   Part A - library, in-process:
 *     - format constants pinned to boot/ncfg/spec.md (header 64,
 *       section 16, key 16, security 256; magic "NCFG"; version
 *       1.1; header field offsets; 64-section limit) and the
 *       signing-block constants (NEB_SIG_BLOCK 160)
 *     - CRC-32 IEEE known-answer ("123456789" -> 0xCBF43926)
 *     - lifecycle: create/close, sections, set/get/update/remove
 *     - INI roundtrip and binary roundtrip
 *     - freestanding loader API + checksum verification
 *     - value type detection
 *     - key flags: NCFG_KEY_MUTABLE keys round-trip through
 *       write -> open, their strings land in the mutable region
 *       [mutable_offset..security_offset), immutable strings stay
 *       before the cut, files without mutable keys get
 *       mutable_offset == 0
 *     - signing: the repo .ncfg key equals the embedded
 *       NCFG_TRUSTED_PUBKEY anchor (and is distinct from the .nbm
 *       and .nbt anchors); a signature over the signed region is
 *       accepted by neb_verify_ncfg; unsigned / tampered /
 *       foreign-key files are rejected with the exact documented
 *       results; the .nbm verifier refuses an .ncfg-signed file
 *     - the loader contract: patching a MUTABLE value (Boot.fail)
 *       and refreshing the CRC keeps the signature alive while the
 *       CRC over the patched region fails first; patching a signed
 *       byte can never be hidden by a recomputed CRC
 *
 *   Part B - the real tool binaries as child processes:
 *     - mkncfg: build from .ini, --mutable marks, bad --mutable,
 *       usage/option errors, --info
 *     - ncfg-sign: sign, idempotent re-sign, refuse-after-tamper,
 *       wrong extension / wrong key type gates, sign with a
 *       foreign (.nbm) key, -keygen
 *     - ncfg-verify: signed pass, unsigned/tampered/foreign-key
 *       fail, explicit-key pass, wrong-extension / wrong-magic 2s
 *     - ncfg-edit: edit cycle on a signed file (save drops the
 *       trailer with a warning, ncfg-sign restores it)
 *     - ncfg-view: signature status, --crc, --json, --raw flags
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 * ============================================================
 */

/* POSIX.1-2008 + BSD: mkdtemp, fork/exec, dirent under -std=c17 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stddef.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <dirent.h>

#include "ncfg.h"
#include "ncfg_loader.h"

#include "neb_verify.h"
#include "neb_sign.h"
#include "pemkey.h"

#ifndef NCFG_BINDIR
#define NCFG_BINDIR "boot/ncfg/build/bin"
#endif

#ifndef NCFG_SECKEYDIR
#define NCFG_SECKEYDIR "security/key-management/security/ncfg/keys"
#endif

#define NCFG_SIG_BLOCK   NEB_SIG_BLOCK_SIZE   /* 160 */


/* ============================================================
 * Harness (quiet: failures only, with totals)
 * ============================================================ */

static int g_checks = 0;
static int g_failures = 0;

static void
check(int cond, const char *msg)
{
    g_checks++;
    if(!cond)
    {
        g_failures++;
        printf("FAIL: %s\n", msg);
    }
}

static void
check_eq(unsigned long long got, unsigned long long want, const char *msg)
{
    g_checks++;
    if(got != want)
    {
        g_failures++;
        printf("FAIL: %s (got %llu, want %llu)\n", msg, got, want);
    }
}

static void
check_str(const char *got, const char *want, const char *msg)
{
    g_checks++;
    if(got == NULL || want == NULL || strcmp(got, want) != 0)
    {
        g_failures++;
        printf("FAIL: %s (got \"%s\", want \"%s\")\n",
               msg, got ? got : "(null)", want ? want : "(null)");
    }
}


/* ============================================================
 * Temp workspace and child-process tool runner
 * ============================================================ */

static char g_tmp[128];
static char g_out[160];      /* captured tool stdout+stderr         */

static void
tmp_setup(void)
{
    snprintf(g_tmp, sizeof(g_tmp), "/tmp/ncfgtestXXXXXX");
    if(mkdtemp(g_tmp) == NULL)
    {
        printf("FATAL: mkdtemp failed\n");
        exit(2);
    }
    snprintf(g_out, sizeof(g_out), "%s/toolout.txt", g_tmp);
}

static void
tmp_cleanup(void)
{
    DIR *d = opendir(g_tmp);
    struct dirent *e;

    if(d != NULL)
    {
        while((e = readdir(d)) != NULL)
        {
            char path[512];

            if(strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            {
                continue;
            }
            snprintf(path, sizeof(path), "%s/%s", g_tmp, e->d_name);
            unlink(path);
        }
        closedir(d);
    }
    rmdir(g_tmp);
}

static char *
tmp_path(const char *name)
{
    static char buf[512];

    snprintf(buf, sizeof(buf), "%s/%s", g_tmp, name);
    return buf;
}

/* Run one tool (absolute path in argv[0]), capture stdout+stderr to
 * g_out, return the exit status (or 127 if exec failed). */
static int
run_tool(char *argv[])
{
    char *child_argv[128];
    const char *base = strrchr(argv[0], '/');
    const char *command = NULL;
    char path[512];
    pid_t pid;
    int status = 0;
    int i;

    base = base ? base + 1 : argv[0];
    if (strcmp(base, "mkncfg") == 0) command = "build";
    else if (strcmp(base, "ncfg-edit") == 0) command = "edit";
    else if (strcmp(base, "ncfg-view") == 0) command = "view";
    else if (strcmp(base, "ncfg-sign") == 0) command = "sign";
    else if (strcmp(base, "ncfg-verify") == 0) command = "verify";
    else return 127;

    snprintf(path, sizeof(path), "%s/ncfg", NCFG_BINDIR);
    child_argv[0] = path;
    child_argv[1] = (char *)command;
    for (i = 1; argv[i] != NULL && i < 125; ++i) {
        child_argv[i + 1] = argv[i];
    }
    child_argv[i + 1] = NULL;
    unlink(g_out);

    pid = fork();
    if (pid < 0) return 127;
    if (pid == 0) {
        int fd = open(g_out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        }
        execv(path, child_argv);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) return 127;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 127;
}

/* Last captured output of run_tool(). */
static const char *
tool_output(void)
{
    static char buf[8192];
    FILE *f = fopen(g_out, "rb");
    size_t n;

    buf[0] = '\0';
    if(f == NULL)
    {
        return buf;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

/* Exact-exit convenience wrappers. */
static int
run_expect(char *argv[], int want_status, const char *needle,
           const char *msg)
{
    int rc = run_tool(argv);
    int status_ok = (rc == want_status);
    int needle_ok = (needle == NULL ||
                     strstr(tool_output(), needle) != NULL);
    int i;

    g_checks++;

    if(status_ok && needle_ok)
    {
        return 1;
    }

    g_failures++;
    if(!status_ok)
    {
        printf("FAIL: %s (exit %d, want %d)\n", msg, rc, want_status);
    }
    else
    {
        printf("FAIL: %s (output lacks \"%s\")\n", msg, needle);
    }

    printf("      argv:");
    for(i = 0; argv[i] != NULL; i++)
    {
        printf(" [%s]", argv[i]);
    }
    printf("\n--- output ---\n%s--- end ---\n", tool_output());
    return 0;
}

static void
write_bytes(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");

    if(f == NULL)
    {
        printf("FATAL: cannot write %s\n", path);
        exit(2);
    }
    fwrite(data, 1, size, f);
    fclose(f);
}

static uint8_t *
read_bytes(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long len;
    uint8_t *buf;

    *size = 0;
    if(f == NULL)
    {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(len <= 0)
    {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)len);
    if(buf == NULL)
    {
        fclose(f);
        return NULL;
    }
    if(fread(buf, 1, (size_t)len, f) != (size_t)len)
    {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)len;
    return buf;
}


/* ============================================================
 * Shared fixtures
 * ============================================================ */

static const char *TEST_INI =
    "[Boot]\n"
    "fail = 0\n"
    "boot = normal\n"
    "\n"
    "[display]\n"
    "resolution = 1920x1080\n";

static uint8_t g_priv[32];
static uint8_t g_pub[32];

/* Load the repo .ncfg key pair into the fixture buffers. */
static int
load_ncfg_keys(void)
{
    char priv[512];
    char pub[512];

    snprintf(priv, sizeof(priv), "%s/signing.priv.pem", NCFG_SECKEYDIR);
    snprintf(pub, sizeof(pub), "%s/signing.pub.pem", NCFG_SECKEYDIR);

    return neb_pem_load_privkey(priv, g_priv) == 0 &&
           neb_pem_load_pubkey(pub, g_pub) == 0;
}

/* Path of another format's key, derived from NCFG_SECKEYDIR. */
static const char *
other_key_path(const char *fmt, const char *file)
{
    static char buf[512];
    const char *marker = "/security/";
    char *p;

    snprintf(buf, sizeof(buf), "%s/signing.%s", NCFG_SECKEYDIR, file);
    p = NULL;
    for(char *q = buf; (q = strstr(q, marker)) != NULL; ++q)
        p = q;
    if(p != NULL)
    {
        char rebuilt[512];

        snprintf(rebuilt, sizeof(rebuilt), "%.*s/security/%s/keys/signing.%s",
                 (int)(p - buf), buf, fmt, file);
        snprintf(buf, sizeof(buf), "%s", rebuilt);
    }
    return buf;
}

/* Build TEST_INI into a handle, optionally flagging Boot.fail
 * NCFG_KEY_MUTABLE exactly like `mkncfg --mutable Boot.fail`. */
static NCFG_HANDLE *
build_config(int mark_fail_mutable)
{
    NCFG_HANDLE *h = NULL;
    NCFG_ERROR_CODE rc;
    uint32_t s, e;

    rc = ncfg_from_ini(&h, TEST_INI, strlen(TEST_INI));
    if(rc != NCFG_SUCCESS)
    {
        printf("FATAL: ncfg_from_ini failed (%d)\n", (int)rc);
        exit(2);
    }

    if(mark_fail_mutable)
    {
        for(s = 0; s < h->table->section_count; s++)
        {
            for(e = 0; e < h->table->sections[s].entry_count; e++)
            {
                NCFG_ENTRY *en = &h->table->sections[s].entries[e];

                if(strcmp(h->table->sections[s].name, "Boot") == 0 &&
                   strcmp(en->key, "fail") == 0)
                {
                    en->flags |= NCFG_KEY_MUTABLE;
                }
            }
        }
    }

    return h;
}

/* Serialize a handle into a fresh 4096-byte buffer. */
static uint8_t *
serialize(NCFG_HANDLE *h, size_t *size)
{
    uint8_t *buf = calloc(1, 4096);
    size_t written = 0;
    NCFG_ERROR_CODE rc;

    if(buf == NULL)
    {
        printf("FATAL: out of memory\n");
        exit(2);
    }

    rc = ncfg_write(h, buf, 4096, &written);
    if(rc != NCFG_SUCCESS)
    {
        printf("FATAL: ncfg_write failed (%d)\n", (int)rc);
        exit(2);
    }

    *size = written;
    return buf;
}

/* Stamp SIGNED + refresh the CRC, then sign the signed region and
 * append the NEB_SIG_BLOCK - byte-for-byte what ncfg-sign does.
 * Returns the new total size, or 0 on signing failure. */
static size_t
sign_buffer(uint8_t *buf, size_t payload)
{
    uint32_t security_off = 0;
    uint32_t mutable_off = 0;
    uint32_t flags = 0;
    size_t region;
    NEB_SIG_BLOCK blk;

    memcpy(&security_off, buf + 0x24, 4);
    memcpy(&mutable_off, buf + 0x28, 4);
    region = (mutable_off != 0) ? (size_t)mutable_off : (size_t)security_off;

    memcpy(&flags, buf + 0x2C, 4);
    flags |= NCFG_FLAG_SIGNED;
    memcpy(buf + 0x2C, &flags, 4);

    {
        uint32_t crc = ncfg_compute_crc32(buf, security_off);

        memcpy(buf + security_off, &crc, 4);
    }

    memset(&blk, 0, sizeof(blk));
    if(neb_sign_data(buf, region, g_priv, 32, 1, 1, 0, 0, &blk) != 0)
    {
        return 0;
    }

    memcpy(buf + payload, &blk, NCFG_SIG_BLOCK);
    return payload + NCFG_SIG_BLOCK;
}


/* ============================================================
 * Part A: format constants (pinned to spec.md)
 * ============================================================ */

static void
test_format_constants(void)
{
    check_eq(sizeof(NCFG_HEADER), 64, "NCFG_HEADER is 64 bytes");
    check_eq(sizeof(NCFG_SECTION), 16, "NCFG_SECTION is 16 bytes");
    check_eq(sizeof(NCFG_KEY), 16, "NCFG_KEY is 16 bytes");
    check_eq(NCFG_SECURITY_SIZE, 256, "NCFG_SECURITY is 256 bytes");

    check_eq(NCFG_MAGIC, 0x4647434Eul, "magic is \"NCFG\"");
    check_eq(NCFG_VERSION_MAJOR, 1, "format version major 1");
    check_eq(NCFG_VERSION_MINOR, 1, "format version minor 1");

    check_eq(offsetof(NCFG_HEADER, string_offset), 0x1C,
             "string_offset sits at 0x1C");
    check_eq(offsetof(NCFG_HEADER, security_offset), 0x24,
             "security_offset sits at 0x24");
    check_eq(offsetof(NCFG_HEADER, mutable_offset), 0x28,
             "mutable_offset sits at 0x28");
    check_eq(offsetof(NCFG_HEADER, flags), 0x2C,
             "header flags sit at 0x2C");
    check_eq(offsetof(NCFG_KEY, flags), 0x0E,
             "NCFG_KEY.flags sits at 0x0E");

    check_eq(NCFG_MAX_SECTIONS, 64, "64-section limit");

    check_eq(NCFG_KEY_REQUIRED, 0x0001, "REQUIRED flag bit");
    check_eq(NCFG_KEY_MUTABLE, 0x0002, "MUTABLE flag bit");
    check_eq(NCFG_KEY_ENCRYPTED, 0x0004, "ENCRYPTED flag bit");

    check_eq(NCFG_SIG_BLOCK, 160, "NEB_SIG_BLOCK is 160 bytes");
    check_eq(NEB_SIG_COMMIT_MARKER, 0x4E454253ul, "commit marker \"NEBS\"");
}


/* ============================================================
 * Part A: CRC-32 IEEE known-answer
 * ============================================================ */

static void
test_crc32_known_answer(void)
{
    check_eq(ncfg_compute_crc32((const uint8_t *)"123456789", 9),
             0xCBF43926ul, "CRC32(\"123456789\") == 0xCBF43926");
    check_eq(ncfg_compute_crc32((const uint8_t *)"", 0),
             0x00000000ul, "CRC32(\"\") == 0");
}


/* ============================================================
 * Part A: lifecycle tests (ported from the original suite)
 * ============================================================ */

static void
test_create_close(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    result = ncfg_create(&handle);
    check(result == NCFG_SUCCESS, "ncfg_create returns success");
    check(handle != NULL, "handle is not NULL");
    check(handle->table != NULL, "table is not NULL");
    check(handle->table->header.magic == NCFG_MAGIC, "magic is correct");
    check(handle->table->section_count == 0, "section count is 0");

    result = ncfg_close(handle);
    check(result == NCFG_SUCCESS, "ncfg_close returns success");
}


static void
test_add_sections(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    result = ncfg_create(&handle);
    check(result == NCFG_SUCCESS, "create handle");

    result = ncfg_add_section(handle, "boot");
    check(result == NCFG_SUCCESS, "add section 'boot'");
    check(handle->table->section_count == 1, "section count is 1");

    result = ncfg_add_section(handle, "display");
    check(result == NCFG_SUCCESS, "add section 'display'");
    check(handle->table->section_count == 2, "section count is 2");

    result = ncfg_add_section(handle, "boot");
    check(result == NCFG_ERROR_ALREADY_EXISTS, "duplicate section rejected");

    ncfg_close(handle);
}


static void
test_set_get_values(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *value = NULL;

    result = ncfg_create(&handle);
    check(result == NCFG_SUCCESS, "create handle");

    result = ncfg_set_value(handle, "boot", "timeout", "5");
    check(result == NCFG_SUCCESS, "set boot/timeout=5");

    result = ncfg_set_value(handle, "boot", "debug", "true");
    check(result == NCFG_SUCCESS, "set boot/debug=true");

    result = ncfg_set_value(handle, "display", "resolution", "1920x1080");
    check(result == NCFG_SUCCESS, "set display/resolution");

    check(handle->table->key_count == 3, "total keys is 3");

    result = ncfg_get_value(handle, "boot", "timeout", &value);
    check(result == NCFG_SUCCESS, "get boot/timeout");
    check_str(value, "5", "boot/timeout == '5'");

    result = ncfg_get_value(handle, "boot", "debug", &value);
    check(result == NCFG_SUCCESS, "get boot/debug");
    check_str(value, "true", "boot/debug == 'true'");

    result = ncfg_get_value(handle, "display", "resolution", &value);
    check(result == NCFG_SUCCESS, "get display/resolution");
    check_str(value, "1920x1080", "resolution correct");

    result = ncfg_get_value(handle, "boot", "nonexistent", &value);
    check(result == NCFG_ERROR_NOT_FOUND, "nonexistent key returns not found");

    ncfg_close(handle);
}


static void
test_update_value(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *value = NULL;

    result = ncfg_create(&handle);
    check(result == NCFG_SUCCESS, "create handle");

    result = ncfg_set_value(handle, "config", "key", "old");
    check(result == NCFG_SUCCESS, "set initial value");

    ncfg_get_value(handle, "config", "key", &value);
    check_str(value, "old", "initial value is 'old'");

    result = ncfg_set_value(handle, "config", "key", "new");
    check(result == NCFG_SUCCESS, "update value");

    ncfg_get_value(handle, "config", "key", &value);
    check_str(value, "new", "updated value is 'new'");

    check(handle->table->key_count == 1, "key count still 1");

    ncfg_close(handle);
}


static void
test_remove_key(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;

    result = ncfg_create(&handle);
    check(result == NCFG_SUCCESS, "create handle");

    ncfg_set_value(handle, "sec", "key1", "val1");
    ncfg_set_value(handle, "sec", "key2", "val2");
    check(handle->table->key_count == 2, "key count is 2");

    result = ncfg_remove_key(handle, "sec", "key1");
    check(result == NCFG_SUCCESS, "remove key1");
    check(handle->table->key_count == 1, "key count is 1");

    result = ncfg_remove_key(handle, "sec", "key2");
    check(result == NCFG_SUCCESS, "remove key2");
    check(handle->table->key_count == 0, "key count is 0");

    ncfg_close(handle);
}


static void
test_ini_roundtrip(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[boot]\n"
        "timeout = 5\n"
        "debug = true\n"
        "\n"
        "[display]\n"
        "resolution = 1920x1080\n"
        "fullscreen = yes\n"
        "\n";

    char output[4096];
    size_t bytes_written = 0;
    const char *value = NULL;

    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    check(result == NCFG_SUCCESS, "parse INI");
    check(handle->table->section_count == 2, "2 sections");
    check(handle->table->key_count == 4, "4 keys");

    result = ncfg_get_value(handle, "boot", "timeout", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "5") == 0, "boot/timeout=5");

    result = ncfg_get_value(handle, "boot", "debug", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "true") == 0,
          "boot/debug=true");

    result = ncfg_get_value(handle, "display", "resolution", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "1920x1080") == 0,
          "resolution correct");

    result = ncfg_get_value(handle, "display", "fullscreen", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "yes") == 0,
          "fullscreen=yes");

    /* Export back to INI */
    result = ncfg_to_ini(handle, output, sizeof(output), &bytes_written);
    check(result == NCFG_SUCCESS, "export to INI");
    check(bytes_written > 0, "exported bytes > 0");
    check(strstr(output, "[display]") != NULL, "exported INI has [display]");
    check(strstr(output, "resolution = 1920x1080") != NULL,
          "exported INI has resolution line");

    ncfg_close(handle);
}


static void
test_binary_roundtrip(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_HANDLE *loaded = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[system]\n"
        "name = Nebulon OS\n"
        "version = 1.0\n";

    uint8_t buffer[4096];
    size_t bytes_written = 0;
    const char *value = NULL;
    uint32_t size = 0;

    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    check(result == NCFG_SUCCESS, "parse INI");

    size = ncfg_calculate_size(handle);
    check(size > 0, "calculated size > 0");

    result = ncfg_write(handle, buffer, sizeof(buffer), &bytes_written);
    check(result == NCFG_SUCCESS, "write binary");
    check(bytes_written == size, "written bytes match size");

    result = ncfg_open(&loaded, buffer, bytes_written);
    check(result == NCFG_SUCCESS, "open binary");
    check(loaded->table->header.magic == NCFG_MAGIC, "magic correct");

    result = ncfg_get_value(loaded, "system", "name", &value);
    check(result == NCFG_SUCCESS && value != NULL &&
          strcmp(value, "Nebulon OS") == 0, "name correct");

    result = ncfg_get_value(loaded, "system", "version", &value);
    check(result == NCFG_SUCCESS && value != NULL &&
          strcmp(value, "1.0") == 0, "version correct");

    ncfg_close(loaded);
    ncfg_close(handle);
}


static void
test_loader_api(void)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_LOADER_HANDLE loader;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    const char *ini_content =
        "[network]\n"
        "ip = 192.168.1.100\n"
        "port = 8080\n";

    uint8_t buffer[4096];
    size_t bytes_written = 0;
    const char *value = NULL;
    uint32_t section_index = 0;

    result = ncfg_from_ini(&handle, ini_content, strlen(ini_content));
    check(result == NCFG_SUCCESS, "parse INI");

    result = ncfg_write(handle, buffer, sizeof(buffer), &bytes_written);
    check(result == NCFG_SUCCESS, "write binary");

    result = ncfg_loader_open(&loader, buffer, (uint32_t)bytes_written);
    check(result == NCFG_SUCCESS, "loader open");

    result = ncfg_loader_find_section(&loader, "network", &section_index);
    check(result == NCFG_SUCCESS, "find section 'network'");

    result = ncfg_loader_get_key(&loader, "network", "ip", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "192.168.1.100") == 0,
          "ip correct");

    result = ncfg_loader_get_key(&loader, "network", "port", &value);
    check(result == NCFG_SUCCESS && strcmp(value, "8080") == 0,
          "port correct");

    result = ncfg_loader_verify_checksum(&loader);
    check(result == NCFG_SUCCESS, "checksum valid");

    ncfg_loader_close(&loader);
    ncfg_close(handle);
}


static void
test_value_types(void)
{
    uint16_t type = 0;

    ncfg_get_value_type("hello", &type);
    check(type == NCFG_VALUE_STRING, "string type");

    ncfg_get_value_type("42", &type);
    check(type == NCFG_VALUE_INTEGER, "integer type");

    ncfg_get_value_type("-5", &type);
    check(type == NCFG_VALUE_INTEGER, "negative integer type");

    ncfg_get_value_type("3.14", &type);
    check(type == NCFG_VALUE_FLOAT, "float type");

    ncfg_get_value_type("true", &type);
    check(type == NCFG_VALUE_BOOLEAN, "boolean type (true)");

    ncfg_get_value_type("0", &type);
    check(type == NCFG_VALUE_BOOLEAN, "boolean type (0)");

    ncfg_get_value_type("0xFF", &type);
    check(type == NCFG_VALUE_HEX, "hex type");

    ncfg_get_value_type("/boot/kernel", &type);
    check(type == NCFG_VALUE_PATH, "path type");

    ncfg_get_value_type("C:\\Windows", &type);
    check(type == NCFG_VALUE_PATH, "Windows path type");
}


/* ============================================================
 * Part A: key flags and the mutable region
 * ============================================================ */

/* Find Boot/fail in a serialized buffer through the loader and
 * return its absolute string offset (blob base + key offset). */
static uint32_t
loader_key_value_offset(NCFG_LOADER_HANDLE *lh, const char *section,
                        const char *key, uint16_t *out_len,
                        uint16_t *out_flags)
{
    uint32_t s, k;

    for(s = 0; s < lh->header->section_count; s++)
    {
        const NCFG_SECTION *sec = &lh->sections[s];
        const char *name = ncfg_loader_get_string(lh, sec->name_offset,
                                                  sec->name_length);

        if(name == NULL || strcmp(name, section) != 0)
        {
            continue;
        }

        for(k = 0; k < sec->key_count; k++)
        {
            const NCFG_KEY *key_ptr = &lh->keys[sec->key_start_index + k];
            const char *kname = ncfg_loader_get_string(lh,
                                                       key_ptr->key_offset,
                                                       key_ptr->key_length);

            if(kname != NULL && strcmp(kname, key) == 0)
            {
                if(out_len != NULL)
                {
                    *out_len = key_ptr->value_length;
                }
                if(out_flags != NULL)
                {
                    *out_flags = key_ptr->flags;
                }
                return lh->header->string_offset + key_ptr->value_offset;
            }
        }
    }
    return 0xFFFFFFFFul;
}

static void
test_mutable_region_layout(void)
{
    NCFG_HANDLE *h;
    NCFG_HANDLE *loaded = NULL;
    NCFG_LOADER_HANDLE lh;
    uint8_t *buf;
    size_t size = 0;
    uint32_t mutable_off, security_off, string_off;

    /* --- mutable marks: present, in range, round-tripped --- */
    h = build_config(1);
    buf = serialize(h, &size);

    memcpy(&string_off, buf + 0x1C, 4);
    memcpy(&security_off, buf + 0x24, 4);
    memcpy(&mutable_off, buf + 0x28, 4);

    check(mutable_off != 0, "mutable_offset set when a key is MUTABLE");
    check(mutable_off >= string_off, "cut is inside the string blob");
    check(security_off > mutable_off, "cut precedes the security block");
    check(security_off + NCFG_SECURITY_SIZE == size,
          "security block ends at EOF (no trailer yet)");
    check_eq(buf[0x2C] & NCFG_FLAG_SIGNED, 0,
             "fresh file is unsigned (SIGNED flag clear)");

    check(ncfg_open(&loaded, buf, size) == NCFG_SUCCESS,
          "signed-region file opens");
    {
        uint16_t flags = 0;
        uint32_t s, e;
        int found = 0;

        for(s = 0; s < loaded->table->section_count; s++)
        {
            for(e = 0; e < loaded->table->sections[s].entry_count; e++)
            {
                NCFG_ENTRY *en = &loaded->table->sections[s].entries[e];

                if(strcmp(loaded->table->sections[s].name, "Boot") == 0 &&
                   strcmp(en->key, "fail") == 0)
                {
                    flags = en->flags;
                    found = 1;
                }
            }
        }
        check(found, "Boot/fail found after roundtrip");
        check((flags & NCFG_KEY_MUTABLE) != 0,
              "MUTABLE flag survives write -> open");
    }
    ncfg_close(loaded);

    check(ncfg_loader_open(&lh, buf, (uint32_t)size) == NCFG_SUCCESS,
          "loader opens mutable-region file");
    {
        uint16_t fail_len = 0, fail_flags = 0, boot_len = 0, boot_flags = 0;
        uint32_t fail_off, boot_off;

        fail_off = loader_key_value_offset(&lh, "Boot", "fail",
                                           &fail_len, &fail_flags);
        boot_off = loader_key_value_offset(&lh, "Boot", "boot",
                                           &boot_len, &boot_flags);

        check(fail_off != 0xFFFFFFFFul, "Boot/fail located by loader");
        check(boot_off != 0xFFFFFFFFul, "Boot/boot located by loader");

        check(fail_off >= mutable_off,
              "MUTABLE value string sits at/after the cut");
        check(fail_off + fail_len <= security_off,
              "MUTABLE value string ends before the security block");
        check(boot_off < mutable_off,
              "immutable value string stays before the cut");

        check((fail_flags & NCFG_KEY_MUTABLE) != 0,
              "on-disk key flags carry MUTABLE");
        check_eq(boot_flags & NCFG_KEY_MUTABLE, 0,
                 "on-disk key flags leave immutable keys clear");

        check(ncfg_loader_verify_checksum(&lh) == NCFG_SUCCESS,
              "loader checksum valid");
        ncfg_loader_close(&lh);
    }
    free(buf);
    ncfg_close(h);

    /* --- no mutable keys: mutable_offset must be 0 --- */
    h = build_config(0);
    buf = serialize(h, &size);
    memcpy(&mutable_off, buf + 0x28, 4);
    check_eq(mutable_off, 0, "mutable_offset == 0 without MUTABLE keys");
    free(buf);
    ncfg_close(h);
}


/* ============================================================
 * Part A: signing and verification (the boot contract)
 * ============================================================ */

static void
test_anchor_invariants(void)
{
    const uint8_t *ncfg_anchor = neb_verify_ncfg_trusted_pubkey();
    const uint8_t *nbm_anchor = neb_verify_trusted_pubkey();
    const uint8_t *nbt_anchor = neb_verify_nbt_trusted_pubkey();

    check(ncfg_anchor != NULL, "ncfg anchor accessor exists");
    check(memcmp(ncfg_anchor, g_pub, 32) == 0,
          "repo signing.pub.pem == embedded NCFG_TRUSTED_PUBKEY");
    check(memcmp(ncfg_anchor, nbm_anchor, 32) != 0,
          "ncfg anchor differs from the nbm anchor");
    check(memcmp(ncfg_anchor, nbt_anchor, 32) != 0,
          "ncfg anchor differs from the nbt anchor");
    check(memcmp(nbm_anchor, nbt_anchor, 32) != 0,
          "nbm and nbt anchors differ from each other");
}


static void
test_sign_and_verify(void)
{
    NCFG_HANDLE *h;
    NCFG_LOADER_HANDLE lh;
    uint8_t *buf;
    size_t payload = 0;
    size_t signed_size;
    uint32_t mutable_off = 0;
    const char *value = NULL;

    h = build_config(1);
    buf = serialize(h, &payload);
    memcpy(&mutable_off, buf + 0x28, 4);
    check(mutable_off != 0, "fixture has a mutable region");

    /* Unsigned file is refused first */
    check(neb_verify_ncfg(buf, payload) == NEB_VERIFY_BAD_COMMIT,
          "unsigned file -> BAD_COMMIT");

    signed_size = sign_buffer(buf, payload);
    check_eq(signed_size, payload + NCFG_SIG_BLOCK,
             "signer appends a 160-byte trailer");

    /* The bootloader's own verifier accepts it */
    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_OK,
          "neb_verify_ncfg accepts the signed config");

    /* ncfg_open tolerates the trailer (file_size <= size) */
    {
        NCFG_HANDLE *loaded = NULL;

        check(ncfg_open(&loaded, buf, signed_size) == NCFG_SUCCESS,
              "ncfg_open accepts a file with a trailer");
        ncfg_close(loaded);
    }

    /* Full loader sequence: open -> checksum -> key lookup */
    check(ncfg_loader_open(&lh, buf, (uint32_t)signed_size) == NCFG_SUCCESS,
          "loader opens the signed file");
    check(ncfg_loader_verify_checksum(&lh) == NCFG_SUCCESS,
          "loader checksum passes on the signed file");
    check(ncfg_loader_get_key(&lh, "Boot", "fail", &value) == NCFG_SUCCESS &&
          strcmp(value, "0") == 0, "loader reads Boot/fail == 0");
    ncfg_loader_close(&lh);

    free(buf);
    ncfg_close(h);
}


static void
test_signature_rejections(void)
{
    NCFG_HANDLE *h;
    uint8_t *buf;
    uint8_t *foreign;
    size_t payload = 0;
    size_t signed_size;
    char priv_path[512];
    uint8_t nbm_priv[32];
    NEB_SIG_BLOCK blk;
    uint32_t security_off = 0;
    size_t region;

    /* --- too small to hold a trailer --- */
    {
        uint8_t tiny[200];

        memset(tiny, 0, sizeof(tiny));
        check(neb_verify_ncfg(tiny, sizeof(tiny)) == NEB_VERIFY_NOT_SIGNED,
              "tiny buffer -> NOT_SIGNED");
    }

    h = build_config(1);
    buf = serialize(h, &payload);

    /* --- tampering the signed region breaks the hash --- */
    signed_size = sign_buffer(buf, payload);
    check(signed_size != 0, "fixture signs for tamper tests");
    buf[40] ^= 0xFF;                       /* inside [0..mutable_offset) */
    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_TAMPERED,
          "tampered signed region -> TAMPERED");
    buf[40] ^= 0xFF;                       /* restore */
    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_OK,
          "untampered file verifies again");

    /* --- a foreign (.nbm) key produces BAD_SIGNATURE here --- */
    snprintf(priv_path, sizeof(priv_path), "%s",
             other_key_path("nbm", "priv.pem"));
    if(neb_pem_load_privkey(priv_path, nbm_priv) != 0)
    {
        check(0, "load .nbm private key for foreign-sign test");
        free(buf);
        ncfg_close(h);
        return;
    }

    foreign = malloc(payload + NCFG_SIG_BLOCK);
    check(foreign != NULL, "allocate foreign-sign buffer");
    if(foreign == NULL)
    {
        free(buf);
        ncfg_close(h);
        return;
    }

    memcpy(foreign, buf, payload);          /* same payload as the good file */
    memcpy(&security_off, foreign + 0x24, 4);
    {
        uint32_t mutable_off = 0;

        memcpy(&mutable_off, foreign + 0x28, 4);
        /* same region rule as ncfg-sign and neb_verify_ncfg */
        region = (mutable_off != 0) ? (size_t)mutable_off
                                    : (size_t)security_off;
    }
    memset(&blk, 0, sizeof(blk));
    check(neb_sign_data(foreign, region, nbm_priv, 32, 1, 1, 0, 0, &blk) == 0,
          "foreign-key signing succeeds at the primitive level");
    memcpy(foreign + payload, &blk, NCFG_SIG_BLOCK);

    check(neb_verify_ncfg(foreign, payload + NCFG_SIG_BLOCK) ==
              NEB_VERIFY_BAD_SIGNATURE,
          "foreign-key signature -> BAD_SIGNATURE");

    /* --- the .nbm verifier refuses an .ncfg-signed file --- */
    check(neb_verify_nbm(buf, signed_size) != NEB_VERIFY_OK,
          "nbm verifier rejects the ncfg-signed file");

    neb_secure_zeroize(nbm_priv, sizeof(nbm_priv));
    free(foreign);
    free(buf);
    ncfg_close(h);
}


static void
test_mutable_edit_keeps_signature(void)
{
    NCFG_HANDLE *h;
    uint8_t *buf;
    size_t payload = 0;
    size_t signed_size;
    uint32_t mutable_off = 0;
    uint32_t security_off = 0;
    uint16_t width_before = 0;
    uint16_t width_after = 0;
    uint32_t fail_off;
    const char *value = NULL;
    NCFG_LOADER_HANDLE lh;

    h = build_config(1);
    buf = serialize(h, &payload);
    signed_size = sign_buffer(buf, payload);
    check(signed_size != 0, "fixture signs");

    memcpy(&mutable_off, buf + 0x28, 4);
    memcpy(&security_off, buf + 0x24, 4);

    check(ncfg_loader_open(&lh, buf, (uint32_t)signed_size) == NCFG_SUCCESS,
          "loader opens the fixture");
    fail_off = loader_key_value_offset(&lh, "Boot", "fail", &width_before,
                                       NULL);
    check(fail_off != 0xFFFFFFFFul, "Boot/fail located");
    check(fail_off >= mutable_off, "Boot/fail value is in the mutable region");
    ncfg_loader_close(&lh);

    /* --- patch the fail counter in place (Boot.fail 0 -> 1) and
     * refresh the CRC: exactly what NcfgSetFailCount does.  The
     * signature MUST survive; the value_length in the SIGNED key
     * table MUST NOT change. --- */
    check_eq(buf[fail_off], '0', "value starts as '0'");
    buf[fail_off] = '1';
    {
        uint32_t crc = ncfg_compute_crc32(buf, security_off);

        memcpy(buf + security_off, &crc, 4);
    }

    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_OK,
          "signature survives a mutable-value patch + CRC refresh");
    check(ncfg_loader_open(&lh, buf, (uint32_t)signed_size) == NCFG_SUCCESS,
          "loader reopens the patched file");
    check(ncfg_loader_verify_checksum(&lh) == NCFG_SUCCESS,
          "loader checksum passes after the patch");
    check(ncfg_loader_get_key(&lh, "Boot", "fail", &value) == NCFG_SUCCESS &&
          strcmp(value, "1") == 0, "loader reads the patched Boot/fail == 1");
    loader_key_value_offset(&lh, "Boot", "fail", &width_after, NULL);
    check_eq(width_after, width_before,
             "value_length in the signed key table is unchanged");
    ncfg_loader_close(&lh);

    /* --- patching a SIGNED byte plus a recomputed CRC still fails:
     * the CRC is integrity, the signature is authenticity. --- */
    buf[40] ^= 0xFF;                       /* signed region */
    {
        uint32_t crc = ncfg_compute_crc32(buf, security_off);

        memcpy(buf + security_off, &crc, 4);
    }
    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_TAMPERED,
          "signed-byte patch stays rejected even with a fresh CRC");
    check(ncfg_loader_open(&lh, buf, (uint32_t)signed_size) == NCFG_SUCCESS,
          "loader still parses the structurally valid file");
    check(ncfg_loader_verify_checksum(&lh) == NCFG_SUCCESS,
          "CRC passes on the tampered file (CRC is not authentication)");
    ncfg_loader_close(&lh);

    free(buf);
    ncfg_close(h);
}


static void
test_sign_without_mutable_region(void)
{
    NCFG_HANDLE *h;
    uint8_t *buf;
    size_t payload = 0;
    size_t signed_size;
    uint32_t mutable_off = 12345;

    h = build_config(0);                   /* no MUTABLE keys */
    buf = serialize(h, &payload);
    memcpy(&mutable_off, buf + 0x28, 4);
    check_eq(mutable_off, 0, "no mutable region in this fixture");

    signed_size = sign_buffer(buf, payload);
    check(signed_size != 0, "file without mutable region signs");
    check(neb_verify_ncfg(buf, signed_size) == NEB_VERIFY_OK,
          "mutable_offset == 0: whole pre-security region verifies");

    free(buf);
    ncfg_close(h);
}


/* ============================================================
 * Part B: fixtures written once for the tool binaries
 * ============================================================ */

static char g_cfg_uns[256];   /* unsigned, mutable Boot.fail          */
static char g_cfg_signed[256];/* signed version of g_cfg_uns          */
static char g_cfg_nos[256];   /* unsigned, no mutable keys            */

static void
partb_setup(void)
{
    static const char *ini_lines =
        "[Boot]\n"
        "fail = 0\n"
        "boot = normal\n"
        "\n"
        "[display]\n"
        "resolution = 1920x1080\n";
    char ini_p[256];
    char *mkncfg[] = {
        NCFG_BINDIR "/mkncfg", NULL, NULL, "--mutable", "Boot.fail", NULL
    };
    char *mkncfg_plain[] = {
        NCFG_BINDIR "/mkncfg", NULL, NULL, NULL
    };

    snprintf(g_cfg_uns, sizeof(g_cfg_uns), "%s", tmp_path("boot-unsigned.ncfg"));
    snprintf(g_cfg_nos, sizeof(g_cfg_nos), "%s", tmp_path("plain-unsigned.ncfg"));
    snprintf(g_cfg_signed, sizeof(g_cfg_signed), "%s", tmp_path("boot-signed.ncfg"));
    snprintf(ini_p, sizeof(ini_p), "%s", tmp_path("boot.ini"));

    write_bytes(ini_p, ini_lines, strlen(ini_lines));

    mkncfg[1] = ini_p;
    mkncfg[2] = g_cfg_uns;
    if(run_tool(mkncfg) != 0)
    {
        printf("FATAL: mkncfg --mutable failed:\n%s", tool_output());
        exit(2);
    }

    mkncfg_plain[1] = ini_p;
    mkncfg_plain[2] = g_cfg_nos;
    if(run_tool(mkncfg_plain) != 0)
    {
        printf("FATAL: mkncfg failed:\n%s", tool_output());
        exit(2);
    }

    /* signed copy: ncfg-sign's exact bytes, produced in-process so
     * Part B starts from a signed fixture before exercising the
     * signer itself. */
    {
        uint8_t *data;
        size_t size = 0;

        data = read_bytes(g_cfg_uns, &size);
        if(data == NULL)
        {
            printf("FATAL: cannot read %s\n", g_cfg_uns);
            exit(2);
        }
        /* read_bytes allocates exactly `size`; the trailer needs
         * another NCFG_SIG_BLOCK bytes */
        data = realloc(data, size + NCFG_SIG_BLOCK);
        if(data == NULL)
        {
            printf("FATAL: out of memory\n");
            exit(2);
        }
        if(sign_buffer(data, size) == 0)
        {
            printf("FATAL: cannot sign fixture\n");
            exit(2);
        }
        write_bytes(g_cfg_signed, data, size + NCFG_SIG_BLOCK);
        free(data);
    }
}


/* ============================================================
 * Part B: mkncfg
 * ============================================================ */

static void
test_tool_mkncfg(void)
{
    char *help[] = { NCFG_BINDIR "/mkncfg", "--help", NULL };
    char *noargs[] = { NCFG_BINDIR "/mkncfg", NULL };
    char *badopt[] = { NCFG_BINDIR "/mkncfg", "--frobnicate", NULL };
    char *info[] = { NCFG_BINDIR "/mkncfg", "--info", NULL, NULL };
    char *badmut[] = {
        NCFG_BINDIR "/mkncfg", NULL, NULL, "--mutable", "Boot.nope", NULL
    };
    char *raw[] = { NCFG_BINDIR "/ncfg-view", "--raw", NULL, NULL };

    run_expect(help, 0, "mkncfg", "mkncfg --help exits 0 with usage");
    run_expect(noargs, 1, NULL, "mkncfg without args exits 1");
    run_expect(badopt, 1, "unknown option", "mkncfg rejects unknown options");

    info[2] = g_cfg_uns;
    run_expect(info, 0, "NCFG File Information", "mkncfg --info shows header");
    run_expect(info, 0, "1.1", "mkncfg --info reports version 1.1");

    /* build with a mutable mark */
    check(access(g_cfg_uns, R_OK) == 0, "mkncfg wrote the .ncfg file");

    raw[2] = g_cfg_uns;
    run_expect(raw, 0, "MUTABLE", "--raw shows the MUTABLE key flag");
    run_expect(raw, 0, "mutable_offset: 0x",
               "--raw shows mutable_offset");
    check(strstr(tool_output(), "mutable_offset: 0x00000000") == NULL,
          "mutable_offset is non-zero in the --mutable build");

    badmut[1] = g_cfg_nos;
    badmut[2] = tmp_path("never.ncfg");
    run_expect(badmut, 1, "no key",
               "mkncfg --mutable on an unknown key fails");
    check(access(tmp_path("never.ncfg"), F_OK) != 0,
          "failed --mutable build writes no output");
}


/* ============================================================
 * Part B: ncfg-sign / ncfg-verify
 * ============================================================ */

static void
test_tool_sign_verify(void)
{
    char *view[] = { NCFG_BINDIR "/ncfg-view", NULL, NULL };
    char *verify[] = { NCFG_BINDIR "/ncfg-verify", NULL, NULL };
    char *sign[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key",
        NCFG_SECKEYDIR "/signing.priv.pem", NULL
    };
    char *resign[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key",
        NCFG_SECKEYDIR "/signing.priv.pem", NULL
    };
    char *wrong_ext[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key",
        NCFG_SECKEYDIR "/signing.priv.pem", NULL
    };
    char *pub_as_priv[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key",
        NCFG_SECKEYDIR "/signing.pub.pem", NULL
    };
    char *foreign_sign[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key", NULL, NULL
    };
    char tampered[256];
    char as_nbt[256];
    char garbage[256];
    uint8_t *data;
    size_t size = 0;

    snprintf(tampered, sizeof(tampered), "%s", tmp_path("tampered.ncfg"));
    snprintf(as_nbt, sizeof(as_nbt), "%s", tmp_path("copy.nbt"));
    snprintf(garbage, sizeof(garbage), "%s", tmp_path("garbage.ncfg"));

    /* --- sign the unsigned build --- */
    sign[2] = g_cfg_uns;
    run_expect(sign, 0, "signed:", "ncfg-sign signs a fresh configuration");

    /* --- verify: signed pass / unsigned fail --- */
    verify[1] = g_cfg_uns;
    run_expect(verify, 0, "PASS", "ncfg-verify accepts the signed config");
    run_expect(verify, 0, "alg=ed25519", "verify output names the algorithm");

    /* view shows the signature status both ways */
    view[1] = g_cfg_signed;
    run_expect(view, 0, "NEB_SIG_BLOCK", "ncfg-view reports the trailer");
    view[1] = g_cfg_nos;
    run_expect(view, 0, "run ncfg-sign",
               "ncfg-view reports an unsigned file");

    /* an unsigned file fails verification (build one fresh) */
    {
        char ini_p[256];
        char again_p[256];
        char *rebuild[] = {
            NCFG_BINDIR "/mkncfg", NULL, NULL,
            "--mutable", "Boot.fail", NULL
        };
        char *vagain[] = { NCFG_BINDIR "/ncfg-verify", NULL, NULL };

        snprintf(ini_p, sizeof(ini_p), "%s", tmp_path("boot.ini"));
        snprintf(again_p, sizeof(again_p), "%s", tmp_path("again.ncfg"));

        rebuild[1] = ini_p;
        rebuild[2] = again_p;
        vagain[1] = again_p;
        run_tool(rebuild);
        run_expect(vagain, 1, "FAIL", "ncfg-verify rejects an unsigned file");
    }

    /* --- idempotent re-sign --- */
    resign[2] = g_cfg_uns;
    run_expect(resign, 0, "re-sign: replacing",
               "ncfg-sign replaces an existing valid trailer");

    /* --- tamper: verify fails, re-sign refuses --- */
    data = read_bytes(g_cfg_uns, &size);
    check(data != NULL, "read signed config for tamper test");
    if(data != NULL)
    {
        uint32_t str_off = 0;

        memcpy(&str_off, data + 0x1C, 4);
        /* flip a byte INSIDE the signed region but in the string
         * blob: structurally valid, hash-mismatching */
        data[str_off + 2] ^= 0xFF;
        write_bytes(tampered, data, size);
        free(data);
    }

    verify[1] = tampered;
    run_expect(verify, 1, "FAIL", "ncfg-verify rejects a tampered file");

    wrong_ext[2] = tampered;
    run_expect(wrong_ext, 1, "modified after signing",
               "ncfg-sign refuses to re-sign a tampered file");

    /* --- wrong extension / wrong magic / wrong key type --- */
    data = read_bytes(g_cfg_uns, &size);
    if(data != NULL)
    {
        write_bytes(as_nbt, data, size);
        free(data);
    }
    wrong_ext[2] = as_nbt;
    run_expect(wrong_ext, 1, "not a .ncfg file",
               "ncfg-sign rejects a .nbt file");

    {
        static const char garbage_text[] =
            "this is definitely not a Nebulon configuration image, "
            "just random text long enough to pass the size gate\0";
        char padding[64];

        memset(padding, 'x', sizeof(padding));
        write_bytes(garbage, garbage_text, sizeof(garbage_text) - 1);
        /* pad past NCFG_HEADER so the magic check (not the size
         * check) produces the "not an NCFG image" refusal */
        {
            FILE *f = fopen(garbage, "ab");

            if(f != NULL)
            {
                fwrite(padding, 1, sizeof(padding), f);
                fclose(f);
            }
        }
    }
    wrong_ext[2] = garbage;
    run_expect(wrong_ext, 1, "not an NCFG image",
               "ncfg-sign rejects garbage .ncfg content");

    pub_as_priv[2] = g_cfg_nos;
    run_expect(pub_as_priv, 1, NULL,
               "ncfg-sign refuses a public key where a private key goes");

    /* --- foreign (.nbm) key: signs, but the boot anchor refuses --- */
    {
        char *vforeign[] = { NCFG_BINDIR "/ncfg-verify", NULL, NULL };
        char *vforeign_key[] = {
            NCFG_BINDIR "/ncfg-verify", NULL, "-key", NULL, NULL
        };
        char foreign_owns[256];

        snprintf(foreign_owns, sizeof(foreign_owns), "%s",
                 tmp_path("foreign.ncfg"));
        data = read_bytes(g_cfg_nos, &size);
        check(data != NULL, "read plain config for foreign-sign test");
        if(data != NULL)
        {
            write_bytes(foreign_owns, data, size);
            free(data);
        }

        foreign_sign[2] = foreign_owns;
        foreign_sign[4] = (char *)other_key_path("nbm", "priv.pem");
        run_expect(foreign_sign, 0, "signed:",
                   "ncfg-sign signs with a foreign key");

        vforeign[1] = foreign_owns;
        run_expect(vforeign, 1, "FAIL",
                   "boot anchor refuses a foreign-key signature");

        vforeign_key[1] = foreign_owns;
        vforeign_key[3] = (char *)other_key_path("nbm", "pub.pem");
        run_expect(vforeign_key, 0, "PASS",
                   "explicit foreign public key accepts its own signature");
    }

    /* --- wrong extensions on verify --- */
    verify[1] = as_nbt;
    run_expect(verify, 2, "not a .ncfg file",
               "ncfg-verify rejects a .nbt file");

    verify[1] = garbage;
    run_expect(verify, 2, "not an NCFG image",
               "ncfg-verify rejects garbage content");

    /* --- -keygen into the temp dir --- */
    {
        char keygen_base[200];
        char keygen_priv[300];
        char *keygen[] = {
            NCFG_BINDIR "/ncfg-sign", "-keygen", NULL, NULL
        };

        snprintf(keygen_base, sizeof(keygen_base), "%s/genkey",
                 g_tmp);
        snprintf(keygen_priv, sizeof(keygen_priv), "%s.priv.pem",
                 keygen_base);
        keygen[2] = keygen_base;
        run_expect(keygen, 0, "generated ed25519 key pair",
                   "ncfg-sign -keygen runs");
        check(access(keygen_priv, R_OK) == 0, "keygen wrote the private key");
        check(access(tmp_path("genkey.pub.pem"), R_OK) == 0,
              "keygen wrote the public key");
    }
}


/* ============================================================
 * Part B: ncfg-edit (signed-file edit cycle)
 * ============================================================ */

static void
test_tool_edit_cycle(void)
{
    char edited[256];
    char *info[] = { NCFG_BINDIR "/ncfg-edit", NULL, "info", NULL };
    char *set_save[] = {
        NCFG_BINDIR "/ncfg-edit", NULL, "set", "Boot", "boot", "quiet",
        "save", NULL
    };
    char *view_strings[] = {
        NCFG_BINDIR "/ncfg-view", "--strings", NULL, NULL
    };
    char *verify[] = { NCFG_BINDIR "/ncfg-verify", NULL, NULL };
    char *resign[] = {
        NCFG_BINDIR "/ncfg-sign", "-in", NULL, "-key",
        NCFG_SECKEYDIR "/signing.priv.pem", NULL
    };
    char *help[] = { NCFG_BINDIR "/ncfg-edit", "--help", NULL };
    uint8_t *data;
    size_t size = 0;

    snprintf(edited, sizeof(edited), "%s", tmp_path("edited.ncfg"));

    /* work on a signed copy so the save has a trailer to drop */
    data = read_bytes(g_cfg_signed, &size);
    check(data != NULL, "read signed config for the edit cycle");
    if(data == NULL)
    {
        return;
    }
    write_bytes(edited, data, size);
    free(data);

    run_expect(help, 0, "ncfg-edit", "ncfg-edit --help exits 0 with usage");

    info[1] = edited;
    run_expect(info, 0, "NCFG Information",
               "ncfg-edit info on a signed file");

    set_save[1] = edited;
    run_expect(set_save, 0, "Saved",
               "ncfg-edit set+save writes the file");
    check(strstr(tool_output(), "ncfg-sign") != NULL,
          "save warns that the signature was dropped");

    verify[1] = edited;
    run_expect(verify, 1, "FAIL",
               "edited file no longer verifies (trailer dropped)");

    /* the edit itself took effect */
    view_strings[2] = edited;
    run_expect(view_strings, 0, "quiet", "edited value is in the file");

    /* re-sign restores a verifiable configuration */
    resign[2] = edited;
    run_expect(resign, 0, "signed:", "ncfg-sign re-signs the edited file");
    verify[1] = edited;
    run_expect(verify, 0, "PASS", "re-signed edited file verifies");

    /* opening an unsigned file and saving leaves it unsigned but valid */
    {
        char *edit_plain[] = {
            NCFG_BINDIR "/ncfg-edit", NULL, "set", "display", "resolution",
            "800x600", "save", NULL
        };
        char *vplain[] = {
            NCFG_BINDIR "/ncfg-verify", tmp_path("plain2.ncfg"), NULL
        };

        data = read_bytes(g_cfg_nos, &size);
        if(data != NULL)
        {
            write_bytes(tmp_path("plain2.ncfg"), data, size);
            free(data);
        }
        edit_plain[1] = tmp_path("plain2.ncfg");
        run_expect(edit_plain, 0, "Saved",
                   "ncfg-edit saves an unsigned file");
        run_expect(vplain, 1, "FAIL", "edited plain file is still unsigned");
    }
}


/* ============================================================
 * Part B: ncfg-view
 * ============================================================ */

static void
test_tool_view(void)
{
    char *default_view[] = { NCFG_BINDIR "/ncfg-view", NULL, NULL };
    char *crc[] = { NCFG_BINDIR "/ncfg-view", "--crc", NULL, NULL };
    char *json[] = { NCFG_BINDIR "/ncfg-view", "--json", NULL, NULL };
    char *raw[] = { NCFG_BINDIR "/ncfg-view", "--raw", NULL, NULL };
    char *badopt[] = { NCFG_BINDIR "/ncfg-view", "--nope", NULL };
    char *nofile[] = { NCFG_BINDIR "/ncfg-view", NULL };

    default_view[1] = g_cfg_signed;
    run_expect(default_view, 0, "Mutable:    yes",
               "default view reports the mutable region");
    run_expect(default_view, 0, "key_id=",
               "default view prints the trailer key_id");

    crc[2] = g_cfg_signed;
    run_expect(crc, 0, "PASSED", "--crc passes on the signed file");

    json[2] = g_cfg_signed;
    run_expect(json, 0, "\"sections\"", "--json emits a sections object");

    raw[2] = g_cfg_signed;
    run_expect(raw, 0, "flags=0x", "--raw shows key flags");
    run_expect(raw, 0, "0x00000004 SIGNED", "--raw shows header flags");

    run_expect(badopt, 1, "unknown option", "ncfg-view rejects unknown options");
    run_expect(nofile, 1, NULL, "ncfg-view without a file exits 1");
}


/* ============================================================
 * MAIN
 * ============================================================ */

int
main(void)
{
    /* Boot signature verification requires an explicit trusted clock. */
    neb_verify_set_time((uint64_t)time(NULL));
    printf("NCFG master test suite\n");

    tmp_setup();

    if(!load_ncfg_keys())
    {
        printf("FATAL: cannot load the repo .ncfg key pair from %s\n",
               NCFG_SECKEYDIR);
        tmp_cleanup();
        return 2;
    }

    /* Part A - library, in-process */
    test_format_constants();
    test_crc32_known_answer();
    test_create_close();
    test_add_sections();
    test_set_get_values();
    test_update_value();
    test_remove_key();
    test_ini_roundtrip();
    test_binary_roundtrip();
    test_loader_api();
    test_value_types();
    test_mutable_region_layout();
    test_anchor_invariants();
    test_sign_and_verify();
    test_signature_rejections();
    test_mutable_edit_keeps_signature();
    test_sign_without_mutable_region();

    /* Part B - the real tool binaries */
    partb_setup();
    test_tool_mkncfg();
    test_tool_sign_verify();
    test_tool_edit_cycle();
    test_tool_view();

    tmp_cleanup();

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
