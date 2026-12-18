/*
 * ============================================================
 * Nebulon Boot Table
 *
 * File:
 * boot/nbt/tests/test_nbt.c
 *
 * Purpose:
 * The single master NBT test suite. One compiled C binary, built
 * by `make -C boot/nbt test`, covering the whole NBT surface:
 *
 *   Part A - library, in-process:
 *     - format constants pinned to boot/nbt/spec.md (header 72,
 *       metadata 256, entry 352, security region 512 bytes;
 *       magic NBTT, format version 2.1, 64-entry limit)
 *     - freestanding memory primitives (zero / copy / compare,
 *       including a negative compare)
 *     - CRC-32 IEEE known-answer ("123456789" -> 0xCBF43926) and
 *       the empty-input case
 *     - parsing: a valid empty table is accepted, wrong magic is
 *       rejected
 *     - validation: valid header, invalid magic, one active entry
 *     - serialization: write a table with a real string table, pin
 *       the exact serialized size, then round-trip it back through
 *       open -> parse -> validate -> get_entry -> string_table_get
 *     - signing: the repo .nbt key matches the boot anchor
 *       NBT_TRUSTED_PUBKEY, tamper / wrong-key / unsigned cases are
 *       rejected, the .nbm and .nbt anchors are distinct, and a
 *       signed file still runs the whole loader sequence
 *
 *   Part B - the real tool binaries as child processes:
 *     - mknbt     create / add / list (also on a signed file)
 *     - nbt-sign  sign, idempotent re-sign, keygen, gate checks
 *     - nbt-verify boot-anchor pass/fail, explicit key, tampered
 *                 rejection, wrong-anchor rejection
 *
 * Replaces the old tools/test.c, tools/test_parser.c,
 * tools/test_header.c, tools/test_entries.c, tools/test_memory.c,
 * tools/test_writer.c and tools/test_validation.c runners.
 *
 * Build & run:
 *   make -C boot/nbt test
 * ============================================================
 */

/* lstat(), mkdtemp(), etc. are POSIX, not ISO C */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "nbt.h"
#include "internal.h"

#include "neb_sign.h"          /* host signer     */
#include "neb_verify.h"        /* boot verifier   */
#include "pemkey.h"            /* PEM key loading */

#ifndef NBT_BINDIR
#error "NBT_BINDIR must be defined (tool binaries directory)"
#endif
#ifndef NBT_SECKEYDIR
#error "NBT_SECKEYDIR must be defined (signing keys directory)"
#endif

/* ----------------------------------------------------------------
 * Test harness
 * ---------------------------------------------------------------- */

static int g_failures = 0;
static int g_checks   = 0;

static void
check(const char *Name, int Cond)
{
    g_checks++;
    if(!Cond)
    {
        g_failures++;
        printf("  [FAIL] %s\n", Name);
    }
}

static void
check_eq(const char *Name, int Got, int Want)
{
    g_checks++;
    if(Got != Want)
    {
        g_failures++;
        printf("  [FAIL] %s (got %d, want %d)\n", Name, Got, Want);
    }
}

static void
make_handle(NBT_HANDLE *h, NBT_TABLE *t, size_t size, STRING_TABLE *strings)
{
    h->table = t;
    h->size  = size;
    h->readonly = 0;

    if(strings)
    {
        h->strings.data     = strings->data;
        h->strings.size     = strings->size;
        h->strings.capacity = strings->capacity;
    }
    else
    {
        h->strings.data     = NULL;
        h->strings.size     = 0;
        h->strings.capacity = 0;
    }
}

/* ----------------------------------------------------------------
 * Format constants (pinned to boot/nbt/spec.md)
 * ---------------------------------------------------------------- */

static void
test_format_constants(void)
{
    check("sizeof(NBT_HEADER) == 72",    (int)sizeof(NBT_HEADER)    == 72);
    check("sizeof(NBT_METADATA) == 256", (int)sizeof(NBT_METADATA)  == 256);
    check("sizeof(NBT_ENTRY) == 352",    (int)sizeof(NBT_ENTRY)     == 352);
    check("sizeof(NBT_SECURITY) == 512", (int)sizeof(NBT_SECURITY)  == 512);
    check("NBT_MAGIC == 0x5454424E (NBTT)", NBT_MAGIC == 0x5454424Eu);
    check("NBT_VERSION_MAJOR == 2",      NBT_VERSION_MAJOR == 2);
    check("NBT_VERSION_MINOR == 1",      NBT_VERSION_MINOR == 1);
    check("NBT_MAX_ENTRIES == 64",       NBT_MAX_ENTRIES == 64);
}

/* ----------------------------------------------------------------
 * Memory primitives
 * ---------------------------------------------------------------- */

static void
test_memory(void)
{
    uint8_t a[8];
    uint8_t b[8];
    int all_zero = 1;

    nbt_memory_zero(a, sizeof(a));

    for(int i = 0; i < 8; i++)
    {
        if(a[i] != 0)
        {
            all_zero = 0;
        }
    }
    check("nbt_memory_zero clears bytes", all_zero);

    for(int i = 0; i < 8; i++)
    {
        b[i] = (uint8_t)i;
    }
    nbt_memory_copy(a, b, sizeof(a));
    check("nbt_memory_copy + compare round-trip",
          nbt_memory_compare(a, b, sizeof(a)) == 0);

    b[7] ^= 0xFF;
    check("nbt_memory_compare detects difference",
          nbt_memory_compare(a, b, sizeof(a)) != 0);
}

/* ----------------------------------------------------------------
 * CRC-32 (IEEE 802.3)
 * ---------------------------------------------------------------- */

static void
test_crc32(void)
{
    check("CRC-32 IEEE known-answer \"123456789\" == 0xCBF43926",
          nbt_crc32("123456789", 9) == 0xCBF43926u);
    check("CRC-32 of empty input == 0",
          nbt_crc32("", 0) == 0u);
}

/* ----------------------------------------------------------------
 * Parser
 * ---------------------------------------------------------------- */

static void
test_parse(void)
{
    NBT_TABLE table;
    NBT_HANDLE handle;

    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 0;

    make_handle(&handle, &table, sizeof(table), NULL);

    check("nbt_parse accepts a valid empty table",
          nbt_parse(&handle) == NBT_SUCCESS);

    table.header.magic = 0;
    check("nbt_parse rejects wrong magic",
          nbt_parse(&handle) == NBT_ERROR_INVALID_MAGIC);
}

/* ----------------------------------------------------------------
 * Validation
 * ---------------------------------------------------------------- */

static void
test_validate(void)
{
    NBT_TABLE table;
    NBT_HANDLE handle;

    /* Valid empty header */
    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 0;

    make_handle(&handle, &table, sizeof(table), NULL);

    check("nbt_validate accepts a valid header",
          nbt_validate(&handle) == NBT_SUCCESS);

    /* Invalid magic */
    table.header.magic = 0;
    check("nbt_validate rejects invalid magic",
          nbt_validate(&handle) == NBT_ERROR_INVALID_MAGIC);
    table.header.magic = NBT_MAGIC;

    /* One active entry */
    table.header.entry_count = 1;

    table.metadata.creation_time       = 1000;
    table.metadata.modification_time   = 1000;
    table.metadata.nbm_version_major   = 1;

    table.entries[0].name_offset = 0;
    table.entries[0].name_length = 1;
    table.entries[0].path_offset = 0;
    table.entries[0].path_length = 1;
    table.entries[0].priority    = 1;
    table.entries[0].flags       = NBT_ENTRY_ACTIVE;

    handle.strings.data     = NULL;
    handle.strings.size     = 256;
    handle.strings.capacity = 256;

    check("nbt_validate accepts one active entry",
          nbt_validate(&handle) == NBT_SUCCESS);
}

/* ----------------------------------------------------------------
 * Writer + full round-trip
 * ---------------------------------------------------------------- */

static void
test_write_roundtrip(void)
{
    static char strbuf[4096];
    static char strbuf2[4096];

    NBT_TABLE table;
    NBT_HANDLE handle;
    STRING_TABLE strings;
    STRING_TABLE strings2;
    uint8_t buffer[4096];

    uint32_t name_off = 0, name_len = 0;
    uint32_t path_off = 0, path_len = 0;

    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 1;

    table.metadata.creation_time     = 1000;
    table.metadata.modification_time = 1000;
    table.metadata.nbm_version_major = 1;

    string_table_init(&strings, strbuf, sizeof(strbuf));
    string_table_add(&strings, "Linux",        &name_off, &name_len);
    string_table_add(&strings, "/boot/linux.nbm", &path_off, &path_len);

    table.entries[0].name_offset = name_off;
    table.entries[0].name_length = name_len;
    table.entries[0].path_offset = path_off;
    table.entries[0].path_length = path_len;
    table.entries[0].priority    = 1;
    table.entries[0].flags       = NBT_ENTRY_ACTIVE;

    make_handle(&handle, &table, sizeof(table), &strings);

    check("nbt_write succeeds",
          nbt_write(&handle, buffer, sizeof(buffer)) == NBT_SUCCESS);

    NBT_HEADER *header = (NBT_HEADER *)buffer;

    check("nbt_write serializes exact size "
          "(header+metadata+entry+strings+security)",
          header->table_size ==
              sizeof(NBT_HEADER) + sizeof(NBT_METADATA) +
              sizeof(NBT_ENTRY)  + header->string_table_size +
              sizeof(NBT_SECURITY));

    /* Round-trip the written image back through the API */
    NBT_HANDLE handle2;

    check("nbt_open accepts the written buffer",
          nbt_open(&handle2, buffer, (size_t)header->table_size)
              == NBT_SUCCESS);

    check("nbt_parse accepts the written buffer",
          nbt_parse(&handle2) == NBT_SUCCESS);

    string_table_init(&strings2, strbuf2, sizeof(strbuf2));
    check("string_table_load loads the written string table",
          string_table_load(&strings2,
                            (const uint8_t *)buffer +
                                header->string_table_offset,
                                header->string_table_size)
              == NBT_SUCCESS);

    handle2.strings.data     = strings2.data;
    handle2.strings.size     = strings2.size;
    handle2.strings.capacity = strings2.capacity;

    check("nbt_validate passes on the round-tripped file",
          nbt_validate(&handle2) == NBT_SUCCESS);

    NBT_ENTRY entry;

    check("nbt_get_entry returns the entry",
          nbt_get_entry(&handle2, 0, &entry) == NBT_SUCCESS);
    check("entry priority round-trips", entry.priority == 1);
    check("entry flags round-trip",
          (entry.flags & NBT_ENTRY_ACTIVE) != 0);

    const char *name = NULL;

    check("entry name round-trips through the string table",
          string_table_get(&strings2, entry.name_offset,
                           entry.name_length, &name) == NBT_SUCCESS
              && name != NULL
              && strncmp(name, "Linux", 5) == 0);
}

/* ----------------------------------------------------------------
 * Part A: signing - repo key vs boot anchor, negative cases
 * ---------------------------------------------------------------- */

static void
test_repo_nbt_key_matches_boot_anchor(void)
{
    uint8_t seed[32];
    uint8_t other[32];
    uint8_t buf[512];
    uint8_t out[512 + NEB_SIG_BLOCK_SIZE];
    NEB_SIG_BLOCK blk;

    printf("\nKEY MANAGEMENT: repo nbt signing key vs NBT_TRUSTED_PUBKEY\n");

    memset(seed, 0, sizeof(seed));
    memset(other, 0xAA, sizeof(other));
    memset(buf, 0, sizeof(buf));
    memset(&blk, 0, sizeof(blk));

    for(size_t i = 0; i < sizeof(buf); i++)
    {
        buf[i] = (uint8_t)(i * 7);
    }

    check(".nbt and .nbm anchors are distinct (per-format keys)",
          memcmp(neb_verify_nbt_trusted_pubkey(),
                 neb_verify_trusted_pubkey(), 32) != 0);

    check("load nbt keys/signing.priv.pem",
          neb_pem_load_privkey(NBT_SECKEYDIR "/signing.priv.pem", seed) == 0);

    check("sign a buffer with the repo nbt key",
          neb_sign_data(buf, sizeof(buf), seed, sizeof(seed),
                        1, 1, 0, 0, &blk) == 0);
    memset(seed, 0, sizeof(seed));

    memcpy(out, buf, sizeof(buf));
    memcpy(out + sizeof(buf), &blk, sizeof(blk));

    check("repo nbt key == bootloader NBT_TRUSTED_PUBKEY",
          neb_verify_nbt(out, sizeof(out)) == NEB_VERIFY_OK);

    check(".nbm verifier rejects nbt-signed data",
          neb_verify_nbm(out, sizeof(out)) == NEB_VERIFY_BAD_SIGNATURE);

    /* One flipped payload byte must fail the data-hash check. */
    out[10] ^= 0x01;
    check("tampered payload rejected",
          neb_verify_nbt(out, sizeof(out)) == NEB_VERIFY_TAMPERED);
    out[10] ^= 0x01;

    /* Payloads below the block size cannot carry a signature. */
    check("too-small payload -> NOT_SIGNED",
          neb_verify_nbt(buf, 32) == NEB_VERIFY_NOT_SIGNED);

    /* A foreign key produces a structurally valid block that the
     * nbt anchor must refuse. */
    check("sign a buffer with a foreign key",
          neb_sign_data(buf, sizeof(buf), other, sizeof(other),
                        1, 1, 0, 0, &blk) == 0);
    memset(other, 0, sizeof(other));

    memcpy(out + sizeof(buf), &blk, sizeof(blk));
    check("foreign-key signature rejected by NBT_TRUSTED_PUBKEY",
          neb_verify_nbt(out, sizeof(out)) == NEB_VERIFY_BAD_SIGNATURE);
}

/* ----------------------------------------------------------------
 * Part A: a signed table runs the exact loader sequence
 *
 * nebuloader reads the file, verifies the trailer, then parses and
 * validates with the table size INCLUDING the trailer - all four
 * steps must accept the same bytes.
 * ---------------------------------------------------------------- */

static void
test_signed_table_loader_interop(void)
{
    static char strbuf[4096];

    NBT_TABLE table;
    NBT_HANDLE handle;
    NBT_HANDLE loaded;
    STRING_TABLE strings;
    NBT_HEADER *header;
    NBT_ENTRY entry;
    uint8_t buffer[4096];
    uint8_t signed_buf[4096 + NEB_SIG_BLOCK_SIZE];
    uint8_t seed[32];
    NEB_SIG_BLOCK blk;
    size_t payload;
    uint32_t name_off = 0, name_len = 0;
    uint32_t path_off = 0, path_len = 0;

    printf("\nSIGNING: signed table through the loader sequence\n");

    nbt_memory_zero(&table, sizeof(table));

    table.header.magic         = NBT_MAGIC;
    table.header.version_major = NBT_VERSION_MAJOR;
    table.header.version_minor = NBT_VERSION_MINOR;
    table.header.header_size   = sizeof(NBT_HEADER);
    table.header.entry_count   = 1;

    table.metadata.creation_time     = 1000;
    table.metadata.modification_time = 1000;
    table.metadata.nbm_version_major = 1;

    string_table_init(&strings, strbuf, sizeof(strbuf));
    string_table_add(&strings, "Nebulon",    &name_off, &name_len);
    string_table_add(&strings, "manifest/x.nbm", &path_off, &path_len);

    table.entries[0].name_offset = name_off;
    table.entries[0].name_length = name_len;
    table.entries[0].path_offset = path_off;
    table.entries[0].path_length = path_len;
    table.entries[0].priority    = 1;
    table.entries[0].flags       = NBT_ENTRY_ACTIVE;

    make_handle(&handle, &table, sizeof(table), &strings);

    check("serialize a real table",
          nbt_write(&handle, buffer, sizeof(buffer)) == NBT_SUCCESS);

    header  = (NBT_HEADER *)buffer;
    payload = (size_t)header->table_size;

    memset(&blk, 0, sizeof(blk));
    memset(seed, 0, sizeof(seed));

    check("load the repo nbt key",
          neb_pem_load_privkey(NBT_SECKEYDIR "/signing.priv.pem", seed) == 0);

    check("sign the serialized table",
          neb_sign_data(buffer, payload, seed, sizeof(seed),
                        1, 1, 0, 0, &blk) == 0);
    memset(seed, 0, sizeof(seed));

    memcpy(signed_buf, buffer, payload);
    memcpy(signed_buf + payload, &blk, NEB_SIG_BLOCK_SIZE);

    check("boot verifier accepts the signed table",
          neb_verify_nbt(signed_buf, payload + NEB_VERIFY_SIG_BLOCK_SIZE)
              == NEB_VERIFY_OK);

    memset(&loaded, 0, sizeof(loaded));

    check("nbt_open accepts the signed file (trailer included)",
          nbt_open(&loaded, signed_buf, payload + NEB_SIG_BLOCK_SIZE)
              == NBT_SUCCESS);
    check("nbt_parse accepts the signed file",
          nbt_parse(&loaded) == NBT_SUCCESS);
    check("nbt_validate accepts the signed file",
          nbt_validate(&loaded) == NBT_SUCCESS);
    check("entry readable from the signed file",
          nbt_get_entry(&loaded, 0, &entry) == NBT_SUCCESS
              && entry.priority == 1);
}

/* ----------------------------------------------------------------
 * Part B: file helpers and child-process tool runner
 * ---------------------------------------------------------------- */

static long
file_size(const char *path)
{
    struct stat st;

    if(stat(path, &st) != 0)
    {
        return -1;
    }

    return (long)st.st_size;
}

static int
write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    if(f == NULL)
    {
        return -1;
    }

    if(fwrite(text, 1, strlen(text), f) != strlen(text))
    {
        fclose(f);
        return -1;
    }

    return fclose(f) == 0 ? 0 : -1;
}

static int
copy_file(const char *src, const char *dst)
{
    FILE *in;
    FILE *out;
    uint8_t buf[8192];
    size_t n;
    int rc = 0;

    in = fopen(src, "rb");
    if(in == NULL)
    {
        return -1;
    }

    out = fopen(dst, "wb");
    if(out == NULL)
    {
        fclose(in);
        return -1;
    }

    while((n = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        if(fwrite(buf, 1, n, out) != n)
        {
            rc = -1;
            break;
        }
    }

    fclose(in);
    if(fclose(out) != 0)
    {
        rc = -1;
    }

    return rc;
}

/* Flip one byte at Offset. Returns 0 on success. */
static int
flip_byte(const char *path, long offset)
{
    FILE *f = fopen(path, "rb+");
    uint8_t b;

    if(f == NULL)
    {
        return -1;
    }

    if(fseek(f, offset, SEEK_SET) != 0 ||
       fread(&b, 1, 1, f) != 1)
    {
        fclose(f);
        return -1;
    }

    b ^= 0xFF;

    if(fseek(f, offset, SEEK_SET) != 0 ||
       fwrite(&b, 1, 1, f) != 1)
    {
        fclose(f);
        return -1;
    }

    return fclose(f) == 0 ? 0 : -1;
}

/*
 * Run a tool binary from boot/nbt/build/bin. Child output is sent to
 * /dev/null unless NBTSHOW is set in the environment; the exit status
 * is what the checks assert on. Returns -1 if the binary is missing
 * or never exits normally.
 */
static int
run_tool(const char *Tool, char *const Argv[])
{
    char path[512]; char *child_argv[64]; const char *command = NULL;
    pid_t pid; int status, i;
    if (strcmp(Tool, "mknbt") == 0) command = NULL;
    else if (strcmp(Tool, "nbt-sign") == 0) command = "sign";
    else if (strcmp(Tool, "nbt-verify") == 0) command = "verify";
    else return -1;
    if (snprintf(path, sizeof(path), "%s/nbt", NBT_BINDIR) >= (int)sizeof(path) || access(path, X_OK) != 0) return -1;
    child_argv[0] = path;
    if (command) { child_argv[1] = (char *)command; for (i=1; Argv[i] && i<62; ++i) child_argv[i+1]=Argv[i]; child_argv[i+1]=NULL; }
    else { for (i=1; Argv[i] && i<63; ++i) child_argv[i]=Argv[i]; child_argv[i]=NULL; }
    fflush(stdout); fflush(stderr); pid=fork(); if(pid<0)return -1;
    if(pid==0){if(getenv("NBTSHOW")==NULL){int fd=open("/dev/null",O_WRONLY);if(fd>=0){dup2(fd,1);dup2(fd,2);close(fd);}}execv(path,child_argv);_exit(127);}
    if(waitpid(pid,&status,0)<0)return -1; return WIFEXITED(status)?WEXITSTATUS(status):-1;
}

static void
rm_rf(const char *Path)
{
    struct stat st;

    if(lstat(Path, &st) != 0)
    {
        return;
    }

    if(S_ISDIR(st.st_mode))
    {
        DIR *d = opendir(Path);
        struct dirent *e;
        char child[1024];

        if(d != NULL)
        {
            while((e = readdir(d)) != NULL)
            {
                if(strcmp(e->d_name, ".") == 0 ||
                   strcmp(e->d_name, "..") == 0)
                {
                    continue;
                }

                snprintf(child, sizeof(child), "%s/%s", Path, e->d_name);
                rm_rf(child);
            }
            closedir(d);
        }

        rmdir(Path);
    }
    else
    {
        unlink(Path);
    }
}

/* ----------------------------------------------------------------
 * Part B: the real tool binaries
 * ---------------------------------------------------------------- */

static void
test_tools(void)
{
    char tmp[]          = "/tmp/nbt-tools-test.XXXXXX";
    char table[512];
    char signed_tbl[512];
    char tampered[512];
    char fresh_base[512];
    char fresh_priv[512];
    char fresh_pub[512];
    char fresh_signed[512];
    char fake_nbm[512];
    char fake_txt[512];
    long sz_table;
    long sz_signed;
    long sz_resigned;
    struct stat st;

    printf("\n================================================\n");
    printf("TOOL CHECKS: mknbt / nbt-sign / nbt-verify\n");
    printf("================================================\n");

    if(mkdtemp(tmp) == NULL)
    {
        perror("mkdtemp");
        g_failures++;
        return;
    }

    snprintf(table,       sizeof(table),       "%s/table.nbt",   tmp);
    snprintf(signed_tbl,  sizeof(signed_tbl),  "%s/signed.nbt",  tmp);
    snprintf(tampered,    sizeof(tampered),    "%s/tampered.nbt",tmp);
    snprintf(fresh_base,  sizeof(fresh_base),  "%s/fresh",       tmp);
    snprintf(fresh_priv,  sizeof(fresh_priv),  "%s/fresh.priv.pem", tmp);
    snprintf(fresh_pub,   sizeof(fresh_pub),   "%s/fresh.pub.pem",  tmp);
    snprintf(fresh_signed,sizeof(fresh_signed),"%s/fresh.nbt",   tmp);
    snprintf(fake_nbm,    sizeof(fake_nbm),    "%s/fake.nbm",    tmp);
    snprintf(fake_txt,    sizeof(fake_txt),    "%s/notes.txt",   tmp);

    /* ------------------------------------------------------------
     * mknbt: create / add / list
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "mknbt", "create", table, NULL };
        check_eq("mknbt create", run_tool("mknbt", argv), 0);
    }

    check("create writes an empty table "
          "(header+metadata+security)",
          file_size(table)
              == (long)(sizeof(NBT_HEADER) + sizeof(NBT_METADATA)
                        + sizeof(NBT_SECURITY)));

    {
        char *argv[] = { "mknbt", "add", table,
                         "--name", "TestOS",
                         "--nbm", "manifest/test.nbm",
                         "--priority", "1",
                         "--active",
                         NULL };
        check_eq("mknbt add", run_tool("mknbt", argv), 0);
    }

    sz_table = file_size(table);
    check("add grows the table", sz_table > 840);

    {
        char *argv[] = { "mknbt", "list", table, NULL };
        check_eq("mknbt list", run_tool("mknbt", argv), 0);
    }

    /* ------------------------------------------------------------
     * nbt-sign: sign, verify, idempotent re-sign
     * ------------------------------------------------------------ */

    check_eq("copy the table for signing",
             copy_file(table, signed_tbl), 0);

    {
        char *argv[] = { "nbt-sign", "-in", signed_tbl,
                         "-key", NBT_SECKEYDIR "/signing.priv.pem",
                         NULL };
        check_eq("nbt-sign signs a .nbt",
                 run_tool("nbt-sign", argv), 0);
    }

    sz_signed = file_size(signed_tbl);
    check("signing appends exactly one NEB_SIG_BLOCK",
          sz_signed == sz_table + NEB_SIG_BLOCK_SIZE);

    {
        char *argv[] = { "nbt-sign", "-in", signed_tbl,
                         "-key", NBT_SECKEYDIR "/signing.priv.pem",
                         NULL };
        check_eq("nbt-sign re-sign (idempotent)",
                 run_tool("nbt-sign", argv), 0);
    }

    sz_resigned = file_size(signed_tbl);
    check("re-signing does not stack blocks",
          sz_resigned == sz_signed);

    /* ------------------------------------------------------------
     * nbt-verify: boot anchor + explicit key
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbt-verify", signed_tbl, NULL };
        check_eq("nbt-verify passes against the boot anchor",
                 run_tool("nbt-verify", argv), 0);
    }

    {
        char *argv[] = { "nbt-verify", "-in", signed_tbl,
                         "-key", NBT_SECKEYDIR "/signing.pub.pem",
                         NULL };
        check_eq("nbt-verify passes with the explicit nbt pubkey",
                 run_tool("nbt-verify", argv), 0);
    }

    /* A signature is not a parse: mknbt must still read the signed
     * file (the 160-byte trailer sits outside the table). */
    {
        char *argv[] = { "mknbt", "list", signed_tbl, NULL };
        check_eq("mknbt list reads a signed file",
                 run_tool("mknbt", argv), 0);
    }

    /* ------------------------------------------------------------
     * Tampering: verify fails, re-sign refuses
     * ------------------------------------------------------------ */

    check_eq("copy the signed file for tampering",
             copy_file(signed_tbl, tampered), 0);
    check_eq("flip a payload byte",
             flip_byte(tampered, 64), 0);

    {
        char *argv[] = { "nbt-verify", tampered, NULL };
        check_eq("nbt-verify fails on a tampered file",
                 run_tool("nbt-verify", argv), 1);
    }

    {
        char *argv[] = { "nbt-sign", "-in", tampered,
                         "-key", NBT_SECKEYDIR "/signing.priv.pem",
                         NULL };
        check_eq("nbt-sign refuses a file modified after signing",
                 run_tool("nbt-sign", argv), 1);
    }

    /* ------------------------------------------------------------
     * nbt-verify: unsigned file fails closed
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbt-verify", table, NULL };
        check_eq("nbt-verify fails on an unsigned table",
                 run_tool("nbt-verify", argv), 1);
    }

    /* ------------------------------------------------------------
     * nbt-sign -keygen: fresh pair, right permissions, right anchor
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbt-sign", "-keygen", fresh_base, NULL };
        check_eq("nbt-sign -keygen",
                 run_tool("nbt-sign", argv), 0);
    }

    check("fresh private key created", file_size(fresh_priv) > 0);
    check("fresh public key created",  file_size(fresh_pub)  > 0);

    if(stat(fresh_priv, &st) == 0)
    {
        check("fresh private key mode 0600",
              (st.st_mode & 0777) == 0600);
    }
    else
    {
        check("fresh private key mode 0600", 0);
    }

    /*
     * The fresh pair is NOT the boot anchor: a file signed with it
     * must fail the default check and pass only with -key. That is
     * the per-format trust model exercised end to end.
     */
    {
        char *argv[] = { "mknbt", "create", fresh_signed, NULL };
        check_eq("mknbt create for the fresh-key case",
                 run_tool("mknbt", argv), 0);
    }

    {
        char *argv[] = { "nbt-sign", "-in", fresh_signed,
                         "-key", fresh_priv, NULL };
        check_eq("nbt-sign with the fresh key",
                 run_tool("nbt-sign", argv), 0);
    }

    {
        char *argv[] = { "nbt-verify", fresh_signed, NULL };
        check_eq("boot anchor rejects a fresh-key signature",
                 run_tool("nbt-verify", argv), 1);
    }

    {
        char *argv[] = { "nbt-verify", "-in", fresh_signed,
                         "-key", fresh_pub, NULL };
        check_eq("explicit fresh key accepts its own signature",
                 run_tool("nbt-verify", argv), 0);
    }

    /* ------------------------------------------------------------
     * Gates: usage errors and format ownership
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbt-sign", "-in", signed_tbl, NULL };
        check_eq("nbt-sign without -key is refused",
                 run_tool("nbt-sign", argv), 1);
    }

    {
        char *argv[] = { "nbt-sign", "-keygen", fresh_base,
                         "-in", signed_tbl, NULL };
        check_eq("nbt-sign -keygen cannot combine with -in",
                 run_tool("nbt-sign", argv), 1);
    }

    check_eq("write a fake .nbm", write_text(fake_nbm, "not an nbm"), 0);
    {
        char *argv[] = { "nbt-sign", "-in", fake_nbm,
                         "-key", NBT_SECKEYDIR "/signing.priv.pem",
                         NULL };
        check_eq("nbt-sign refuses non-.nbt input",
                 run_tool("nbt-sign", argv), 1);
    }

    check_eq("write a .txt", write_text(fake_txt, "not an nbt"), 0);
    {
        char *argv[] = { "nbt-verify", fake_txt, NULL };
        check_eq("nbt-verify refuses non-.nbt input",
                 run_tool("nbt-verify", argv), 2);
    }

    {
        char *argv[] = { "nbt-sign", "-h", NULL };
        check_eq("nbt-sign -h exits 0",
                 run_tool("nbt-sign", argv), 0);
    }

    {
        char *argv[] = { "nbt-verify", "--help", NULL };
        check_eq("nbt-verify --help exits 0",
                 run_tool("nbt-verify", argv), 0);
    }

    rm_rf(tmp);
}

/* ----------------------------------------------------------------
 * Runner
 * ---------------------------------------------------------------- */

int
main(void)
{
    /* Boot signature verification requires an explicit trusted clock. */
    neb_verify_set_time((uint64_t)time(NULL));
    printf("\nNebulon NBT Test Suite\n");
    printf("======================\n\n");

    printf("[TEST] format constants\n");    test_format_constants();
    printf("[TEST] memory primitives\n");   test_memory();
    printf("[TEST] crc32\n");               test_crc32();
    printf("[TEST] parser\n");              test_parse();
    printf("[TEST] validation\n");          test_validate();
    printf("[TEST] writer + round-trip\n"); test_write_roundtrip();

    test_repo_nbt_key_matches_boot_anchor();
    test_signed_table_loader_interop();

    test_tools();

    printf("\n--------------------------------\n");
    printf(" %d checks, %d failures\n", g_checks, g_failures);
    printf("--------------------------------\n");

    if(g_failures != 0)
    {
        printf("FAILED: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }

    printf("ALL TESTS PASSED\n");
    return 0;
}
