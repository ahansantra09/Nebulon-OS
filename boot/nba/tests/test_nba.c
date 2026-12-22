/*
 * ============================================================
 * Nebulon Boot Animation (NBA)
 *
 * File:
 * boot/nba/tests/test_nba.c
 *
 * Purpose:
 * The single master NBA test suite. One compiled C binary, built
 * by `make -C boot/nba test`, covering the whole NBA surface:
 *
 *   Part A - library, in-process:
 *     - format constants pinned to boot/nba/spec.md (header 48,
 *       index entry 16, rect header 12; magic "NBA2"; version 2.0;
 *       every NBA_HEADER / NBA_INDEX_ENTRY / NBA_RECT_HEADER field
 *       offset; limits; NEB_SIG_BLOCK 160 and its layout)
 *     - nba_error_string for every code, including
 *       NBA_ERROR_SIZE_MISMATCH, and the out-of-range fallback
 *     - nba_validate(): a valid image passes with no reason;
 *       every structural rule rejects with the exact documented
 *       NBA_ERROR_CODE and always provides a reason string
 *     - signing: the repo .nba key equals the embedded
 *       NBA_TRUSTED_PUBKEY anchor (and differs from the .nbm, .nbt
 *       and .ncfg anchors); a whole-image signature is accepted by
 *       neb_verify_nba; unsigned / tampered / marker- / algorithm- /
 *       hash- / signature-corrupted / junk-appended / foreign-key
 *       inputs are rejected with the exact documented
 *       NEB_VERIFY_RESULT; the .nbm verifier refuses an .nba-signed
 *       file
 *
 *   Part B - the real tool binaries as child processes:
 *     - nba build: MP4 fixture, frame extraction, metadata creation and consistency checks
 *     - mknba: encode real PNG frames with --verify, file-mode
 *       --verify, --info, usage and error paths
 *     - nba-sign: sign, idempotent re-sign, -out, refuse-after-
 *       tamper, wrong-extension gate, foreign (.nbt) key signing,
 *       -keygen (files + 0600 private mode + combination gate)
 *     - nba-verify: boot-anchor pass, unsigned/tampered/foreign
 *       fail, explicit-key pass (own and foreign), wrong-ext /
 *       garbage / tiny / truncated 2s, verbose mode, exit codes
 *     - nba-view: default signed/unsigned status, --raw, --json,
 *       exclusive modes, garbage rejection, help
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 * ============================================================
 */

/* POSIX.1-2008 + BSD: mkdtemp, fork/exec, stat under -std=c17 */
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
#include <sys/stat.h>
#include <dirent.h>

#include <openssl/sha.h>

#include "nba.h"
#include "nba_manifest.h"
#include "nba_blake2s.h"
#include "nba_blake2b.h"

#include "neb_verify.h"
#include "neb_sign.h"
#include "pemkey.h"

#ifndef NBA_BINDIR
#define NBA_BINDIR "boot/nba/build/bin"
#endif

#ifndef NBA_SECKEYDIR
#define NBA_SECKEYDIR "security/key-management/security/nba/keys"
#endif

#define NBA_SIG_BLOCK   NEB_SIG_BLOCK_SIZE   /* 160 */


/* ============================================================
 * Harness (quiet: failures only, with totals)
 * ============================================================ */

static int g_checks = 0;
static int g_failures = 0;

static void
check(int cond, const char *msg)
{
    g_checks++;
    if (!cond) {
        g_failures++;
        printf("FAIL: %s\n", msg);
    }
}

static void
check_eq(unsigned long long got, unsigned long long want, const char *msg)
{
    g_checks++;
    if (got != want) {
        g_failures++;
        printf("FAIL: %s (got %llu, want %llu)\n", msg, got, want);
    }
}

static void
check_str(const char *want, const char *got, const char *msg)
{
    g_checks++;
    if (got == NULL || strcmp(want, got) != 0) {
        g_failures++;
        printf("FAIL: %s (got \"%s\", want \"%s\")\n",
               msg, (got != NULL) ? got : "(null)", want);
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
    snprintf(g_tmp, sizeof(g_tmp), "/tmp/nbatestrXXXXXX");
    if (mkdtemp(g_tmp) == NULL) {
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

    if (d != NULL) {
        while ((e = readdir(d)) != NULL) {
            char path[512];

            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
                continue;
            }
            snprintf(path, sizeof(path), "%s/%s", g_tmp, e->d_name);
            unlink(path);
        }
        closedir(d);
    }
    rmdir(g_tmp);
}

/*
 * Build "<g_tmp>/<name>" into a CALLER buffer - never in one shared
 * static buffer, so several fixture paths can be live at once.
 */
static char *
tmp_path(char *dst, size_t dst_size, const char *name)
{
    snprintf(dst, dst_size, "%s/%s", g_tmp, name);
    return dst;
}

static void
make_dir(const char *path)
{
    if (mkdir(path, 0755) != 0) {
        printf("FATAL: mkdir %s\n", path);
        exit(2);
    }
}

/*
 * Run one tool (absolute path in argv[0]), capture stdout+stderr to
 * g_out, return the exit status (or 127 if exec failed).  argv must
 * be NULL-terminated; arrays built with ={0} stay terminated.
 */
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
    if (strcmp(base, "mknba") == 0) command = "build";
    else if (strcmp(base, "nba-view") == 0) command = "view";
    else if (strcmp(base, "nba-sign") == 0) command = "sign";
    else if (strcmp(base, "nba-verify") == 0) command = "verify";
    else return 127;

    snprintf(path, sizeof(path), "%s/nba", NBA_BINDIR);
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
    if (f == NULL) {
        return buf;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

/* Exit status AND output needle in one check. */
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

    if (status_ok && needle_ok) {
        return 1;
    }

    g_failures++;
    if (!status_ok) {
        printf("FAIL: %s (exit %d, want %d)\n", msg, rc, want_status);
    } else {
        printf("FAIL: %s (output lacks \"%s\")\n", msg, needle);
    }

    printf("      argv:");
    for (i = 0; argv[i] != NULL; i++) {
        printf(" [%s]", argv[i]);
    }
    printf("\n--- output ---\n%s--- end ---\n", tool_output());
    return 0;
}

static void
write_bytes(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");

    if (f == NULL) {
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
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)len);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)len;
    return buf;
}

/* Copy src -> dst (byte for byte).  Returns 1 on success. */
static int
copy_file(const char *src, const char *dst)
{
    uint8_t *data;
    size_t size;

    data = read_bytes(src, &size);
    if (data == NULL) {
        return 0;
    }
    write_bytes(dst, data, size);
    free(data);
    return 1;
}


/* ============================================================
 * Shared fixtures
 * ============================================================ */

static uint8_t g_priv[32];
static uint8_t g_pub[32];

/* Load the repo .nba key pair into the fixture buffers. */
static int
load_nba_keys(void)
{
    char priv[512];
    char pub[512];

    snprintf(priv, sizeof(priv), "%s/signing.priv.pem", NBA_SECKEYDIR);
    snprintf(pub, sizeof(pub), "%s/signing.pub.pem", NBA_SECKEYDIR);

    return neb_pem_load_privkey(priv, g_priv) == 0 &&
           neb_pem_load_pubkey(pub, g_pub) == 0;
}

/* Path of another format's key, derived from NBA_SECKEYDIR. */
static char *
other_key_path(char *dst, size_t dst_size, const char *fmt,
               const char *file)
{
    const char *marker = "/security/";
    char base[512];
    char *p;

    snprintf(base, sizeof(base), "%s/signing.%s", NBA_SECKEYDIR, file);
    p = NULL;
    for(char *q = base; (q = strstr(q, marker)) != NULL; ++q)
        p = q;
    if (p != NULL) {
        snprintf(dst, dst_size, "%.*s/security/%s/keys/signing.%s",
                 (int)(p - base), base, fmt, file);
    } else {
        snprintf(dst, dst_size, "%s", base);
    }
    return dst;
}

/* Path inside the key dir, caller-provided buffer. */
static char *
key_path(char *dst, size_t dst_size, const char *file)
{
    snprintf(dst, dst_size, "%s/%s", NBA_SECKEYDIR, file);
    return dst;
}

/* Absolute tool path, caller-provided buffer (so two tool paths can
 * be live at once in one argv). */
static char *
tool_path(char *dst, size_t dst_size, const char *name)
{
    snprintf(dst, dst_size, "%s/%s", NBA_BINDIR, name);
    return dst;
}


/* ============================================================
 * In-memory image fixture (Part A)
 * ============================================================
 *
 * A minimal but fully valid NBA2 image, hand-built exactly like the
 * encoders write it:
 *
 *   header (48) | index (2 x 16 = 32) | frame0 | frame1
 *   frame0 = keyframe, rect(4,4,8,8), 256 raw pixels (NONE)
 *   frame1 = delta, zero rectangles
 *
 * 352 bytes total - large enough that neb_verify_nba() on the
 * UNSIGNED image takes the real-size path (>= 48 + 160).
 */

#define IMG_W          16
#define IMG_H          16
#define IMG_DATA_OFF   80                  /* 48 header + 32 index  */
#define FRAME0_PAYLOAD (2 + 12 + 256)      /* rect_count+rect+pixels */
#define FRAME1_PAYLOAD 2                   /* rect_count = 0         */
#define IMG_TOTAL      (IMG_DATA_OFF + FRAME0_PAYLOAD + FRAME1_PAYLOAD)

_Static_assert(IMG_TOTAL == 352, "fixture geometry changed");

/* Byte offsets of every mutated field. */
#define OFF_MAGIC          0
#define OFF_VERSION_MAJOR  4
#define OFF_WIDTH          8
#define OFF_HEIGHT         10
#define OFF_FRAME_COUNT    12
#define OFF_INDEX_OFFSET   22
#define OFF_DATA_OFFSET    26
#define OFF_TOTAL_SIZE     30
#define OFF_E0_OFFSET      48
#define OFF_E0_SIZE        52
#define OFF_E0_RECTS       58
#define OFF_E1_SIZE        68
#define OFF_F0_RECTS       80   /* payload rect_count (uint16)      */
#define OFF_F0_RECT_X      82
#define OFF_F0_RECT_DSIZE  90

static uint8_t *
build_image(size_t *size_out)
{
    uint8_t *buf = calloc(1, IMG_TOTAL);
    NBA_HEADER hdr;
    NBA_INDEX_ENTRY e0;
    NBA_INDEX_ENTRY e1;
    NBA_RECT_HEADER rh;
    uint16_t one = 1;

    if (buf == NULL) {
        printf("FATAL: out of memory\n");
        exit(2);
    }

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = NBA_MAGIC;
    hdr.version_major = NBA_VERSION_MAJOR;
    hdr.version_minor = NBA_VERSION_MINOR;
    hdr.width = IMG_W;
    hdr.height = IMG_H;
    hdr.frame_count = 2;
    hdr.fps = 30;
    hdr.pixel_format = NBA_PIXFMT_BGRA8888;
    hdr.compression = NBA_COMP_NONE;
    hdr.keyframe_interval = 60;
    hdr.index_offset = NBA_HEADER_SIZE;
    hdr.data_offset = IMG_DATA_OFF;
    hdr.total_size = IMG_TOTAL;
    memcpy(buf, &hdr, sizeof(hdr));

    memset(&e0, 0, sizeof(e0));
    e0.offset = IMG_DATA_OFF;
    e0.size = FRAME0_PAYLOAD;
    e0.frame_type = NBA_FRAME_KEYFRAME;
    e0.rect_count = 1;
    memcpy(buf + 48, &e0, NBA_INDEX_ENTRY_SIZE);

    memset(&e1, 0, sizeof(e1));
    e1.offset = IMG_DATA_OFF + FRAME0_PAYLOAD;
    e1.size = FRAME1_PAYLOAD;
    e1.frame_type = NBA_FRAME_DELTA;
    e1.rect_count = 0;
    memcpy(buf + 48 + NBA_INDEX_ENTRY_SIZE, &e1, NBA_INDEX_ENTRY_SIZE);

    memcpy(buf + IMG_DATA_OFF, &one, 2);    /* payload rect_count */
    memset(&rh, 0, sizeof(rh));
    rh.x = 4;
    rh.y = 4;
    rh.width = 8;
    rh.height = 8;
    rh.data_size = 256;
    memcpy(buf + IMG_DATA_OFF + 2, &rh, NBA_RECT_HEADER_SIZE);
    /* frame0 pixels stay zero; frame1 payload rect_count stays zero */

    *size_out = IMG_TOTAL;
    return buf;
}

static void
poke_u16(uint8_t *buf, size_t off, uint16_t v)
{
    memcpy(buf + off, &v, 2);
}

static void
poke_u32(uint8_t *buf, size_t off, uint32_t v)
{
    memcpy(buf + off, &v, 4);
}

static uint8_t *
clone_n(const uint8_t *src, size_t n)
{
    uint8_t *b = malloc(n);

    if (b == NULL) {
        printf("FATAL: out of memory\n");
        exit(2);
    }
    memcpy(b, src, n);
    return b;
}

/* Validate and require an exact error code + a non-NULL reason. */
static void
expect_invalid(uint8_t *buf, size_t size, NBA_ERROR_CODE want,
               const char *msg)
{
    const char *reason = NULL;
    NBA_ERROR_CODE rc = nba_validate(buf, size, &reason);

    check_eq(rc, want, msg);
    check(reason != NULL, "validator provides a reason string");
}

/* Sign buf[0..payload) with the given private key and append the
 * NEB_SIG_BLOCK - byte-for-byte what nba-sign does.  Returns the new
 * total size, or 0 on signing failure. */
static size_t
sign_with(uint8_t *buf, size_t payload, const uint8_t priv[32])
{
    NEB_SIG_BLOCK blk;

    memset(&blk, 0, sizeof(blk));
    if (neb_sign_data(buf, payload, priv, 32, 1, 1, 0, 0, &blk) != 0) {
        return 0;
    }

    memcpy(buf + payload, &blk, NBA_SIG_BLOCK);
    return payload + NBA_SIG_BLOCK;
}

static size_t
sign_buffer(uint8_t *buf, size_t payload)
{
    return sign_with(buf, payload, g_priv);
}


/* ============================================================
 * Part A: format constants (pinned to spec.md)
 * ============================================================ */

static void
test_format_constants(void)
{
    check_eq(sizeof(NBA_HEADER), 48, "NBA_HEADER is 48 bytes");
    check_eq(sizeof(NBA_INDEX_ENTRY), 16, "NBA_INDEX_ENTRY is 16 bytes");
    check_eq(sizeof(NBA_RECT_HEADER), 12, "NBA_RECT_HEADER is 12 bytes");

    check_eq(NBA_MAGIC, 0x3241424Eu, "NBA_MAGIC is 0x3241424E");
    /* little-endian bytes spell "NBA2" */
    check(((NBA_MAGIC >> 0) & 0xFF) == 'N' &&
          ((NBA_MAGIC >> 8) & 0xFF) == 'B' &&
          ((NBA_MAGIC >> 16) & 0xFF) == 'A' &&
          ((NBA_MAGIC >> 24) & 0xFF) == '2',
          "NBA_MAGIC bytes spell \"NBA2\"");

    check_eq(NBA_VERSION_MAJOR, 2, "major version is 2");
    check_eq(NBA_VERSION_MINOR, 0, "minor version is 0");

    check_eq(offsetof(NBA_HEADER, magic), 0, "magic @0");
    check_eq(offsetof(NBA_HEADER, version_major), 4, "version_major @4");
    check_eq(offsetof(NBA_HEADER, version_minor), 6, "version_minor @6");
    check_eq(offsetof(NBA_HEADER, width), 8, "width @8");
    check_eq(offsetof(NBA_HEADER, height), 10, "height @10");
    check_eq(offsetof(NBA_HEADER, frame_count), 12, "frame_count @12");
    check_eq(offsetof(NBA_HEADER, fps), 16, "fps @16");
    check_eq(offsetof(NBA_HEADER, pixel_format), 18, "pixel_format @18");
    check_eq(offsetof(NBA_HEADER, compression), 19, "compression @19");
    check_eq(offsetof(NBA_HEADER, keyframe_interval), 20,
             "keyframe_interval @20");
    check_eq(offsetof(NBA_HEADER, index_offset), 22, "index_offset @22");
    check_eq(offsetof(NBA_HEADER, data_offset), 26, "data_offset @26");
    check_eq(offsetof(NBA_HEADER, total_size), 30, "total_size @30");
    check_eq(offsetof(NBA_HEADER, reserved), 34, "reserved @34");

    check_eq(offsetof(NBA_INDEX_ENTRY, offset), 0, "entry.offset @0");
    check_eq(offsetof(NBA_INDEX_ENTRY, size), 4, "entry.size @4");
    check_eq(offsetof(NBA_INDEX_ENTRY, frame_type), 8, "entry.frame_type @8");
    check_eq(offsetof(NBA_INDEX_ENTRY, rect_count), 10, "entry.rect_count @10");
    check_eq(offsetof(NBA_INDEX_ENTRY, flags), 12, "entry.flags @12");

    check_eq(offsetof(NBA_RECT_HEADER, x), 0, "rect.x @0");
    check_eq(offsetof(NBA_RECT_HEADER, y), 2, "rect.y @2");
    check_eq(offsetof(NBA_RECT_HEADER, width), 4, "rect.width @4");
    check_eq(offsetof(NBA_RECT_HEADER, height), 6, "rect.height @6");
    check_eq(offsetof(NBA_RECT_HEADER, data_size), 8, "rect.data_size @8");

    check_eq(NBA_HEADER_SIZE, 48, "NBA_HEADER_SIZE is 48");
    check_eq(NBA_INDEX_ENTRY_SIZE, 16, "NBA_INDEX_ENTRY_SIZE is 16");
    check_eq(NBA_RECT_HEADER_SIZE, 12, "NBA_RECT_HEADER_SIZE is 12");
    check_eq(NBA_PIXFMT_BGRA8888, 0, "BGRA8888 is format 0");
    check_eq(NBA_COMP_NONE, 0, "compression none = 0");
    check_eq(NBA_COMP_RLE, 1, "compression RLE = 1");
    check_eq(NBA_COMP_DEFLATE, 2, "compression DEFLATE = 2");
    check_eq(NBA_FRAME_KEYFRAME, 0, "keyframe type = 0");
    check_eq(NBA_FRAME_DELTA, 1, "delta type = 1");
    check_eq(NBA_MAX_WIDTH, 8192, "max width 8192");
    check_eq(NBA_MAX_HEIGHT, 8192, "max height 8192");
    check_eq(NBA_MAX_RECTS, 4096, "max rects 4096");
    check_eq(NBA_TILE_SIZE, 32, "tile size 32");

    /* Signing block (shared with every other format). */
    check_eq(NEB_SIG_BLOCK_SIZE, 160, "NEB_SIG_BLOCK is 160 bytes");
    check_eq(NBA_SIG_BLOCK, 160, "NBA_SIG_BLOCK alias is 160");
    check_eq(NEB_SIG_COMMIT_MARKER, 0x4E454253u, "commit marker is \"NEBS\"");
    check_eq(sizeof(NEB_SIG_BLOCK), 160, "NEB_SIG_BLOCK struct is 160 bytes");
    check_eq(offsetof(NEB_SIG_BLOCK, algorithm), 0x00, "trailer alg @0x00");
    check_eq(offsetof(NEB_SIG_BLOCK, key_version), 0x04, "trailer kver @0x04");
    check_eq(offsetof(NEB_SIG_BLOCK, key_id), 0x08, "trailer key_id @0x08");
    check_eq(offsetof(NEB_SIG_BLOCK, timestamp), 0x10, "trailer ts @0x10");
    check_eq(offsetof(NEB_SIG_BLOCK, expiration), 0x18, "trailer exp @0x18");
    check_eq(offsetof(NEB_SIG_BLOCK, data_hash), 0x20, "trailer hash @0x20");
    check_eq(offsetof(NEB_SIG_BLOCK, signature), 0x40, "trailer sig @0x40");
    check_eq(offsetof(NEB_SIG_BLOCK, flags), 0x80, "trailer flags @0x80");
    check_eq(offsetof(NEB_SIG_BLOCK, commit_marker), 0x9C,
             "commit marker lives at trailer offset 0x9C");
}


/* ============================================================
 * Part A: error strings
 * ============================================================ */

static void
test_error_strings(void)
{
    static const NBA_ERROR_CODE codes[] = {
        NBA_SUCCESS,
        NBA_ERROR_INVALID_PARAMETER,
        NBA_ERROR_OUT_OF_MEMORY,
        NBA_ERROR_FILE_NOT_FOUND,
        NBA_ERROR_FILE_READ_FAILED,
        NBA_ERROR_FILE_WRITE_FAILED,
        NBA_ERROR_INVALID_MAGIC,
        NBA_ERROR_INVALID_VERSION,
        NBA_ERROR_INVALID_DIMENSIONS,
        NBA_ERROR_INVALID_OFFSET,
        NBA_ERROR_INVALID_RECT,
        NBA_ERROR_INTEGER_OVERFLOW,
        NBA_ERROR_DATA_TRUNCATED,
        NBA_ERROR_BUFFER_TOO_SMALL,
        NBA_ERROR_COMPRESSION_FAILED,
        NBA_ERROR_DECOMPRESSION_FAILED,
        NBA_ERROR_INVALID_FRAME_TYPE,
        NBA_ERROR_TOO_MANY_RECTS,
        NBA_ERROR_SIZE_MISMATCH
    };
    size_t i;

    check_str("Success", nba_error_string(NBA_SUCCESS),
              "NBA_SUCCESS string");

    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        const char *s = nba_error_string(codes[i]);

        g_checks++;
        if (s == NULL || strcmp(s, "Unknown error") == 0) {
            g_failures++;
            printf("FAIL: code %d has no real error string\n", codes[i]);
        }
    }

    check_str("Header total_size does not match image length",
              nba_error_string(NBA_ERROR_SIZE_MISMATCH),
              "SIZE_MISMATCH string pinned");

    check_str("Unknown error", nba_error_string((NBA_ERROR_CODE)4242),
              "out-of-range code falls back to Unknown error");
}


/* ============================================================
 * Part A: nba_validate()
 * ============================================================ */

static void
test_validate(void)
{
    size_t size = 0;
    uint8_t *img = build_image(&size);
    const char *reason = NULL;
    uint8_t *b;
    NBA_ERROR_CODE rc;

    /* --- the fixture is valid --- */
    rc = nba_validate(img, size, &reason);
    check_eq(rc, NBA_SUCCESS, "valid image validates");
    check(reason == NULL, "no reason on success");

    /* NULL reason pointer must be tolerated */
    rc = nba_validate(img, size, NULL);
    check_eq(rc, NBA_SUCCESS, "NULL reason pointer tolerated");

    /* --- argument / length gates --- */
    expect_invalid(NULL, 0, NBA_ERROR_INVALID_PARAMETER,
                   "NULL data rejected");
    expect_invalid(img, 0, NBA_ERROR_INVALID_PARAMETER,
                   "zero length rejected");
    expect_invalid(img, NBA_HEADER_SIZE - 1, NBA_ERROR_DATA_TRUNCATED,
                   "47 bytes smaller than a header");

    /* --- header rules --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_MAGIC, 0x41424344u);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_MAGIC, "bad magic");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_VERSION_MAJOR, 3);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_VERSION, "version 3.x");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_WIDTH, 0);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_DIMENSIONS, "width 0");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_HEIGHT, 0);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_DIMENSIONS, "height 0");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_WIDTH, NBA_MAX_WIDTH + 1);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_DIMENSIONS,
                   "width beyond the format limit");
    free(b);

    /* --- total_size must equal the image length --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_TOTAL_SIZE, IMG_TOTAL - 1);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_SIZE_MISMATCH,
                   "total_size one byte short");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_TOTAL_SIZE, IMG_TOTAL + 1);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_SIZE_MISMATCH,
                   "total_size one byte long");
    free(b);

    /* --- offsets --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_INDEX_OFFSET, 40);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_OFFSET,
                   "index_offset before the header");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_DATA_OFFSET, NBA_HEADER_SIZE);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_OFFSET,
                   "data_offset equal to index_offset");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_DATA_OFFSET, IMG_TOTAL + 48);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "data_offset beyond the image");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_FRAME_COUNT, 3);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_OFFSET,
                   "frame index extends into frame data");
    free(b);

    /* --- per-frame entries --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_E0_OFFSET, IMG_DATA_OFF - 4);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_OFFSET,
                   "frame offset before frame data");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_E0_OFFSET, 350);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "frame extends beyond the image");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_E0_RECTS, NBA_MAX_RECTS + 1);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_TOO_MANY_RECTS,
                   "frame rect_count beyond the limit");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_E0_SIZE, 1);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "frame payload smaller than rect_count field");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_E1_SIZE, 100);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "second frame extends beyond the image");
    free(b);

    /* --- payload <-> entry agreement --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_E0_RECTS, 2);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_RECT,
                   "entry rect_count differs from payload");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_F0_RECTS, 0);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_RECT,
                   "payload rect_count differs from entry");
    free(b);

    /* --- rectangle walk --- */
    b = clone_n(img, IMG_TOTAL);
    poke_u16(b, OFF_F0_RECT_X, 10);   /* x=10, w=8 -> 18 > 16 */
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_INVALID_RECT,
                   "rectangle outside the image bounds");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_F0_RECT_DSIZE, 9999);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "rectangle data beyond the frame payload");
    free(b);

    b = clone_n(img, IMG_TOTAL);
    poke_u32(b, OFF_F0_RECT_DSIZE, 254);
    expect_invalid(b, IMG_TOTAL, NBA_ERROR_DATA_TRUNCATED,
                   "payload not fully consumed by its rectangles");
    free(b);

    free(img);
}


/* ============================================================
 * Part A: signing + neb_verify_nba()
 * ============================================================ */

static void
test_signature_contract(void)
{
    size_t size = 0;
    uint8_t *img = build_image(&size);
    const uint8_t *anchor = neb_verify_nba_trusted_pubkey();
    const char *reason = NULL;
    uint8_t *signed_buf;
    uint8_t *b;
    size_t signed_size;
    uint8_t digest[SHA256_DIGEST_LENGTH];
    const NEB_SIG_BLOCK *blk;
    uint8_t foreign_priv[32];
    char path[512];

    /* --- anchor identity --- */
    check(anchor != NULL, "NBA anchor accessor returns a key");
    check(memcmp(anchor, g_pub, 32) == 0,
          "repo .nba public key equals embedded NBA_TRUSTED_PUBKEY");
    check(memcmp(anchor, neb_verify_trusted_pubkey(), 32) != 0,
          "NBA anchor differs from the .nbm anchor");
    check(memcmp(anchor, neb_verify_nbt_trusted_pubkey(), 32) != 0,
          "NBA anchor differs from the .nbt anchor");
    check(memcmp(anchor, neb_verify_ncfg_trusted_pubkey(), 32) != 0,
          "NBA anchor differs from the .ncfg anchor");

    /* --- unsigned inputs --- */
    check_eq(neb_verify_nba(img, IMG_TOTAL), NEB_VERIFY_BAD_COMMIT,
             "unsigned real-size image -> BAD_COMMIT (marker check)");
    check_eq(neb_verify_nba(img, 100), NEB_VERIFY_NOT_SIGNED,
             "tiny buffer -> NOT_SIGNED");

    /* --- sign the whole image --- */
    signed_buf = malloc(IMG_TOTAL + NBA_SIG_BLOCK);
    if (signed_buf == NULL) {
        printf("FATAL: out of memory\n");
        exit(2);
    }
    memcpy(signed_buf, img, IMG_TOTAL);
    signed_size = sign_buffer(signed_buf, IMG_TOTAL);
    check_eq(signed_size, IMG_TOTAL + NBA_SIG_BLOCK,
             "signed size = total_size + 160");
    check_eq(neb_verify_nba(signed_buf, signed_size), NEB_VERIFY_OK,
             "valid whole-image signature verifies");

    /* trailer introspection */
    blk = (const NEB_SIG_BLOCK *)(signed_buf + IMG_TOTAL);
    check_eq(blk->commit_marker, NEB_SIG_COMMIT_MARKER,
             "trailer commit marker NEBS");
    check_eq(blk->algorithm, NEB_SIG_ALG_ED25519, "trailer alg ed25519");
    SHA256(g_pub, 32, digest);
    check(memcmp(blk->key_id, digest, 8) == 0,
          "key_id = SHA256(pubkey)[0..7]");
    check(blk->timestamp != 0, "trailer timestamp set");
    check(blk->expiration > blk->timestamp, "expiration after timestamp");
    check_eq(blk->key_version, 1, "key_version 1");
    check_eq(blk->security_version, 1, "security_version 1");

    /* --- tamper matrix (fresh copy per case) --- */
    b = clone_n(signed_buf, signed_size);
    b[100] ^= 0xFF;
    check_eq(neb_verify_nba(b, signed_size), NEB_VERIFY_TAMPERED,
             "image byte flipped -> TAMPERED");
    free(b);

    b = clone_n(signed_buf, signed_size);
    poke_u32(b, IMG_TOTAL + 0x9C, 0);
    check_eq(neb_verify_nba(b, signed_size), NEB_VERIFY_BAD_COMMIT,
             "commit marker destroyed -> BAD_COMMIT");
    free(b);

    b = clone_n(signed_buf, signed_size);
    poke_u32(b, IMG_TOTAL + 0x00, 99);
    check_eq(neb_verify_nba(b, signed_size), NEB_VERIFY_BAD_ALGORITHM,
             "algorithm swapped -> BAD_ALGORITHM");
    free(b);

    b = clone_n(signed_buf, signed_size);
    b[IMG_TOTAL + 0x20] ^= 0x01;
    check_eq(neb_verify_nba(b, signed_size), NEB_VERIFY_TAMPERED,
             "recorded hash flipped -> TAMPERED");
    free(b);

    b = clone_n(signed_buf, signed_size);
    b[IMG_TOTAL + 0x40] ^= 0x01;
    check_eq(neb_verify_nba(b, signed_size), NEB_VERIFY_BAD_SIGNATURE,
             "signature flipped -> BAD_SIGNATURE");
    free(b);

    b = malloc(signed_size + 4);
    if (b == NULL) {
        printf("FATAL: out of memory\n");
        exit(2);
    }
    memcpy(b, signed_buf, signed_size);
    memset(b + signed_size, 0, 4);
    check_eq(neb_verify_nba(b, signed_size + 4), NEB_VERIFY_BAD_COMMIT,
             "junk appended after the trailer -> BAD_COMMIT");
    free(b);

    /* --- foreign key signing --- */
    other_key_path(path, sizeof(path), "nbt", "priv.pem");
    if (neb_pem_load_privkey(path, foreign_priv) != 0) {
        check(0, "load .nbt private key for the foreign-key case");
    } else {
        b = malloc(IMG_TOTAL + NBA_SIG_BLOCK);
        if (b == NULL) {
            printf("FATAL: out of memory\n");
            exit(2);
        }
        memcpy(b, img, IMG_TOTAL);
        check(sign_with(b, IMG_TOTAL, foreign_priv) ==
                  IMG_TOTAL + NBA_SIG_BLOCK,
              "foreign-key sign succeeds");
        check_eq(neb_verify_nba(b, IMG_TOTAL + NBA_SIG_BLOCK),
                 NEB_VERIFY_BAD_SIGNATURE,
                 "foreign-key signed file -> BAD_SIGNATURE vs anchor");
        free(b);
    }

    /* --- cross-format: the .nbm verifier refuses .nba signatures --- */
    check_eq(neb_verify_nbm(signed_buf, signed_size),
             NEB_VERIFY_BAD_SIGNATURE,
             ".nbm verifier refuses an .nba-signed file");

    /* --- in-process validation of the signed split contract --- */
    check_eq((size_t)((const NBA_HEADER *)signed_buf)->total_size +
                 NBA_SIG_BLOCK, signed_size,
             "on disk: signed file is exactly total_size + 160");
    reason = NULL;
    check_eq(nba_validate(signed_buf, signed_size, &reason),
             NBA_ERROR_SIZE_MISMATCH,
             "nba_validate on the FULL signed file demands the split");

    free(signed_buf);
    free(img);
}


/* ============================================================
 * Part B: mknba
 * ============================================================ */

static void
setup_mini_input(const char *video_path)
{
    char command[1024];
    snprintf(command,sizeof(command),
        "ffmpeg -v error -f lavfi -i color=c=black:s=64x48:r=30 -frames:v 4 -pix_fmt yuv420p -y '%s'",
        video_path);
    if(system(command)!=0) {
        printf("FATAL: ffmpeg could not create the MP4 test fixture\n");
        exit(2);
    }
}

static void
test_mknba_tool(void)
{
    char video[512];
    char gen[512];
    char gen2[512];
    char mini_out[512];
    char metadata[600];
    char regen[512];
    char mismatch[512];
    char missing[512];
    char missing_dir[512];
    char never[512];
    char tool[512];

    tmp_path(video, sizeof(video), "video.mp4");
    tmp_path(gen, sizeof(gen), "gen.nba");
    tmp_path(gen2, sizeof(gen2), "gen2.nba");
    tmp_path(mini_out, sizeof(mini_out), "mini.nba");
    tmp_path(metadata, sizeof(metadata), "frames/video/metadata.ini");
    tmp_path(regen, sizeof(regen), "regen.nba");
    tmp_path(mismatch, sizeof(mismatch), "mismatch.nba");
    tmp_path(missing, sizeof(missing), "does_not_exist.nba");
    tmp_path(missing_dir, sizeof(missing_dir), "does_not_exist");
    tmp_path(never, sizeof(never), "never.nba");
    tool_path(tool, sizeof(tool), "mknba");

    setup_mini_input(video);

    /* Build an unsigned fixture consumed by signing, verification and view tests. */
    {
        char *a[12] = {0}; a[0]=tool; a[1]=video; a[2]=gen; a[3]="--verify";
        run_expect(a,0,"Source validated: 4 frames @ 30 FPS","nba build extracts MP4 and creates metadata");
    }
    check(copy_file(gen,gen2),"copy unsigned MP4 build fixture");
    check(access(metadata,F_OK)==0,"per-video metadata.ini was created");

    /* Missing metadata is regenerated from the MP4; inconsistent metadata is rejected. */
    unlink(metadata);
    {
        char *a[12]={0}; a[0]=tool; a[1]=video; a[2]=regen;
        run_expect(a,0,"Created","missing metadata is regenerated from MP4");
    }
    {
        static const char bad_ini[]="source = video.mp4\nframe_count = 5\nfps = 30\n";
        write_bytes(metadata,bad_ini,sizeof(bad_ini)-1);
        char *a[12]={0}; a[0]=tool; a[1]=video; a[2]=mismatch;
        run_expect(a,1,"metadata/video mismatch","metadata frame count mismatch is rejected");
        static const char good_ini[]="source = video.mp4\nframe_count = 4\nfps = 30\n";
        write_bytes(metadata,good_ini,sizeof(good_ini)-1);
    }

    /* Full MP4 encode with structural self-check. */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = video;
        a[2] = mini_out;
        a[3] = "--keyframe-interval";
        a[4] = "2";
        a[5] = "--tile-size";
        a[6] = "16";
        a[7] = "--verify";
        run_expect(a, 0, "Validation PASSED", "nba build encodes 4 MP4 frames");
    }

    /* file-mode --verify */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--verify";
        a[2] = mini_out;
        run_expect(a, 0, "Validation PASSED", "mknba --verify accepts output");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--verify";
        a[2] = missing;
        run_expect(a, 1, NULL, "mknba --verify missing file fails");
    }

    /* --info */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--info";
        a[2] = mini_out;
        run_expect(a, 0, "File Information", "mknba --info output");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--info";
        run_expect(a, 0, "requires a file path", "mknba --info without file");
    }

    /* usage / help / error paths */
    {
        char *a[12] = {0};
        a[0] = tool;
        run_expect(a, 1, "required", "mknba without arguments shows usage");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--help";
        run_expect(a, 0, "Nebulon Boot Animation Builder", "mknba --help");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = missing_dir;
        a[2] = never;
        run_expect(a, 1, "MP4 input does not exist",
                   "nba build on a missing MP4 fails");
    }
}


/* ============================================================
 * Part B: nba-sign
 * ============================================================ */

static void
test_sign_tool(void)
{
    char gen[512];
    char gen2[512];
    char mini_out[512];
    char priv[512];
    char src[512];
    char out[512];
    char wrong[512];
    char tamped[512];
    char foreign[512];
    char nbt_priv_path[512];
    char kg[600];
    char kg_priv[640];
    char kg_pub[640];
    char tool[512];
    uint8_t *data;
    size_t size = 0;
    size_t orig_size = 0;
    struct stat st;

    tmp_path(gen, sizeof(gen), "gen.nba");
    tmp_path(gen2, sizeof(gen2), "gen2.nba");
    tmp_path(mini_out, sizeof(mini_out), "mini.nba");
    tmp_path(src, sizeof(src), "sign_src.nba");
    tmp_path(out, sizeof(out), "signed_out.nba");
    tmp_path(wrong, sizeof(wrong), "wrong.nbm");
    tmp_path(tamped, sizeof(tamped), "tampered.nba");
    tmp_path(foreign, sizeof(foreign), "foreign.nba");
    key_path(priv, sizeof(priv), "signing.priv.pem");
    tool_path(tool, sizeof(tool), "nba-sign");

    /* --- parse gates --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        run_expect(a, 1, "-in <file.nba> is required",
                   "nba-sign without arguments");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = gen;
        run_expect(a, 1, "-key <privkey.pem> is required",
                   "nba-sign without a key");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = gen;
        a[3] = "-key";
        a[4] = priv;
        a[5] = "--bogus";
        run_expect(a, 1, "unknown option", "nba-sign unknown option");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = gen;
        a[3] = "-keygen";
        a[4] = "/tmp/nbakeygen_should_not_run";
        run_expect(a, 1, "cannot be combined",
                   "-keygen cannot be combined with -in");
    }

    /* --- -out leaves the source unsigned --- */
    copy_file(gen, src);
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = src;
        a[3] = "-out";
        a[4] = out;
        a[5] = "-key";
        a[6] = priv;
        run_expect(a, 0, "key_id:", "nba-sign -out writes a signed copy");
    }
    data = read_bytes(src, &size);
    check(data != NULL, "source file readable after -out");
    if (data != NULL) {
        free(data);
    }
    orig_size = 0;
    data = read_bytes(gen, &orig_size);
    if (data != NULL) {
        check(size == orig_size, "-out leaves the source untouched");
        free(data);
    }
    data = read_bytes(out, &size);
    if (data != NULL && orig_size != 0) {
        check(size == orig_size + NBA_SIG_BLOCK,
              "-out adds exactly the 160-byte trailer");
        free(data);
    } else if (data != NULL) {
        free(data);
    }

    /* --- sign in place, then re-sign is idempotent --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = gen;
        a[3] = "-key";
        a[4] = priv;
        run_expect(a, 0, "key_id:", "nba-sign signs in place");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = gen;
        a[3] = "-key";
        a[4] = priv;
        run_expect(a, 0, "re-sign: replacing existing",
                   "nba-sign re-sign is idempotent");
    }

    /* --- sign the mknba-encoded animation (full encoder chain) --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = mini_out;
        a[3] = "-key";
        a[4] = priv;
        run_expect(a, 0, "key_id:", "nba-sign signs mknba output");
    }

    /* --- wrong extension gate --- */
    copy_file(gen, wrong);
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = wrong;
        a[3] = "-key";
        a[4] = priv;
        run_expect(a, 1, "is not a .nba file", "nba-sign refuses .nbm input");
    }

    /* --- refuse to re-sign a modified image --- */
    copy_file(gen, tamped);
    data = read_bytes(tamped, &size);
    if (data == NULL || size < 120) {
        check(0, "read tamper fixture");
    } else {
        data[100] ^= 0xFF;
        write_bytes(tamped, data, size);
        free(data);
    }
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = tamped;
        a[3] = "-key";
        a[4] = priv;
        run_expect(a, 1, "modified after signing",
                   "tampered signed file cannot be re-signed");
    }

    /* --- sign with a foreign (.nbt) key --- */
    copy_file(gen2, foreign);
    other_key_path(nbt_priv_path, sizeof(nbt_priv_path), "nbt", "priv.pem");
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "-in";
        a[2] = foreign;
        a[3] = "-key";
        a[4] = nbt_priv_path;
        run_expect(a, 0, "key_id:", "nba-sign accepts any valid Ed25519 key");
    }

    /* --- -keygen writes the pair with a 0600 private key --- */
    {
        char kdir[512];
        char *a[12] = {0};

        tmp_path(kdir, sizeof(kdir), "keygen");
        make_dir(kdir);
        snprintf(kg, sizeof(kg), "%s/signing", kdir);
        snprintf(kg_priv, sizeof(kg_priv), "%s.priv.pem", kg);
        snprintf(kg_pub, sizeof(kg_pub), "%s.pub.pem", kg);
        a[0] = tool;
        a[1] = "-keygen";
        a[2] = kg;
        run_expect(a, 0, "generated ed25519 key pair", "nba-sign -keygen");

        check(access(kg_priv, F_OK) == 0, "keygen wrote the private PEM");
        check(access(kg_pub, F_OK) == 0, "keygen wrote the public PEM");
        if (stat(kg_priv, &st) == 0) {
            check_eq(st.st_mode & 07777, 0600,
                     "generated private key has mode 0600");
        } else {
            check(0, "stat generated private key");
        }
    }
}


/* ============================================================
 * Part B: nba-verify
 * ============================================================ */

static void
test_verify_tool(void)
{
    char gen[512];
    char gen2[512];
    char mini_out[512];
    char foreign[512];
    char tamped[512];
    char wrong[512];
    char garbage[512];
    char tiny[512];
    char truncated[512];
    char nba_pub_path[512];
    char nbt_pub_path[512];
    char tool[512];
    uint8_t *data;
    size_t size = 0;

    tmp_path(gen, sizeof(gen), "gen.nba");
    tmp_path(gen2, sizeof(gen2), "gen2.nba");
    tmp_path(mini_out, sizeof(mini_out), "mini.nba");
    tmp_path(foreign, sizeof(foreign), "foreign.nba");
    tmp_path(tamped, sizeof(tamped), "tampered.nba");
    tmp_path(wrong, sizeof(wrong), "wrong.nbm");
    tmp_path(garbage, sizeof(garbage), "garbage.nba");
    tmp_path(tiny, sizeof(tiny), "tiny.nba");
    tmp_path(truncated, sizeof(truncated), "truncated.nba");
    key_path(nba_pub_path, sizeof(nba_pub_path), "signing.pub.pem");
    other_key_path(nbt_pub_path, sizeof(nbt_pub_path), "nbt", "pub.pem");
    tool_path(tool, sizeof(tool), "nba-verify");

    /* --- boot-anchor pass --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen;
        run_expect(a, 0, "result:  PASS",
                   "signed fixture passes the boot verifier");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = mini_out;
        run_expect(a, 0, "result:  PASS",
                   "signed mknba output passes the boot verifier");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen;
        a[2] = "-v";
        run_expect(a, 0, "whole image", "nba-verify -v describes the region");
    }

    /* --- explicit-key mode --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen;
        a[2] = "-key";
        a[3] = nba_pub_path;
        run_expect(a, 0, "result:  PASS",
                   "own public key accepts the signature");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = foreign;
        a[2] = "-key";
        a[3] = nbt_pub_path;
        run_expect(a, 0, "result:  PASS",
                   "explicit .nbt key accepts its own signature");
    }

    /* --- failure paths --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen2;
        run_expect(a, 1, "result:  FAIL",
                   "unsigned fixture fails the boot verifier");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = tamped;
        run_expect(a, 1, "Data tampered", "tampered fixture fails");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = foreign;
        run_expect(a, 1, "result:  FAIL",
                   "foreign-key signature fails the boot anchor");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen;
        a[2] = "-key";
        a[3] = nbt_pub_path;
        run_expect(a, 1, "result:  FAIL",
                   "foreign public key rejects own signature");
    }

    /* --- exit code 2: usage and I/O --- */
    {
        char *a[12] = {0};
        a[0] = tool;
        run_expect(a, 2, "no .nba file given", "nba-verify without a file");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = wrong;
        run_expect(a, 2, "is not a .nba file", "wrong extension -> 2");
    }

    /* >= 48 bytes of wrong magic: the magic gate */
    data = malloc(100);
    if (data != NULL) {
        memset(data, 'X', 100);
        write_bytes(garbage, data, 100);
        free(data);
    }
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = garbage;
        run_expect(a, 2, "is not an NBA image", "garbage magic -> 2");
    }

    /* < 48 bytes: the size gate */
    write_bytes(tiny, "not an nba file", 14);
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = tiny;
        run_expect(a, 2, "too small to be an NBA file", "tiny file -> 2");
    }

    /* signed file missing its last bytes: geometry gate */
    data = read_bytes(gen, &size);
    if (data == NULL || size < 220) {
        check(0, "read signed fixture for truncation");
    } else {
        write_bytes(truncated, data, size - 50);
        free(data);
    }
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = truncated;
        run_expect(a, 2, "structurally broken", "truncated file -> 2");
    }
}


/* ============================================================
 * Part B: nba-view
 * ============================================================ */

static void
test_view_tool(void)
{
    char gen[512];
    char gen2[512];
    char garbage[512];
    char tool[512];

    tmp_path(gen, sizeof(gen), "gen.nba");
    tmp_path(gen2, sizeof(gen2), "gen2.nba");
    tmp_path(garbage, sizeof(garbage), "garbage.nba");
    tool_path(tool, sizeof(tool), "nba-view");

    /* default view: signature status */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen;
        run_expect(a, 0, "NEB_SIG_BLOCK key_id=",
                   "view shows the trailer of a signed file");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = gen2;
        run_expect(a, 0, "no - run nba-sign",
                   "view flags an unsigned file");
    }

    /* --raw: header + frame index dump */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--raw";
        a[2] = gen;
        run_expect(a, 0, "FRAME INDEX", "view --raw dumps the index");
    }

    /* --json */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--json";
        a[2] = gen;
        run_expect(a, 0, "\"signed\": true", "view --json reports signed");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--json";
        a[2] = gen2;
        run_expect(a, 0, "\"signed\": false", "view --json reports unsigned");
    }

    /* modes and usage */
    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--raw";
        a[2] = "--json";
        a[3] = gen;
        run_expect(a, 1, "exclusive", "view rejects --raw with --json");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        run_expect(a, 1, "no .nba file given", "view without a file");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = garbage;
        run_expect(a, 1, "not a valid NBA image", "view rejects garbage");
    }

    {
        char *a[12] = {0};
        a[0] = tool;
        a[1] = "--help";
        run_expect(a, 0, "(nba view)", "view --help");
    }
}


/*
 * Playback controls are library state, not host CLI commands.
 */
static void
test_playback_controls(void)
{
    nba_play();
    check_eq((unsigned)nba_is_paused(), 0, "nba_play leaves playback running");
    check_eq(nba_pause(2), NBA_SUCCESS, "nba_pause accepts a frame number");
    check_eq((unsigned)nba_pause_checkpoint(0), 0, "pause not before target");
    check_eq((unsigned)nba_pause_checkpoint(1), 0, "pause remains armed");
    check_eq((unsigned)nba_pause_checkpoint(2), 1, "pause triggers at target");
    check_eq((unsigned)nba_is_paused(), 1, "paused state is observable");
    check_eq((unsigned)nba_pause_checkpoint(3), 1, "pause persists");
    nba_play();
    check_eq((unsigned)nba_is_paused(), 0, "nba_play resumes playback");
    check_eq((unsigned)nba_pause_checkpoint(3), 0, "resume stays running");
    check_eq(nba_pause(0), NBA_SUCCESS, "frame zero is a valid target");
    check_eq((unsigned)nba_pause_checkpoint(0), 1, "frame-zero pause triggers");
    nba_play();
    check_eq((unsigned)nba_is_paused(), 0, "play clears frame-zero pause");
}

static void
test_blake2b_vectors(void)
{
    static const uint8_t empty_expected[32] = {
        0x0e,0x57,0x51,0xc0,0x26,0xe5,0x43,0xb2,
        0xe8,0xab,0x2e,0xb0,0x60,0x99,0xda,0xa1,
        0xd1,0xe5,0xdf,0x47,0x77,0x8f,0x77,0x87,
        0xfa,0xab,0x45,0xcd,0xf1,0x2f,0xe3,0xa8
    };
    static const uint8_t abc_expected[32] = {
        0xbd,0xdd,0x81,0x3c,0x63,0x42,0x39,0x72,
        0x31,0x71,0xef,0x3f,0xee,0x98,0x57,0x9b,
        0x94,0x96,0x4e,0x3b,0xb1,0xcb,0x3e,0x42,
        0x72,0x62,0xc8,0xc0,0x68,0xd5,0x23,0x19
    };
    uint8_t digest[32];
    nba_blake2b_256(NULL, 0, digest);
    check(memcmp(digest, empty_expected, sizeof(digest)) == 0,
          "BLAKE2b-256 empty vector");
    nba_blake2b_256((const uint8_t *)"abc", 3, digest);
    check(memcmp(digest, abc_expected, sizeof(digest)) == 0,
          "BLAKE2b-256 abc vector");
}

static void
test_blake2b_batch(void)
{
    uint8_t payloads[4][1537];
    const uint8_t *inputs[4] = {
        payloads[0], payloads[1], payloads[2], payloads[3]
    };
    size_t lengths[4] = { 0, 127, 128, 1537 };
    uint8_t batch[4][32], scalar[32];

    for (unsigned lane = 0; lane < 4; ++lane) {
        for (size_t i = 0; i < sizeof(payloads[lane]); ++i)
            payloads[lane][i] = (uint8_t)(i * (lane + 13U) + lane * 29U);
    }

    check_eq(nba_blake2b_256x4(inputs, lengths, batch), 0,
             "four-way BLAKE2b accepts mixed and empty frame lengths");
    for (unsigned lane = 0; lane < 4; ++lane) {
        nba_blake2b_256(inputs[lane], lengths[lane], scalar);
        check(memcmp(batch[lane], scalar, sizeof(scalar)) == 0,
              "four-way BLAKE2b matches scalar digest");
    }

    lengths[0] = 1;
    lengths[1] = 129;
    lengths[2] = 256;
    lengths[3] = 1536;
    check_eq(nba_blake2b_256x4(inputs, lengths, batch), 0,
             "four-way BLAKE2b accepts full and partial final blocks");
    for (unsigned lane = 0; lane < 4; ++lane) {
        nba_blake2b_256(inputs[lane], lengths[lane], scalar);
        check(memcmp(batch[lane], scalar, sizeof(scalar)) == 0,
              "four-way BLAKE2b boundary digest matches scalar");
    }
}

static void
test_blake2s_vectors(void)
{
    static const uint8_t empty_expected[32] = {
        0x69,0x21,0x7a,0x30,0x79,0x90,0x80,0x94,
        0xe1,0x11,0x21,0xd0,0x42,0x35,0x4a,0x7c,
        0x1f,0x55,0xb6,0x48,0x2c,0xa1,0xa5,0x1e,
        0x1b,0x25,0x0d,0xfd,0x1e,0xd0,0xee,0xf9
    };
    static const uint8_t abc_expected[32] = {
        0x50,0x8c,0x5e,0x8c,0x32,0x7c,0x14,0xe2,
        0xe1,0xa7,0x2b,0xa3,0x4e,0xeb,0x45,0x2f,
        0x37,0x45,0x8b,0x20,0x9e,0xd6,0x3a,0x29,
        0x4d,0x99,0x9b,0x4c,0x86,0x67,0x59,0x82
    };
    uint8_t digest[32];
    nba_blake2s_256(NULL, 0, digest);
    check(memcmp(digest, empty_expected, sizeof(digest)) == 0,
          "BLAKE2s-256 empty vector");
    nba_blake2s_256((const uint8_t *)"abc", 3, digest);
    check(memcmp(digest, abc_expected, sizeof(digest)) == 0,
          "BLAKE2s-256 abc vector");

    {
        uint8_t payloads[4][1025];
        const uint8_t *inputs[4] = { NULL, payloads[1], payloads[2], payloads[3] };
        size_t lengths[4] = { 0, 63, 64, 1025 };
        uint8_t batch[4][32], scalar[32];
        for (unsigned lane = 1; lane < 4; ++lane)
            for (size_t i = 0; i < lengths[lane]; ++i)
                payloads[lane][i] = (uint8_t)(i * (lane + 11U) + lane);
        check_eq(nba_blake2s_256x4(inputs, lengths, batch), 0,
                 "four-way BLAKE2s accepts mixed frame lengths");
        for (unsigned lane = 0; lane < 4; ++lane) {
            nba_blake2s_256(inputs[lane], lengths[lane], scalar);
            check(memcmp(batch[lane], scalar, sizeof(scalar)) == 0,
                  "four-way BLAKE2s matches scalar digest");
        }
        lengths[0] = 1; lengths[1] = 65;
        lengths[2] = 128; lengths[3] = 129;
        inputs[0] = payloads[0];
        for (unsigned lane = 0; lane < 4; ++lane)
            for (size_t i = 0; i < lengths[lane]; ++i)
                payloads[lane][i] = (uint8_t)(i * (lane + 7U) + 3U);
        check_eq(nba_blake2s_256x4(inputs, lengths, batch), 0,
                 "four-way BLAKE2s accepts partial and full final blocks");
        for (unsigned lane = 0; lane < 4; ++lane) {
            nba_blake2s_256(inputs[lane], lengths[lane], scalar);
            check(memcmp(batch[lane], scalar, sizeof(scalar)) == 0,
                  "four-way BLAKE2s boundary digest matches scalar");
        }
    }
}

/*
 * Signed manifest contract: metadata and structure are authenticated
 * before playback; frame bytes are checked independently on demand.
 */
static void
test_manifest_contract(void)
{
    uint8_t *image;
    uint8_t *manifest;
    uint8_t *signed_manifest;
    size_t image_size = 0;
    size_t body_size = 0;
    size_t signed_size;
    NEB_SIG_BLOCK block;
    const NBA_HEADER *hdr;

    image = build_image(&image_size);
    hdr = (const NBA_HEADER *)image;
    check_eq(nba_manifest_size(hdr->frame_count, &body_size), 0,
             "manifest size accepts valid frame count");
    manifest = malloc(body_size);
    signed_manifest = malloc(body_size + NBA_MANIFEST_SIG_SIZE);
    check(manifest != NULL && signed_manifest != NULL,
          "manifest fixture allocations succeed");
    if (manifest == NULL || signed_manifest == NULL) {
        free(image);
        free(manifest);
        free(signed_manifest);
        return;
    }

    check_eq(nba_manifest_build(image, image_size, manifest, body_size), 0,
             "manifest builder accepts valid NBA2 image");
    memset(&block, 0, sizeof(block));
    check_eq(neb_sign_data(manifest, body_size, g_priv, sizeof(g_priv),
                           1, 1, 0, 0, &block), 0,
             "manifest signs with dedicated NBA key");
    memcpy(signed_manifest, manifest, body_size);
    memcpy(signed_manifest + body_size, &block, sizeof(block));
    signed_size = body_size + sizeof(block);

    check_eq(nba_manifest_verify_header(image, image_size,
                                        signed_manifest, signed_size), 0,
             "signed manifest authenticates image structure");
    check_eq(nba_manifest_verify_frame(image, image_size,
                                       signed_manifest, signed_size, 0), 0,
             "frame zero hash verifies");
    check_eq(nba_manifest_verify_frame(image, image_size,
                                       signed_manifest, signed_size, 1), 0,
             "frame one hash verifies");
    check_eq(nba_manifest_verify_frames(image, image_size,
                                        signed_manifest, signed_size, 0, 2), 0,
             "four-way manifest verifier authenticates a two-frame batch");

    image[IMG_DATA_OFF + 2 + NBA_RECT_HEADER_SIZE] ^= 0x01;
    check(nba_manifest_verify_frame(image, image_size,
                                    signed_manifest, signed_size, 0) != 0,
          "modified frame is rejected before decode");
    check(nba_manifest_verify_frames(image, image_size,
                                     signed_manifest, signed_size, 0, 2) != 0,
          "four-way manifest verifier rejects a modified frame before decode");
    image[IMG_DATA_OFF + 2 + NBA_RECT_HEADER_SIZE] ^= 0x01;

    image[0] ^= 0x01;
    check(nba_manifest_verify_header(image, image_size,
                                     signed_manifest, signed_size) != 0,
          "modified NBA header/index structure is rejected");
    image[0] ^= 0x01;

    signed_manifest[NBA_MANIFEST_HEADER_SIZE] ^= 0x01;
    check(nba_manifest_verify_header(image, image_size,
                                     signed_manifest, signed_size) != 0,
          "modified manifest hash table invalidates signature");

    free(signed_manifest);
    free(manifest);
    free(image);
}

/* ============================================================
 * main
 * ============================================================ */

int
main(void)
{
    /* Boot signature verification requires an explicit trusted clock. */
    neb_verify_set_time((uint64_t)time(NULL));
    tmp_setup();

    if (!load_nba_keys()) {
        printf("FATAL: cannot load the .nba key pair from %s\n",
               NBA_SECKEYDIR);
        tmp_cleanup();
        return 2;
    }

    /* Part A */
    test_format_constants();
    test_error_strings();
    test_validate();
    test_playback_controls();
    test_signature_contract();
    test_manifest_contract();
    test_blake2s_vectors();
    test_blake2b_vectors();
    test_blake2b_batch();

    /* Part B (order matters: later tools consume earlier fixtures) */
    test_mknba_tool();
    test_sign_tool();
    test_verify_tool();
    test_view_tool();

    printf("\nNBA master suite: %d checks, %d failures\n",
           g_checks, g_failures);

    tmp_cleanup();
    return (g_failures == 0) ? 0 : 1;
}
