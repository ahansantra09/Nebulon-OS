/*
 * test_vm.c - master test suite for the VM module (disk image +
 * GPT/SYSTEM invariants + FAT32 volume operations).
 *
 * Runs entirely against temporary images; it never touches the
 * host's real disks and never touches the repository's
 * vm/Nebulon.img.  Everything is driven in-process plus the mkvmimg
 * child tool (explicit paths, no environment).
 *
 * Build: make -C vm test   ->  tests/test_vm
 */

#include "vmimg.h"
#include "vmfat.h"
#include "vmcrc32.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>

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

/* EFI partition location, as used by every vmfat_* call below. */
#define EFI_OFF (VMIMG_EFI_START * VMIMG_SECTOR)
#define EFI_SZ  (VMIMG_EFI_SIZE * VMIMG_SECTOR)

static char g_tmpdir[512];
static char g_image[600];
static uint32_t g_gpt_crc = 0;      /* captured right after create */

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

/* CRC-32 over the GPT area (first MiB).  Nothing in the module may
 * ever change it after image creation. */
static uint32_t
gpt_crc(int fd)
{
    uint8_t *buf = malloc(1024 * 1024);
    uint32_t crc = 0;

    if (buf == NULL)
    {
        return 0;
    }
    if (read_at(fd, buf, 1024 * 1024, 0) == 0)
    {
        crc = vm_crc32(buf, 1024 * 1024);
    }
    free(buf);
    return crc;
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

/* ---------------- streamed I/O helpers ---------------- */

/* Publish <content> at <path> through the streaming API (the same
 * path vmfs uses): the source is staged in an unlinked temp file. */
static int
stream_write(int fd, const char *path, const char *content,
             int allow_overwrite, char *err, size_t errsz)
{
    char tmpl[] = "/tmp/neb-vm-src-XXXXXX";
    int sfd = mkstemp(tmpl);
    size_t len = strlen(content);
    int rc;

    if (sfd < 0)
    {
        snprintf(err, errsz, "mkstemp failed");
        return -1;
    }
    (void)unlink(tmpl);
    if (write(sfd, content, len) != (ssize_t)len)
    {
        close(sfd);
        snprintf(err, errsz, "writing staging file failed");
        return -1;
    }
    (void)lseek(sfd, 0, SEEK_SET);
    rc = vmfat_write_file_from_fd(fd, EFI_OFF, EFI_SZ, path, sfd, len,
                                  allow_overwrite, err, errsz);
    close(sfd);
    return rc;
}

/* Read <path> through the streaming API into <out> (NUL-terminated
 * when the content fits). */
static int
stream_read(int fd, const char *path, char *out, size_t outsz,
            char *err, size_t errsz)
{
    char tmpl[] = "/tmp/neb-vm-dst-XXXXXX";
    int dfd = mkstemp(tmpl);
    int rc;
    ssize_t got;

    if (dfd < 0)
    {
        snprintf(err, errsz, "mkstemp failed");
        return -1;
    }
    (void)unlink(tmpl);
    rc = vmfat_read_file_to_fd(fd, EFI_OFF, EFI_SZ, path, dfd, err, errsz);
    if (rc == 0)
    {
        got = pread(dfd, out, outsz - 1, 0);
        if (got < 0)
        {
            rc = -1;
            snprintf(err, errsz, "reading staging file failed");
        }
        else
        {
            out[got] = '\0';
        }
    }
    close(dfd);
    return rc;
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
    char err[256];

    printf("[path validation]\n");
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
        g_gpt_crc = gpt_crc(fd);
        CHECK(g_gpt_crc != 0, "GPT area checksum captured");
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
section_fat_ops(void)
{
    char err[256];
    char buf[512];
    int fd;
    int n = 0;
    int i;
    int saw;
    VMFAT_ENT ents[32];
    VMFAT_ENT e;
    VMFAT_FSSTAT fs1;
    VMFAT_FSSTAT fs2;

    printf("[fat32 directory/file operations]\n");
    fd = open(g_image, O_RDWR);
    CHECK(fd >= 0, "image opens for FAT32 operations");
    if (fd < 0)
    {
        return;
    }

    /* ---------- mkdir ---------- */
    errno = 0;
    CHECK(vmfat_mkdir(fd, EFI_OFF, EFI_SZ, "/OPS", err, sizeof(err)) == 0,
          "mkdir /OPS succeeds");
    errno = 0;
    CHECK(vmfat_mkdir(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", err, sizeof(err)) == 0,
          "nested mkdir /OPS/Sub succeeds");
    errno = 0;
    CHECK(vmfat_mkdir(fd, EFI_OFF, EFI_SZ, "/OPS", err, sizeof(err)) != 0 &&
          errno == EEXIST,
          "mkdir of an existing directory fails with EEXIST");

    /* ---------- stat ---------- */
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/", &e, err, sizeof(err)) == 0 &&
          e.is_dir,
          "stat / reports a directory");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", &e, err, sizeof(err)) ==
          0 && e.is_dir,
          "stat of a nested directory works");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/absent", &e, err,
                     sizeof(err)) != 0 && errno == ENOENT,
          "stat of a missing path fails with ENOENT");

    /* ---------- list ---------- */
    errno = 0;
    CHECK(vmfat_list(fd, EFI_OFF, EFI_SZ, "/", ents, 32, &n, err,
                     sizeof(err)) == 0,
          "listing the root succeeds");
    saw = 0;
    for (i = 0; i < n; i++)
    {
        if (strcmp(ents[i].name, "OPS") == 0)
        {
            saw = 1;
        }
    }
    CHECK(saw, "root listing contains OPS");
    errno = 0;
    CHECK(vmfat_list(fd, EFI_OFF, EFI_SZ, "/OPS", ents, 32, &n, err,
                     sizeof(err)) == 0,
          "listing /OPS succeeds");
    saw = 0;
    for (i = 0; i < n; i++)
    {
        if (strcmp(ents[i].name, "Sub") == 0)
        {
            saw = 1;
        }
    }
    CHECK(saw, "/OPS listing contains Sub");
    errno = 0;
    CHECK(vmfat_list(fd, EFI_OFF, EFI_SZ, "/OPS/absent", ents, 32, &n, err,
                     sizeof(err)) != 0 && errno == ENOENT,
          "listing a missing directory fails with ENOENT");
    errno = 0;
    CHECK(vmfat_list(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", ents, 32, &n, err,
                     sizeof(err)) == 0 && n == 0,
          "empty directory lists zero entries");

    /* ---------- streamed write / read ---------- */
    errno = 0;
    CHECK(stream_write(fd, "/OPS/hello.txt", "Hello from stream!", 0,
                       err, sizeof(err)) == 0,
          "streamed write creates the file");
    errno = 0;
    CHECK(stream_read(fd, "/OPS/hello.txt", buf, sizeof(buf), err,
                      sizeof(err)) == 0 &&
          strcmp(buf, "Hello from stream!") == 0,
          "streamed read returns the same bytes");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", &e, err,
                     sizeof(err)) == 0 &&
          e.size == strlen("Hello from stream!"),
          "stat reports the streamed file size");

    errno = 0;
    CHECK(stream_write(fd, "/OPS/hello.txt", "Hello from stream!", 0,
                       err, sizeof(err)) != 0 && errno == EEXIST,
          "streamed write without overwrite refuses an existing file");
    errno = 0;
    CHECK(stream_write(fd, "/OPS/hello.txt", "SECOND-CONTENT", 1, err,
                       sizeof(err)) == 0,
          "streamed write with overwrite allowed replaces it");
    errno = 0;
    CHECK(stream_read(fd, "/OPS/hello.txt", buf, sizeof(buf), err,
                      sizeof(err)) == 0 &&
          strcmp(buf, "SECOND-CONTENT") == 0,
          "overwritten content reads back");

    /* case-insensitive lookup, case-preserving listing */
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/ops/hElLo.TxT", &e, err,
                     sizeof(err)) == 0,
          "path lookup is case-insensitive");
    saw = 0;
    if (vmfat_list(fd, EFI_OFF, EFI_SZ, "/OPS", ents, 32, &n, err,
                   sizeof(err)) == 0)
    {
        for (i = 0; i < n; i++)
        {
            if (strcmp(ents[i].name, "hello.txt") == 0)
            {
                saw = 1;
            }
        }
    }
    CHECK(saw, "listing preserves the original file name case");

    /* ---------- truncate ---------- */
    errno = 0;
    CHECK(vmfat_truncate(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", 6, err,
                         sizeof(err)) == 0 &&
          vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", &e, err,
                     sizeof(err)) == 0 && e.size == 6,
          "truncate shrink updates the size");
    errno = 0;
    CHECK(stream_read(fd, "/OPS/hello.txt", buf, sizeof(buf), err,
                      sizeof(err)) == 0 &&
          strcmp(buf, "SECOND") == 0,
          "shrunk file keeps its leading bytes");
    errno = 0;
    CHECK(vmfat_truncate(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", 64, err,
                         sizeof(err)) == 0 &&
          vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", &e, err,
                     sizeof(err)) == 0 && e.size == 64,
          "truncate grow updates the size");
    errno = 0;
    CHECK(stream_read(fd, "/OPS/hello.txt", buf, sizeof(buf), err,
                      sizeof(err)) == 0 &&
          memcmp(buf, "SECOND", 6) == 0,
          "grown file keeps its leading bytes");
    {
        int zeros = 1;
        int j;

        for (j = 6; j < 64; j++)
        {
            if (buf[j] != '\0')
            {
                zeros = 0;
            }
        }
        CHECK(zeros, "grown region reads as zeros (POSIX)");
    }
    errno = 0;
    CHECK(vmfat_truncate(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", 0, err,
                         sizeof(err)) == 0 &&
          vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", &e, err,
                     sizeof(err)) == 0 && e.size == 0,
          "truncate to zero length");
    errno = 0;
    CHECK(vmfat_truncate(fd, EFI_OFF, EFI_SZ, "/OPS/absent", 8, err,
                         sizeof(err)) != 0 && errno == ENOENT,
          "truncate of a missing file fails with ENOENT");
    errno = 0;
    CHECK(vmfat_truncate(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", 0, err,
                         sizeof(err)) != 0 && errno == EISDIR,
          "truncate of a directory fails with EISDIR");

    /* ---------- rename ---------- */
    errno = 0;
    CHECK(vmfat_rename(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt",
                       "/OPS/renamed.dat", 0, err, sizeof(err)) == 0,
          "rename within a directory succeeds");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/hello.txt", &e, err,
                     sizeof(err)) != 0 && errno == ENOENT,
          "old name no longer resolves");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/renamed.dat", &e, err,
                     sizeof(err)) == 0,
          "new name resolves after rename");
    errno = 0;
    CHECK(vmfat_rename(fd, EFI_OFF, EFI_SZ, "/OPS/renamed.dat",
                       "/OPS/Sub/moved.dat", 0, err, sizeof(err)) == 0,
          "rename across directories succeeds");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/Sub/moved.dat", &e, err,
                     sizeof(err)) == 0,
          "moved file resolves in the target directory");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS/renamed.dat", &e, err,
                     sizeof(err)) != 0 && errno == ENOENT,
          "source name is gone after the cross-directory rename");

    errno = 0;
    CHECK(stream_write(fd, "/OPS/other.dat", "OTHER", 1, err,
                       sizeof(err)) == 0,
          "second file created for the replace tests");
    errno = 0;
    CHECK(vmfat_rename(fd, EFI_OFF, EFI_SZ, "/OPS/Sub/moved.dat",
                       "/OPS/other.dat", 1, err, sizeof(err)) != 0 &&
          errno == EEXIST,
          "NOREPLACE rename refuses an existing target (EEXIST)");
    errno = 0;
    CHECK(vmfat_rename(fd, EFI_OFF, EFI_SZ, "/OPS/Sub/moved.dat",
                       "/OPS/other.dat", 0, err, sizeof(err)) == 0,
          "rename over an existing file succeeds");
    errno = 0;
    CHECK(stream_read(fd, "/OPS/other.dat", buf, sizeof(buf), err,
                      sizeof(err)) == 0 && buf[0] == '\0',
          "the replaced target now holds the source content (empty)");
    errno = 0;
    CHECK(vmfat_rename(fd, EFI_OFF, EFI_SZ, "/OPS/absent", "/OPS/x", 0,
                       err, sizeof(err)) != 0 && errno == ENOENT,
          "renaming a missing source fails with ENOENT");

    /* ---------- remove ---------- */
    /* the replace test above renamed moved.dat out of /OPS/Sub, so
     * put a fresh file in it to get a non-empty directory again */
    errno = 0;
    CHECK(stream_write(fd, "/OPS/Sub/keep.txt", "KEEP", 1, err,
                       sizeof(err)) == 0,
          "file placed in /OPS/Sub for the rmdir test");
    errno = 0;
    CHECK(vmfat_remove_dir(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", err,
                           sizeof(err)) != 0 && errno == ENOTEMPTY,
          "rmdir of a non-empty directory fails with ENOTEMPTY");
    errno = 0;
    CHECK(vmfat_remove_file(fd, EFI_OFF, EFI_SZ, "/OPS/Sub/keep.txt", err,
                            sizeof(err)) == 0,
          "remove_file succeeds on a regular file");
    errno = 0;
    CHECK(vmfat_remove_file(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", err,
                            sizeof(err)) != 0 && errno == EISDIR,
          "remove_file on a directory fails with EISDIR");
    errno = 0;
    CHECK(vmfat_remove_dir(fd, EFI_OFF, EFI_SZ, "/OPS/Sub", err,
                           sizeof(err)) == 0,
          "rmdir succeeds once the directory is empty");
    errno = 0;
    CHECK(vmfat_remove_dir(fd, EFI_OFF, EFI_SZ, "/OPS/other.dat", err,
                           sizeof(err)) != 0 && errno == ENOTDIR,
          "rmdir on a file fails with ENOTDIR");
    errno = 0;
    CHECK(vmfat_remove_file(fd, EFI_OFF, EFI_SZ, "/OPS/absent", err,
                            sizeof(err)) != 0 && errno == ENOENT,
          "removing a missing file fails with ENOENT");
    errno = 0;
    CHECK(vmfat_remove_dir(fd, EFI_OFF, EFI_SZ, "/", err,
                           sizeof(err)) != 0 && errno == EBUSY,
          "removing the volume root fails with EBUSY");
    errno = 0;
    CHECK(vmfat_list(fd, EFI_OFF, EFI_SZ, "/OPS", ents, 32, &n, err,
                     sizeof(err)) == 0 && n == 1,
          "/OPS lists exactly the one remaining file");

    /* ---------- mtime ---------- */
    errno = 0;
    CHECK(vmfat_set_mtime(fd, EFI_OFF, EFI_SZ, "/OPS", 1600000000, err,
                          sizeof(err)) == 0,
          "set_mtime succeeds");
    errno = 0;
    CHECK(vmfat_stat(fd, EFI_OFF, EFI_SZ, "/OPS", &e, err, sizeof(err)) == 0 &&
          e.mtime == 1600000000,
          "stat reports the new mtime");
    errno = 0;
    CHECK(vmfat_set_mtime(fd, EFI_OFF, EFI_SZ, "/OPS/absent", 0, err,
                          sizeof(err)) != 0 && errno == ENOENT,
          "set_mtime on a missing path fails with ENOENT");

    /* ---------- fsstat + space accounting ---------- */
    errno = 0;
    CHECK(vmfat_fsstat(fd, EFI_OFF, EFI_SZ, &fs1, err, sizeof(err)) == 0 &&
          fs1.cluster_size >= 512 && fs1.total_clusters > 0 &&
          fs1.free_clusters > 0 &&
          fs1.free_clusters <= fs1.total_clusters,
          "fsstat reports sane volume numbers");
    {
        char tmpl[] = "/tmp/neb-vm-big-XXXXXX";
        int sfd = mkstemp(tmpl);
        uint8_t *big = malloc(65536);
        uint8_t *want = malloc(65536);

        CHECK(sfd >= 0 && big != NULL && want != NULL,
              "big-file staging prepared");
        if (sfd >= 0 && big != NULL && want != NULL)
        {
            memset(big, 'Z', 65536);
            (void)unlink(tmpl);
            CHECK(write(sfd, big, 65536) == 65536,
                  "64 KiB staged for the streamed write");
            (void)lseek(sfd, 0, SEEK_SET);
            errno = 0;
            CHECK(vmfat_write_file_from_fd(fd, EFI_OFF, EFI_SZ,
                                           "/OPS/big.bin", sfd, 65536, 1,
                                           err, sizeof(err)) == 0,
                  "64 KiB streamed write succeeds");
            errno = 0;
            CHECK(vmfat_fsstat(fd, EFI_OFF, EFI_SZ, &fs2, err,
                               sizeof(err)) == 0 &&
                  fs2.free_clusters < fs1.free_clusters,
                  "free cluster count drops after the 64 KiB write");
            memset(want, 'Z', 65536);
            CHECK(efi_readback_equals("/OPS/big.bin", want, 65536),
                  "64 KiB file content verified byte-for-byte");
            close(sfd);
        }
        else if (sfd >= 0)
        {
            (void)unlink(tmpl);
            close(sfd);
        }
        free(big);
        free(want);
    }

    /* ---------- final invariants ---------- */
    close(fd);
    fd = open(g_image, O_RDWR);
    CHECK(fd >= 0, "image reopens for the final invariant checks");
    if (fd >= 0)
    {
        CHECK(system_is_unformatted(fd),
              "SYSTEM is still unformatted after all operations");
        CHECK(gpt_crc(fd) == g_gpt_crc,
              "GPT area is byte-identical after all operations");
        close(fd);
    }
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
    snprintf(g_image, sizeof(g_image), "%s/Nebulon.img", g_tmpdir);

    printf("== vm master test suite ==\n");
    printf("workspace: %s\n\n", g_tmpdir);

    section_crc32();
    section_guids();
    section_geometry();
    section_paths();
    section_image();
    section_image_tamper();
    section_fat32();
    section_fat_ops();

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
