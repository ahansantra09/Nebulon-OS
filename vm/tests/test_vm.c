/*
 * test_vm.c - master test suite for the VM module (disk image +
 * FAT32 writer + deferred job queue).
 *
 * Runs entirely against temporary images and an isolated temporary
 * queue directory; it never touches the host's real disks and never
 * touches the repository's VM/Nebulon.img.  Tool child processes
 * are driven through env NEBVM_QUEUE_DIR / NEBVM_IMAGE.
 *
 * Build: make -C vm test   ->  tests/test_vm
 */

#include "vmimg.h"
#include "vmfat.h"
#include "vmcrc32.h"
#include "job.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>

#include <openssl/evp.h>

static int read_at(int fd, void *buf, size_t len, uint64_t off);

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

#ifndef VM_BINDIR
#define VM_BINDIR "."
#endif

#define MKVMIMG (VM_BINDIR "/mkvmimg")
#define JOB_BIN (VM_BINDIR "/job")

static char g_tmpdir[512];
static char g_queue[600];
static char g_image[600];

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

/* Cheap whole-image fingerprint: stat fields plus SHA-256 over the
 * GPT area, the start of EFI, and both ends of SYSTEM.  Hashing the
 * full 26.8 GB sparse file would only measure hole-reading speed. */
static int
image_fingerprint(const char *path, char hex[65])
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    uint8_t chunk[1024 * 1024];
    EVP_MD_CTX *ctx;
    unsigned char digest[32];
    unsigned int dlen = 0;
    unsigned int i;

    if (fd < 0 || fstat(fd, &st) != 0)
    {
        if (fd >= 0)
        {
            close(fd);
        }
        return -1;
    }
    ctx = EVP_MD_CTX_new();
    if (ctx == NULL || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1)
    {
        close(fd);
        return -1;
    }
    /* stat identity */
    {
        char meta[128];

        snprintf(meta, sizeof(meta), "%lld:%llu:%llu",
                 (long long)st.st_size,
                 (unsigned long long)st.st_blocks,
                 (unsigned long long)st.st_mtim.tv_sec);
        EVP_DigestUpdate(ctx, meta, strlen(meta));
    }
    /* GPT area (first MiB) */
    if (read_at(fd, chunk, sizeof(chunk), 0) != 0)
    {
        EVP_MD_CTX_free(ctx);
        close(fd);
        return -1;
    }
    EVP_DigestUpdate(ctx, chunk, sizeof(chunk));
    /* EFI start (1 MiB) */
    if (read_at(fd, chunk, sizeof(chunk),
                VMIMG_EFI_START * VMIMG_SECTOR) != 0)
    {
        EVP_MD_CTX_free(ctx);
        close(fd);
        return -1;
    }
    EVP_DigestUpdate(ctx, chunk, sizeof(chunk));
    /* SYSTEM first + last MiB (must stay zeros) */
    if (read_at(fd, chunk, sizeof(chunk),
                VMIMG_SYS_START * VMIMG_SECTOR) != 0)
    {
        EVP_MD_CTX_free(ctx);
        close(fd);
        return -1;
    }
    EVP_DigestUpdate(ctx, chunk, sizeof(chunk));
    if (read_at(fd, chunk, sizeof(chunk),
                (VMIMG_SYS_START + VMIMG_SYS_SIZE) * VMIMG_SECTOR -
                sizeof(chunk)) != 0)
    {
        EVP_MD_CTX_free(ctx);
        close(fd);
        return -1;
    }
    EVP_DigestUpdate(ctx, chunk, sizeof(chunk));

    if (EVP_DigestFinal_ex(ctx, digest, &dlen) != 1 || dlen != 32)
    {
        EVP_MD_CTX_free(ctx);
        close(fd);
        return -1;
    }
    for (i = 0; i < 32; i++)
    {
        snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    }
    hex[64] = '\0';
    EVP_MD_CTX_free(ctx);
    close(fd);
    return 0;
}

/* ---------------- image helpers ---------------- */

static int
read_at(int fd, void *buf, size_t len, uint64_t off)
{
    uint8_t *p = buf;
    size_t done = 0;

    while (done < len)
    {
        ssize_t r = pread(fd, p + done, len - done, (off_t)(off + done));

        if (r <= 0)
        {
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

static int
write_at(int fd, const void *buf, size_t len, uint64_t off)
{
    const uint8_t *p = buf;
    size_t done = 0;

    while (done < len)
    {
        ssize_t r = pwrite(fd, p + done, len - done, (off_t)(off + done));

        if (r <= 0)
        {
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

/* Is the SYSTEM partition still all zeros (first + last MiB)? */
static int
system_is_unformatted(int fd)
{
    uint8_t *buf = malloc(1024 * 1024);
    uint64_t sys_start = VMIMG_SYS_START * VMIMG_SECTOR;
    uint64_t sys_end = (VMIMG_SYS_START + VMIMG_SYS_SIZE) * VMIMG_SECTOR;
    size_t i;
    int zero = 1;

    if (buf == NULL)
    {
        return 0;
    }
    if (read_at(fd, buf, 1024 * 1024, sys_start) != 0 ||
        read_at(fd, buf, 1024 * 1024, sys_end - 1024 * 1024) != 0)
    {
        free(buf);
        return 0;
    }
    for (i = 0; i < 1024 * 1024; i++)
    {
        if (buf[i] != 0)
        {
            zero = 0;
            break;
        }
    }
    free(buf);
    return zero;
}

/* Is the EFI volume root still empty (first root entry == 0x00)? */
static int
efi_root_is_empty(int fd)
{
    VMIMAGE_INFO info;
    char err[128];
    uint8_t sec[512];

    if (vmimg_info(g_image, &info, err, sizeof(err)) != 0)
    {
        return 0;
    }
    /* data_start = reserved(32) + 2*fatsz; read fatsz from boot */
    {
        uint8_t boot[512];
        uint32_t reserved;
        uint32_t fatsz;
        uint64_t part = VMIMG_EFI_START * VMIMG_SECTOR;

        if (read_at(fd, boot, 512, part) != 0)
        {
            return 0;
        }
        reserved = (uint32_t)boot[14] | ((uint32_t)boot[15] << 8);
        fatsz = (uint32_t)boot[36] | ((uint32_t)boot[37] << 8) |
                ((uint32_t)boot[38] << 16) | ((uint32_t)boot[39] << 24);
        if (read_at(fd, sec, 512,
                    part + (uint64_t)(reserved + 2 * fatsz) * 512) != 0)
        {
            return 0;
        }
    }
    return sec[0] == 0x00;
}

static int
efi_readback_equals(const char *dst, const uint8_t *want, size_t len)
{
    int fd = open(g_image, O_RDONLY);
    uint8_t *out = NULL;
    size_t out_len = 0;
    char err[128];
    int ok;

    if (fd < 0)
    {
        return 0;
    }
    if (vmfat_read_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                        VMIMG_EFI_SIZE * VMIMG_SECTOR,
                        dst, &out, &out_len, err, sizeof(err)) != 0)
    {
        close(fd);
        return 0;
    }
    ok = (out_len == len) && (len == 0 || memcmp(out, want, len) == 0);
    free(out);
    close(fd);
    return ok;
}

static int
efi_file_absent(const char *dst)
{
    int fd = open(g_image, O_RDONLY);
    uint8_t *out = NULL;
    size_t out_len = 0;
    char err[128];
    int absent;

    if (fd < 0)
    {
        return 0;
    }
    absent = (vmfat_read_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                              VMIMG_EFI_SIZE * VMIMG_SECTOR,
                              dst, &out, &out_len,
                              err, sizeof(err)) != 0);
    free(out);
    close(fd);
    return absent;
}

/* ---------------- file helpers ---------------- */

static void
write_file(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");

    if (f != NULL)
    {
        fputs(content, f);
        fclose(f);
    }
}

static void
append_file(const char *path, const char *content)
{
    FILE *f = fopen(path, "ab");

    if (f != NULL)
    {
        fputs(content, f);
        fclose(f);
    }
}

static int
queue_job(const char *force, const char *src, const char *part,
          const char *dst, char *out, size_t outsz)
{
    if (force != NULL)
    {
        return run(NULL, out, outsz, JOB_BIN, "queue", force, src, part,
                   dst, NULL);
    }
    return run(NULL, out, outsz, JOB_BIN, "queue", src, part, dst, NULL);
}

/* ---------------- sections ---------------- */

static void
section_crc32(void)
{
    printf("[crc32]\n");
    CHECK(vm_crc32("123456789", 9) == 0xCBF43926u,
          "crc32 known-answer '123456789' = 0xCBF43926");
    CHECK(vm_crc32("", 0) == 0u, "crc32 empty = 0");
}

static void
section_guids(void)
{
    char buf[37];

    printf("[guids]\n");
    vmimg_guid_str(VMIMG_GUID_ESP, buf);
    CHECK(strcmp(buf, "c12a7328-f81f-11d2-ba4b-00a0c93ec93b") == 0,
          "ESP type GUID decodes to the standard ESP value");
    vmimg_guid_str(VMIMG_GUID_SYSTEM, buf);
    CHECK(strcmp(buf, "ff7308c8-3d75-497f-b618-08948737d60b") == 0,
          "SYSTEM type GUID is the documented Nebulon GUID");
    CHECK(!vmimg_guid_eq(VMIMG_GUID_ESP, VMIMG_GUID_SYSTEM),
          "ESP and SYSTEM type GUIDs are distinct");
}

static void
section_geometry(void)
{
    printf("[geometry constants]\n");
    CHECK(VMIMG_TOTAL_BYTES == 26844611072ULL,
          "capacity constant = 26,844,611,072 bytes");
    CHECK(VMIMG_EFI_SIZE == 2097152ULL,
          "EFI = exactly 1 GiB (2,097,152 sectors)");
    CHECK(VMIMG_SYS_SIZE == 50331648ULL,
          "SYSTEM = exactly 24 GiB (50,331,648 sectors)");
    CHECK(VMIMG_EFI_START % 2048 == 0 && VMIMG_SYS_START % 2048 == 0,
          "both partitions 1 MiB aligned");
    CHECK(VMIMG_SYS_START == VMIMG_EFI_START + VMIMG_EFI_SIZE,
          "SYSTEM starts immediately after EFI");
    CHECK(VMIMG_TOTAL_SECTORS == VMIMG_SYS_START + VMIMG_SYS_SIZE + 33ull,
          "total = SYSTEM end + backup GPT (33 sectors)");
}

static void
section_paths(void)
{
    char out[512];
    char err[256];

    printf("[path validation]\n");
    CHECK(job_normalize_dst("EFI", "/EFI/Boot/a.nbm", out, sizeof(out),
                            err, sizeof(err)) == 0 &&
          strcmp(out, "/EFI/Boot/a.nbm") == 0,
          "plain absolute path accepted unchanged");
    CHECK(job_normalize_dst("EFI", "//EFI//Boot//a.nbm", out, sizeof(out),
                            err, sizeof(err)) == 0 &&
          strcmp(out, "/EFI/Boot/a.nbm") == 0,
          "duplicate slashes collapsed");
    CHECK(job_normalize_dst("EFI", "/EFI/Boot/a.nbm/", out, sizeof(out),
                            err, sizeof(err)) == 0 &&
          strcmp(out, "/EFI/Boot/a.nbm") == 0,
          "trailing slash stripped");
    CHECK(job_normalize_dst("EFI", "EFI/Boot", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "relative path rejected");
    CHECK(job_normalize_dst("EFI", "/../etc/passwd", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "leading traversal rejected");
    CHECK(job_normalize_dst("EFI", "/EFI/../../x", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "embedded traversal rejected");
    CHECK(job_normalize_dst("EFI", "/EFI/./x", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "'.' component rejected");
    CHECK(job_normalize_dst("BOOT", "/x/y", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "unknown partition id rejected");
    CHECK(job_normalize_dst("EFI", "/EFI/a:b", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "forbidden character rejected");
    CHECK(job_normalize_dst("EFI", "/", out, sizeof(out),
                            err, sizeof(err)) != 0,
          "partition root alone rejected (must name a file)");

    CHECK(vmfat_valid_path("/EFI/NEBULON/Boot/a.nbm", err,
                           sizeof(err)) == 0,
          "vmfat accepts a normal ESP path");
    CHECK(vmfat_valid_path("EFI/a", err, sizeof(err)) != 0,
          "vmfat rejects relative path");
    CHECK(vmfat_valid_path("/EFI/", err, sizeof(err)) != 0,
          "vmfat rejects trailing slash");
    CHECK(vmfat_valid_path("/EFI/x*Y", err, sizeof(err)) != 0,
          "vmfat rejects '*' (FAT-invalid character)");
}

static void
section_image(void)
{
    char out[4096];
    char err[256];
    struct stat st;
    int rc;
    int fd;
    VMIMAGE_INFO info;

    printf("[image create/verify]\n");
    rc = run(NULL, out, sizeof(out), MKVMIMG, "create", g_image, NULL);
    CHECK(rc == 0, "mkvmimg create succeeds");
    CHECK(stat(g_image, &st) == 0 &&
          (uint64_t)st.st_size == VMIMG_TOTAL_BYTES,
          "image capacity is exactly 26,844,611,072 bytes");
    CHECK(stat(g_image, &st) == 0 &&
          (uint64_t)st.st_blocks * 512 < 64ULL * 1024 * 1024,
          "image is sparse (< 64 MiB physically allocated)");

    rc = run(NULL, out, sizeof(out), MKVMIMG, "verify", g_image, NULL);
    CHECK(rc == 0 && strstr(out, "verify OK") != NULL,
          "mkvmimg verify passes on a fresh image");

    rc = run(NULL, out, sizeof(out), MKVMIMG, "info", g_image, NULL);
    CHECK(rc == 0 && strstr(out, "EFI") != NULL &&
          strstr(out, "SYSTEM") != NULL,
          "mkvmimg info lists EFI and SYSTEM");

    CHECK(vmimg_verify(g_image, err, sizeof(err)) == 0,
          "in-process vmimg_verify agrees");
    CHECK(vmimg_info(g_image, &info, err, sizeof(err)) == 0 &&
          info.part_count == 2,
          "exactly two partitions");
    CHECK(info.part_count == 2 &&
          vmimg_guid_eq(info.parts[0].type, VMIMG_GUID_ESP) &&
          info.parts[0].first_lba == VMIMG_EFI_START &&
          info.parts[0].size_sectors == VMIMG_EFI_SIZE,
          "EFI: ESP type GUID, 1 GiB at 1 MiB alignment");
    CHECK(info.part_count == 2 &&
          vmimg_guid_eq(info.parts[1].type, VMIMG_GUID_SYSTEM) &&
          info.parts[1].first_lba == VMIMG_SYS_START &&
          info.parts[1].size_sectors == VMIMG_SYS_SIZE,
          "SYSTEM: Nebulon type GUID, 24 GiB at 1 MiB alignment");

    fd = open(g_image, O_RDWR);
    CHECK(fd >= 0, "image opens for the empty/populated checks");
    if (fd >= 0)
    {
        CHECK(system_is_unformatted(fd),
              "SYSTEM stays unformatted after initialization");
        CHECK(efi_root_is_empty(fd),
              "initialization populates neither partition "
              "(EFI root is empty)");
        close(fd);
    }
}

static void
section_image_tamper(void)
{
    char out[4096];
    char path[700];
    char err[256];
    int fd;
    uint8_t b;
    int rc;

    printf("[image tamper detection]\n");
    snprintf(path, sizeof(path), "%s/tamper.img", g_tmpdir);
    rc = run(NULL, out, sizeof(out), MKVMIMG, "create", path, NULL);
    CHECK(rc == 0, "tamper-test image created");

    /* corrupt the primary GPT header signature */
    fd = open(path, O_RDWR);
    CHECK(fd >= 0, "tamper image opens");
    if (fd >= 0)
    {
        uint8_t orig = 0;

        CHECK(read_at(fd, &orig, 1, 1024 + 3) == 0, "byte captured");
        b = 'X';
        CHECK(write_at(fd, &b, 1, 1024 + 3) == 0 &&
              vmimg_verify(path, err, sizeof(err)) != 0,
              "corrupted GPT signature fails verification");
        CHECK(write_at(fd, &orig, 1, 1024 + 3) == 0 &&
              vmimg_verify(path, err, sizeof(err)) == 0,
              "restored image verifies again");
        close(fd);
    }

    /* write garbage into SYSTEM */
    fd = open(path, O_RDWR);
    if (fd >= 0)
    {
        b = 0xAA;
        CHECK(write_at(fd, &b, 1, VMIMG_SYS_START * VMIMG_SECTOR + 4096)
              == 0 &&
              vmimg_verify(path, err, sizeof(err)) != 0,
              "non-zero bytes in SYSTEM fail the unformatted check");
        b = 0;
        (void)write_at(fd, &b, 1,
                       VMIMG_SYS_START * VMIMG_SECTOR + 4096);
        CHECK(vmimg_verify(path, err, sizeof(err)) == 0,
              "SYSTEM restored to zeros verifies again");
        close(fd);
    }
}

static void
section_fat32(void)
{
    char err[256];
    int fd;
    const char *deep = "/EFI/A/B/C/D/deep-file.bin";
    const uint8_t payload[3000];

    printf("[fat32 writer]\n");
    memset((void *)payload, 0x5A, sizeof(payload));

    fd = open(g_image, O_RDWR);
    CHECK(fd >= 0, "image opens for FAT32 tests");
    if (fd < 0)
    {
        return;
    }
    CHECK(vmfat_probe(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                      VMIMG_EFI_SIZE * VMIMG_SECTOR,
                      err, sizeof(err)) == 0,
          "EFI region probes as FAT32");
    CHECK(vmfat_probe(fd, VMIMG_SYS_START * VMIMG_SECTOR,
                      VMIMG_SYS_SIZE * VMIMG_SECTOR,
                      err, sizeof(err)) != 0,
          "SYSTEM region does NOT probe as FAT32 (raw)");

    CHECK(vmfat_write_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                           VMIMG_EFI_SIZE * VMIMG_SECTOR,
                           deep, payload, sizeof(payload), 0,
                           err, sizeof(err)) == 0,
          "write file with 5 nested new directories");
    {
        uint8_t *out = NULL;
        size_t out_len = 0;

        CHECK(vmfat_read_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                              VMIMG_EFI_SIZE * VMIMG_SECTOR,
                              deep, &out, &out_len,
                              err, sizeof(err)) == 0 &&
              out_len == sizeof(payload) &&
              memcmp(out, payload, sizeof(payload)) == 0,
              "3000-byte file reads back identical "
              "(multi-cluster chain + LFN)");
        free(out);
    }

    CHECK(vmfat_write_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                           VMIMG_EFI_SIZE * VMIMG_SECTOR,
                           deep, payload, sizeof(payload), 0,
                           err, sizeof(err)) == 0,
          "rewriting identical content is idempotent");
    {
        const uint8_t other[] = "DIFFERENT-BYTES!";

        CHECK(vmfat_write_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                               VMIMG_EFI_SIZE * VMIMG_SECTOR,
                               deep, other, sizeof(other), 0,
                               err, sizeof(err)) != 0 &&
              strstr(err, "refusing") != NULL,
              "different content refused without overwrite");
        CHECK(vmfat_write_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                               VMIMG_EFI_SIZE * VMIMG_SECTOR,
                               deep, other, sizeof(other), 1,
                               err, sizeof(err)) == 0,
              "different content written with overwrite allowed");
        {
            uint8_t *out = NULL;
            size_t out_len = 0;

            CHECK(vmfat_read_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                                  VMIMG_EFI_SIZE * VMIMG_SECTOR,
                                  deep, &out, &out_len,
                                  err, sizeof(err)) == 0 &&
                  out_len == sizeof(other) &&
                  memcmp(out, other, sizeof(other)) == 0,
                  "overwritten content reads back correctly");
            free(out);
        }
    }

    {
        uint8_t *out = NULL;
        size_t out_len = 0;

        CHECK(vmfat_read_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                              VMIMG_EFI_SIZE * VMIMG_SECTOR,
                              "/EFI/NOPE/missing.bin",
                              &out, &out_len, err, sizeof(err)) != 0,
              "reading a missing file fails cleanly");
        free(out);
    }
    close(fd);
}

static void
section_queue_validation(void)
{
    char out[4096];
    char src[700];

    printf("[queue validation]\n");
    snprintf(src, sizeof(src), "%s/valid.bin", g_tmpdir);
    write_file(src, "queue-validation-payload");

    CHECK(queue_job(NULL, src, "EFI", "/EFI/x.bin", out, sizeof(out)) ==
          0 && strstr(out, "queued job") != NULL,
          "valid queue request accepted");
    CHECK(queue_job(NULL, src, "EFI", "relative.bin", out,
                    sizeof(out)) != 0,
          "relative destination rejected");
    CHECK(queue_job(NULL, src, "BOOT", "/EFI/x.bin", out,
                    sizeof(out)) != 0,
          "malformed partition id rejected");
    CHECK(queue_job(NULL, src, "EFI", "/../escape", out,
                    sizeof(out)) != 0,
          "traversal destination rejected");
    CHECK(queue_job(NULL, "/nonexistent/absent.bin", "EFI", "/EFI/y.bin",
                    out, sizeof(out)) != 0 &&
          strstr(out, "not accessible") != NULL,
          "inaccessible source rejected with a clear error");
}

static void
section_queue_no_image_write(void)
{
    char out[4096];
    char src[700];
    char before[65];
    char after[65];
    char mtime_path[700];
    struct stat st;
    int64_t mtime_before = 0;
    int64_t mtime_after = 0;

    printf("[queueing never touches the image]\n");
    snprintf(src, sizeof(src), "%s/stage.bin", g_tmpdir);
    write_file(src, "staging-payload-42");

    CHECK(image_fingerprint(g_image, before) == 0,
          "image fingerprint computed");
    CHECK(stat(g_image, &st) == 0,
          "image stat ok");
    mtime_before = (int64_t)st.st_mtim.tv_sec * 1000000000LL +
                   (int64_t)st.st_mtim.tv_nsec;

    CHECK(queue_job(NULL, src, "EFI", "/EFI/NEBULON/Boot/s.bin",
                    out, sizeof(out)) == 0, "queue request 1 accepted");
    CHECK(queue_job(NULL, src, "SYSTEM", "/Nebulon/s.bin",
                    out, sizeof(out)) == 0, "queue request 2 accepted");

    CHECK(image_fingerprint(g_image, after) == 0 &&
          strcmp(before, after) == 0,
          "image bytes unchanged after queueing");
    CHECK(stat(g_image, &st) == 0 &&
          (mtime_after = (int64_t)st.st_mtim.tv_sec * 1000000000LL +
                         (int64_t)st.st_mtim.tv_nsec) == mtime_before,
          "image mtime unchanged after queueing");
    (void)mtime_path;
}

static void
section_push_basic(void)
{
    char out[8192];
    char src[700];
    const char *payload = "push-basic-payload-0123456789";

    printf("[push: EFI write, SYSTEM skip]\n");
    snprintf(src, sizeof(src), "%s/push1.bin", g_tmpdir);
    write_file(src, payload);

    CHECK(queue_job(NULL, src, "EFI", "/EFI/NEBULON/Boot/p1.bin",
                    out, sizeof(out)) == 0, "EFI job queued");
    CHECK(queue_job(NULL, src, "SYSTEM", "/Nebulon/p1.bin",
                    out, sizeof(out)) == 0, "SYSTEM job queued");

    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1,
          "push exits 1 when a job is skipped (SYSTEM limitation)");
    CHECK(strstr(out, "SUCCEEDED") != NULL &&
          strstr(out, "/EFI/NEBULON/Boot/p1.bin") != NULL,
          "EFI job reported SUCCEEDED");
    CHECK(strstr(out, "SKIPPED") != NULL &&
          strstr(out, "no filesystem writer") != NULL,
          "SYSTEM job reported SKIPPED with the writer limitation");

    CHECK(efi_readback_equals("/EFI/NEBULON/Boot/p1.bin",
                              (const uint8_t *)payload,
                              strlen(payload)),
          "EFI file content matches the source byte-for-byte");
    {
        int fd = open(g_image, O_RDONLY);

        CHECK(fd >= 0 && system_is_unformatted(fd),
              "SYSTEM partition untouched by push");
        if (fd >= 0)
        {
            close(fd);
        }
    }

    /* SYSTEM job must remain queued (unexecuted, retryable) */
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "list", NULL) == 0 &&
          strstr(out, "SYSTEM") != NULL &&
          strstr(out, "QUEUED") != NULL,
          "SYSTEM job stays QUEUED after the skip");
}

static void
section_destination_identity(void)
{
    char out[8192];
    char src[700];

    printf("[destination identity includes the partition]\n");
    snprintf(src, sizeof(src), "%s/ident.bin", g_tmpdir);
    write_file(src, "identity-payload");

    CHECK(queue_job(NULL, src, "EFI", "/EFI/same-name.dat",
                    out, sizeof(out)) == 0, "EFI destination queued");
    CHECK(queue_job(NULL, src, "SYSTEM", "/EFI/same-name.dat",
                    out, sizeof(out)) == 0, "SYSTEM destination queued");
    CHECK(strstr(out, "deduplicated") == NULL,
          "same path on different partitions is NOT a duplicate");
}

static void
section_dedup_and_force(void)
{
    char out[8192];
    char a[700];
    char b[700];

    printf("[dedup and force precedence]\n");
    snprintf(a, sizeof(a), "%s/dedup-a.bin", g_tmpdir);
    snprintf(b, sizeof(b), "%s/dedup-b.bin", g_tmpdir);
    write_file(a, "DEDUP-CONTENT");
    write_file(b, "DEDUP-CONTENT");

    CHECK(queue_job(NULL, a, "EFI", "/EFI/dedup.dat", out,
                    sizeof(out)) == 0, "first candidate queued");
    CHECK(queue_job(NULL, b, "EFI", "/EFI/dedup.dat", out,
                    sizeof(out)) == 0, "second candidate queued");
    CHECK(strstr(out, "deduplicated") != NULL,
          "identical content from a different path deduplicates");

    /* force scenario uses its OWN source files: rewriting a and b
     * here would silently change the already-queued dedup job's
     * source and rightly abort every later push */
    snprintf(a, sizeof(a), "%s/force-aaa.bin", g_tmpdir);
    snprintf(b, sizeof(b), "%s/force-bbb.bin", g_tmpdir);
    write_file(a, "FORCE-AAA");
    write_file(b, "FORCE-BBB");
    CHECK(queue_job(NULL, a, "EFI", "/EFI/force.dat", out,
                    sizeof(out)) == 0, "ordinary candidate queued");
    CHECK(queue_job(NULL, b, "EFI", "/EFI/force.dat", out,
                    sizeof(out)) == 0, "second candidate queued");

    /* unresolved conflict aborts before any write */
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1 &&
          strstr(out, "conflict") != NULL,
          "push aborts on an unresolved conflict");
    CHECK(efi_file_absent("/EFI/force.dat"),
          "nothing was written for the conflicted destination");

    /* single --force candidate wins */
    CHECK(queue_job("--force", a, "EFI", "/EFI/force.dat", out,
                    sizeof(out)) == 0, "force-marked via re-queue");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) != -1,
          "push runs with a single force candidate");
    CHECK(efi_readback_equals("/EFI/force.dat",
                              (const uint8_t *)"FORCE-AAA", 9),
          "the force candidate's payload was pushed");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "list", NULL) == 0 &&
          strstr(out, "superseded") != NULL,
          "the losing candidate is reported as superseded");
}

static void
section_two_forces(void)
{
    char out[8192];
    char a[700];
    char b[700];

    printf("[two force candidates require explicit resolution]\n");
    snprintf(a, sizeof(a), "%s/twof-a.bin", g_tmpdir);
    snprintf(b, sizeof(b), "%s/twof-b.bin", g_tmpdir);
    write_file(a, "TWOFORCE-AAA");
    write_file(b, "TWOFORCE-BBB");

    CHECK(queue_job("--force", a, "EFI", "/EFI/twoforce.dat", out,
                    sizeof(out)) == 0, "force candidate A queued");
    CHECK(queue_job("--force", b, "EFI", "/EFI/twoforce.dat", out,
                    sizeof(out)) == 0, "force candidate B queued");

    /* EOF on stdin: cannot choose -> abort, nothing written */
    CHECK(run("", out, sizeof(out), JOB_BIN, "push", NULL) == 1 &&
          (strstr(out, "conflict") != NULL ||
           strstr(out, "aborting") != NULL),
          "push aborts when no selection is provided");
    CHECK(efi_file_absent("/EFI/twoforce.dat"),
          "nothing written without a selection");

    /* piped selection: keep candidate 1 */
    CHECK(run("1\n", out, sizeof(out), JOB_BIN, "push", NULL) != -1,
          "interactive selection is accepted through stdin");
    CHECK(efi_readback_equals("/EFI/twoforce.dat",
                              (const uint8_t *)"TWOFORCE-AAA", 12),
          "selected candidate 1 was pushed exactly once");
    CHECK(efi_readback_equals("/EFI/twoforce.dat",
                              (const uint8_t *)"TWOFORCE-BBB", 12) == 0,
          "candidate 2 was not pushed");
}

static void
section_stale_source(void)
{
    char out[8192];
    char src[700];

    printf("[source change after queueing is detected]\n");
    snprintf(src, sizeof(src), "%s/stale.bin", g_tmpdir);
    write_file(src, "STALE-ORIGINAL");

    CHECK(queue_job(NULL, src, "EFI", "/EFI/stale.dat", out,
                    sizeof(out)) == 0, "job queued");
    append_file(src, "X");                  /* change content+size+mtime */

    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1 &&
          strstr(out, "changed after queueing") != NULL,
          "push aborts: source changed after queueing");
    CHECK(efi_file_absent("/EFI/stale.dat"),
          "nothing written for the stale job");
}

static void
section_preflight_all_or_nothing(void)
{
    char out[8192];
    char good[700];
    char bad[700];

    printf("[push validates the entire plan before executing]\n");
    snprintf(good, sizeof(good), "%s/preflight-good.bin", g_tmpdir);
    snprintf(bad, sizeof(bad), "%s/preflight-bad.bin", g_tmpdir);
    write_file(good, "PREFLIGHT-GOOD");
    write_file(bad, "PREFLIGHT-BAD");

    /* good job queued FIRST, stale job queued SECOND */
    CHECK(queue_job(NULL, good, "EFI", "/EFI/pf-good.dat", out,
                    sizeof(out)) == 0, "good job queued first");
    CHECK(queue_job(NULL, bad, "EFI", "/EFI/pf-bad.dat", out,
                    sizeof(out)) == 0, "stale job queued second");
    append_file(bad, "X");

    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1,
          "push fails overall");
    CHECK(efi_file_absent("/EFI/pf-good.dat") &&
          efi_file_absent("/EFI/pf-bad.dat"),
          "the valid job was NOT executed when any validation fails");
}

static void
section_interrupted_recovery(void)
{
    char out[8192];
    char src[700];

    printf("[interrupted push recovery]\n");
    snprintf(src, sizeof(src), "%s/interrupt.bin", g_tmpdir);
    write_file(src, "INTERRUPT-RECOVERY");

    /* isolated queue so this section sees exactly one job */
    {
        char q2[700];

        snprintf(q2, sizeof(q2), "%s/queue-int", g_tmpdir);
        setenv("NEBVM_QUEUE_DIR", q2, 1);

        CHECK(queue_job(NULL, src, "EFI", "/EFI/interrupt.dat", out,
                        sizeof(out)) == 0, "job queued");
        {
            JOB_STORE store;
            JOB *jobs = NULL;
            int n;
            char err[256];

            CHECK(job_store_open(&store, q2, err, sizeof(err)) == 0,
                  "store open for the RUNNING simulation");
            n = job_load_all(&store, &jobs, err, sizeof(err));
            CHECK(n == 1, "one job in the isolated store");
            if (n == 1)
            {
                /* simulate a push that died mid-write */
                jobs[0].stored_state = JOB_STATE_RUNNING;
                CHECK(job_save(&store, &jobs[0]) == 0,
                      "job persisted as RUNNING");
            }
            free(jobs);
        }
        /* the next push treats RUNNING as interrupted and completes
         * it */
        CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) != -1 &&
              strstr(out, "SUCCEEDED") != NULL,
              "retry after an interrupted push completes the job");
        CHECK(efi_readback_equals("/EFI/interrupt.dat",
                                  (const uint8_t *)"INTERRUPT-RECOVERY",
                                  18),
              "recovered file content is correct "
              "(written exactly once)");

        setenv("NEBVM_QUEUE_DIR", g_queue, 1);
    }
}

static void
section_overwrite_protection(void)
{
    char out[8192];
    char src[700];
    int fd;
    const uint8_t existing[] = "ON-DISK-DIFFERENT";

    printf("[never silently overwrite different on-disk content]\n");
    snprintf(src, sizeof(src), "%s/overwrite.bin", g_tmpdir);

    /* place different content directly on the volume */
    fd = open(g_image, O_RDWR);
    CHECK(fd >= 0, "image opens");
    if (fd < 0)
    {
        return;
    }
    CHECK(vmfat_write_file(fd, VMIMG_EFI_START * VMIMG_SECTOR,
                           VMIMG_EFI_SIZE * VMIMG_SECTOR,
                           "/EFI/ow.dat", existing,
                           sizeof(existing) - 1, 1,
                           out, sizeof(out)) == 0,
          "pre-existing different content written");
    close(fd);

    write_file(src, "QUEUE-SAYS-DIFFERENT");
    CHECK(queue_job(NULL, src, "EFI", "/EFI/ow.dat", out,
                    sizeof(out)) == 0, "job queued for /EFI/ow.dat");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1 &&
          strstr(out, "FAILED") != NULL,
          "push refuses to overwrite differing on-disk content");
    CHECK(efi_readback_equals("/EFI/ow.dat", existing,
                              sizeof(existing) - 1),
          "on-disk content unchanged after the refusal");

    /* explicit --force allows the overwrite (never silent) */
    CHECK(queue_job("--force", src, "EFI", "/EFI/ow.dat", out,
                    sizeof(out)) == 0, "force-marked via re-queue");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) != -1,
          "forced push runs");
    CHECK(efi_readback_equals("/EFI/ow.dat",
                              (const uint8_t *)"QUEUE-SAYS-DIFFERENT",
                              20),
          "forced overwrite replaced the content");
}

static void
section_retry_after_failure(void)
{
    char out[8192];
    char src[700];

    printf("[safe retry after FAILED]\n");
    snprintf(src, sizeof(src), "%s/retry.bin", g_tmpdir);
    write_file(src, "RETRY-V1");

    CHECK(queue_job(NULL, src, "EFI", "/EFI/retry.dat", out,
                    sizeof(out)) == 0, "job queued");
    /* make it fail: destination holds different content already */
    {
        int fd = open(g_image, O_RDWR);

        if (fd >= 0)
        {
            (void)vmfat_write_file(fd,
                                   VMIMG_EFI_START * VMIMG_SECTOR,
                                   VMIMG_EFI_SIZE * VMIMG_SECTOR,
                                   "/EFI/retry.dat",
                                   (const uint8_t *)"OTHER", 5, 1,
                                   out, sizeof(out));
            close(fd);
        }
    }
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) == 1,
          "first push fails (differing on-disk content)");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "list", NULL) == 0 &&
          strstr(out, "FAILED") != NULL,
          "job is recorded FAILED with its error");

    /* source unchanged; retry with force succeeds exactly once */
    CHECK(queue_job("--force", src, "EFI", "/EFI/retry.dat", out,
                    sizeof(out)) == 0, "force-marked for retry");
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "push", NULL) != -1 &&
          strstr(out, "SUCCEEDED") != NULL,
          "retry push succeeds");
    CHECK(efi_readback_equals("/EFI/retry.dat",
                              (const uint8_t *)"RETRY-V1", 8),
          "retry wrote the intended content");
}

static void
section_queue_survives_process(void)
{
    char out[8192];
    char src[700];

    printf("[queue survives process termination]\n");
    snprintf(src, sizeof(src), "%s/persist.bin", g_tmpdir);
    write_file(src, "PERSISTENCE-CHECK");

    CHECK(queue_job(NULL, src, "EFI", "/EFI/persist.dat", out,
                    sizeof(out)) == 0,
          "job queued by one process");
    /* a brand-new process sees it (that is the whole point) */
    CHECK(run(NULL, out, sizeof(out), JOB_BIN, "list", NULL) == 0 &&
          strstr(out, "/EFI/persist.dat") != NULL,
          "a fresh process sees the staged job");
}

int
main(void)
{
    snprintf(g_tmpdir, sizeof(g_tmpdir), "%s", "/tmp");
    {
        char tmpl[512];

        snprintf(tmpl, sizeof(tmpl), "/tmp/neb-vm-test-XXXXXX");
        if (mkdtemp(tmpl) == NULL)
        {
            perror("mkdtemp");
            return 1;
        }
        snprintf(g_tmpdir, sizeof(g_tmpdir), "%s", tmpl);
    }
    snprintf(g_queue, sizeof(g_queue), "%s/queue", g_tmpdir);
    snprintf(g_image, sizeof(g_image), "%s/Nebulon.img", g_tmpdir);

    setenv("NEBVM_QUEUE_DIR", g_queue, 1);
    setenv("NEBVM_IMAGE", g_image, 1);

    printf("== vm master test suite ==\n");
    printf("workspace: %s\n\n", g_tmpdir);

    section_crc32();
    section_guids();
    section_geometry();
    section_paths();
    section_image();
    section_image_tamper();
    section_fat32();
    section_queue_validation();
    section_queue_no_image_write();
    section_queue_survives_process();
    section_push_basic();
    section_destination_identity();
    section_dedup_and_force();
    section_two_forces();
    section_stale_source();
    section_preflight_all_or_nothing();
    section_interrupted_recovery();
    section_overwrite_protection();
    section_retry_after_failure();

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
