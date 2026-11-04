/*
 * vtpm.c - Nebulon software Virtual TPM implementation (host only).
 *
 * A deliberately tiny named-key store: one key type (Ed25519 PEM
 * pair), no wrapping/unwrapping crypto, no key hierarchy.
 *
 * State layout (dir and keys/ at mode 0700, private files 0600):
 *
 *   <dir>/index                     one record per key:
 *                                   name|key_id|created
 *   <dir>/keys/<name>.priv.pem      private key (0600)
 *   <dir>/keys/<name>.pub.pem       public key  (0644)
 *
 * Every file store is atomic (tmp + rename); every load validates
 * before use.  A corrupted index fails every operation with a clear
 * error - the tool never guesses, never repairs silently and never
 * emits partial key listings.
 *
 * Removal rewrites the index first: a crash can only leave orphan
 * key files (harmless), never an index entry whose files are gone.
 */

#include "vtpm.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <sys/stat.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/err.h>

/* Derived path buffers hold dir + suffix without tripping
 * -Wformat-truncation. */
#define VTPM_PATHBUF (PATH_MAX + 160)

/* Fixed-message error helper. */
static void
set_err(char *err, size_t errsz, const char *msg)
{
    if (err != NULL && errsz > 0)
    {
        snprintf(err, errsz, "%s", msg);
    }
}

/* One-%s error helper (strerror strings, names, ...). */
static void
set_errf(char *err, size_t errsz, const char *fmt, const char *a)
{
    if (err != NULL && errsz > 0)
    {
        snprintf(err, errsz, fmt, (a != NULL) ? a : "");
    }
}

static void
print_openssl_errors(void)
{
    unsigned long e;

    while ((e = ERR_get_error()) != 0)
    {
        char buf[256];

        ERR_error_string_n(e, buf, sizeof(buf));
        fprintf(stderr, "  openssl: %s\n", buf);
    }
}

/* ---------------- small helpers ---------------- */

static int
mkdir_p(const char *path, mode_t mode)
{
    char buf[VTPM_PATHBUF];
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

static void
sha256_hex(const uint8_t *data, size_t len, char out[65])
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char d[32];
    unsigned int dl = 0;
    unsigned int i;

    if (ctx == NULL || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, data, len) != 1 ||
        EVP_DigestFinal_ex(ctx, d, &dl) != 1 || dl != 32)
    {
        memset(out, '0', 64);
        out[64] = '\0';
        EVP_MD_CTX_free(ctx);
        return;
    }
    for (i = 0; i < 32; i++)
    {
        snprintf(out + 2 * i, 3, "%02x", d[i]);
    }
    out[64] = '\0';
    EVP_MD_CTX_free(ctx);
}

static int
write_file_mode(const char *path, const uint8_t *buf, size_t len,
                mode_t mode)
{
    char tmp[VTPM_PATHBUF];
    int fd;

    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
    {
        return -1;
    }
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0)
    {
        return -1;
    }
    if (len > 0)
    {
        size_t done = 0;

        while (done < len)
        {
            ssize_t w = write(fd, buf + done, len - done);

            if (w <= 0)
            {
                close(fd);
                unlink(tmp);
                return -1;
            }
            done += (size_t)w;
        }
    }
    if (fchmod(fd, mode) != 0 || fsync(fd) != 0 || close(fd) != 0)
    {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0)
    {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int
read_file_all(const char *path, uint8_t **out, size_t *out_len,
              size_t cap)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    size_t got = 0;

    if (f == NULL)
    {
        return -1;
    }
    buf = malloc(cap > 0 ? cap : 1);
    if (buf == NULL)
    {
        fclose(f);
        return -1;
    }
    for (;;)
    {
        size_t r = fread(buf + got, 1, cap - got, f);

        got += r;
        if (r == 0)
        {
            break;                          /* EOF (or read error;
                                             * callers re-validate
                                             * lengths anyway) */
        }
        if (got == cap)
        {
            /* exactly `cap` bytes is a valid fit; anything more is
             * oversized -> treat as corrupt */
            int c = fgetc(f);

            if (c != EOF)
            {
                fclose(f);
                free(buf);
                return -1;
            }
            break;
        }
    }
    fclose(f);
    *out = buf;
    *out_len = got;
    return 0;
}

/* ---------------- paths / store ---------------- */

const char *
vtpm_state_dir_default(void)
{
    const char *env = getenv("NEB_VTPM_DIR");

    return (env != NULL && env[0] != '\0') ? env : "./vm/tpm-state";
}

/* Copy the state dir into a bounded buffer so every derived-path
 * snprintf() below is provably safe (and provable to the compiler).
 * Callers rebind their local `dir` to the copy. */
static int
bound_dir(const char *dir, char out[VTPM_PATHBUF],
          char *err, size_t errsz)
{
    size_t len;

    if (dir == NULL)
    {
        set_err(err, errsz, "empty state directory");
        return -1;
    }
    len = strlen(dir);
    if (len == 0 || len >= VTPM_PATHBUF)
    {
        set_err(err, errsz, "state directory path out of range");
        return -1;
    }
    memcpy(out, dir, len + 1);
    return 0;
}

/* Hard clamp for the derived-path builders: GCC cannot see through
 * raw const char* parameters, so every component is bounded by hand
 * and the paths are constructed with plain memcpy (worst case
 * 4096 + 6 + 64 + 16 = 4182 < VTPM_PATHBUF). */
#define VTPM_DIR_MAX 4096

static void
index_path(const char *dir, char out[VTPM_PATHBUF])
{
    size_t dl = strlen(dir);

    if (dl > VTPM_DIR_MAX)
    {
        dl = VTPM_DIR_MAX;
    }
    memcpy(out, dir, dl);
    memcpy(out + dl, "/index", 7);         /* incl. NUL */
}

static void
keys_dir(const char *dir, char out[VTPM_PATHBUF])
{
    size_t dl = strlen(dir);

    if (dl > VTPM_DIR_MAX)
    {
        dl = VTPM_DIR_MAX;
    }
    memcpy(out, dir, dl);
    memcpy(out + dl, "/keys", 6);          /* incl. NUL */
}

static void
key_path(const char *dir, const char *name, const char *ext,
         char out[VTPM_PATHBUF])
{
    size_t dl = strlen(dir);
    size_t nl = strlen(name);
    size_t el = strlen(ext);

    if (dl > VTPM_DIR_MAX)
    {
        dl = VTPM_DIR_MAX;
    }
    if (nl > VTPM_MAX_NAME)
    {
        nl = VTPM_MAX_NAME;
    }
    if (el > 16)
    {
        el = 16;
    }
    memcpy(out, dir, dl);
    memcpy(out + dl, "/keys/", 6);
    memcpy(out + dl + 6, name, nl);
    memcpy(out + dl + 6 + nl, ext, el);
    out[dl + 6 + nl + el] = '\0';
}

int
vtpm_state_open(const char *dir, char *err, size_t errsz)
{
    char dirb[VTPM_PATHBUF];
    char kdir[VTPM_PATHBUF];
    struct stat st;

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;
    if (stat(dir, &st) == 0 && !S_ISDIR(st.st_mode))
    {
        set_errf(err, errsz,
                "state path '%s' exists and is not a directory",
                dir);
        return -1;
    }
    if (mkdir_p(dir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot create state directory: %s",
                 strerror(errno));
        return -1;
    }
    if (chmod(dir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot restrict state directory: %s",
                 strerror(errno));
        return -1;
    }
    keys_dir(dir, kdir);
    if (stat(kdir, &st) == 0 && !S_ISDIR(st.st_mode))
    {
        set_err(err, errsz,
                "key path exists and is not a directory");
        return -1;
    }
    if (mkdir_p(kdir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot create key directory: %s",
                 strerror(errno));
        return -1;
    }
    if (chmod(kdir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot restrict key directory: %s",
                 strerror(errno));
        return -1;
    }
    return 0;
}

/* ---------------- name validation ---------------- */

int
vtpm_validate_name(const char *name, char *err, size_t errsz)
{
    size_t len;
    size_t i;

    if (name == NULL || name[0] == '\0')
    {
        set_err(err, errsz, "key name must not be empty");
        return -1;
    }
    len = strlen(name);
    if (len > VTPM_MAX_NAME)
    {
        set_err(err, errsz, "key name longer than 64 bytes");
        return -1;
    }
    if (name[0] == '.')
    {
        set_err(err, errsz,
                "key name must not start with '.' (no hidden files)");
        return -1;
    }
    for (i = 0; i < len; i++)
    {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-'))
        {
            set_err(err, errsz,
                    "key name may only contain letters, digits, "
                    "'.', '_' and '-'");
            return -1;
        }
    }
    return 0;
}

/* ---------------- index ---------------- */

/* Exactly 16 lowercase hex chars (the key_id fingerprint). */
static int
is_key_id(const char *s)
{
    int i;

    if (strlen(s) != VTPM_KEY_ID_HEX - 1)
    {
        return 0;
    }
    for (i = 0; i < VTPM_KEY_ID_HEX - 1; i++)
    {
        char c = s[i];

        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
        {
            return 0;
        }
    }
    return 1;
}

/* One record: name|key_id|created. */
static int
parse_index_line(const char *line, VTPM_KEY *k)
{
    char buf[512];
    char *f[3];
    int i;

    if (snprintf(buf, sizeof(buf), "%s", line) >= (int)sizeof(buf))
    {
        return -1;
    }
    {
        char *save = NULL;
        char *tok = strtok_r(buf, "|", &save);

        for (i = 0; i < 3 && tok != NULL; i++)
        {
            f[i] = tok;
            tok = strtok_r(NULL, "|", &save);
        }
        if (i != 3 || tok != NULL)
        {
            return -1;                      /* wrong field count */
        }
    }
    if (vtpm_validate_name(f[0], NULL, 0) != 0 ||
        !is_key_id(f[1]) || f[2][0] == '\0' ||
        strlen(f[2]) >= VTPM_CREATED_MAX)
    {
        return -1;
    }
    memset(k, 0, sizeof(*k));
    snprintf(k->name, sizeof(k->name), "%s", f[0]);
    snprintf(k->key_id, sizeof(k->key_id), "%s", f[1]);
    snprintf(k->created, sizeof(k->created), "%s", f[2]);
    return 0;
}

static int
index_serialize(const VTPM_KEY *keys, int n, char **out)
{
    size_t cap = (size_t)n * 192u + 64u;
    char *buf = malloc(cap);
    size_t used = 0;
    int i;

    if (buf == NULL)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        int w = snprintf(buf + used, cap - used, "%s|%s|%s\n",
                         keys[i].name, keys[i].key_id, keys[i].created);

        if (w < 0 || (size_t)w >= cap - used)
        {
            free(buf);
            return -1;
        }
        used += (size_t)w;
    }
    *out = buf;
    return 0;
}

/* Load + validate the whole index.  n==0 when absent.  A single bad
 * line - or a name listed twice - fails the load: the store is
 * treated as corrupt. */
static int
index_load(const char *dir, VTPM_KEY *keys, int max, int *count,
           char *err, size_t errsz)
{
    char path[VTPM_PATHBUF];
    uint8_t *data = NULL;
    size_t len = 0;
    char *save = NULL;
    char *line;
    int n = 0;

    *count = 0;
    index_path(dir, path);
    if (read_file_all(path, &data, &len, 1024 * 1024) != 0)
    {
        if (errno == ENOENT)
        {
            return 0;                       /* empty store */
        }
        set_errf(err, errsz,
                 "cannot read state index (corrupt or unreadable): %s",
                 strerror(errno));
        return -1;
    }
    line = strtok_r((char *)data, "\n", &save);
    while (line != NULL)
    {
        VTPM_KEY k;
        int j;

        if (line[0] == '\0')
        {
            line = strtok_r(NULL, "\n", &save);
            continue;
        }
        if (parse_index_line(line, &k) != 0)
        {
            set_err(err, errsz,
                    "state corrupt: index record is not parseable "
                    "(refusing to operate on a damaged store)");
            free(data);
            return -1;
        }
        for (j = 0; j < n; j++)
        {
            if (strcmp(keys[j].name, k.name) == 0)
            {
                set_err(err, errsz,
                        "state corrupt: index lists the same key "
                        "name twice");
                free(data);
                return -1;
            }
        }
        if (n >= max)
        {
            set_err(err, errsz,
                    "state corrupt: index has too many records");
            free(data);
            return -1;
        }
        keys[n++] = k;
        line = strtok_r(NULL, "\n", &save);
    }
    free(data);
    *count = n;
    return 0;
}

static int
index_store(const char *dir, const VTPM_KEY *keys, int n,
            char *err, size_t errsz)
{
    char path[VTPM_PATHBUF];
    char *text = NULL;

    if (index_serialize(keys, n, &text) != 0)
    {
        set_err(err, errsz, "cannot serialize state index");
        return -1;
    }
    index_path(dir, path);
    if (write_file_mode(path, (const uint8_t *)text, strlen(text),
                        0600) != 0)
    {
        set_errf(err, errsz, "cannot persist state index: %s",
                 strerror(errno));
        free(text);
        return -1;
    }
    free(text);
    return 0;
}

int
vtpm_list_keys(const char *dir, VTPM_KEY *out, int max,
               char *err, size_t errsz)
{
    char dirb[VTPM_PATHBUF];
    int n = 0;

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    if (index_load(dirb, out, max, &n, err, errsz) != 0)
    {
        return -1;
    }
    return n;
}

/* ---------------- store health ---------------- */

/* Any permission bit outside `allowed` is "too open".  Narrower is
 * fine (a 0400 private key is still valid); wider is not. */
static int
mode_too_open(const struct stat *st, mode_t allowed)
{
    return ((st->st_mode & 0777) & ~(allowed & 0777)) != 0;
}

int
vtpm_check_store(const char *dir, char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    int n = 0;
    int i;
    struct stat st;
    char dirb[VTPM_PATHBUF];
    char path[VTPM_PATHBUF];

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;
    if (stat(dir, &st) != 0)
    {
        set_errf(err, errsz, "state directory missing: %s",
                 strerror(errno));
        return -1;
    }
    if (!S_ISDIR(st.st_mode))
    {
        set_err(err, errsz, "state path is not a directory");
        return -1;
    }
    if (mode_too_open(&st, 0700))
    {
        set_err(err, errsz,
                "state directory permissions are too open "
                "(want 0700)");
        return -1;
    }
    keys_dir(dir, path);
    if (stat(path, &st) == 0)
    {
        if (!S_ISDIR(st.st_mode))
        {
            set_err(err, errsz, "key path is not a directory");
            return -1;
        }
        if (mode_too_open(&st, 0700))
        {
            set_err(err, errsz,
                    "key directory permissions are too open "
                    "(want 0700)");
            return -1;
        }
    }
    index_path(dir, path);
    if (stat(path, &st) == 0 && mode_too_open(&st, 0600))
    {
        set_err(err, errsz, "state index permissions are too open "
                            "(want 0600)");
        return -1;
    }
    if (index_load(dir, keys, 256, &n, err, errsz) != 0)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        key_path(dir, keys[i].name, ".priv.pem", path);
        if (stat(path, &st) != 0)
        {
            snprintf(err, errsz,
                     "state corrupt: key file for '%s' is missing",
                     keys[i].name);
            return -1;
        }
        if (mode_too_open(&st, 0600))
        {
            snprintf(err, errsz,
                     "key file for '%s' is readable by others "
                     "(want 0600)", keys[i].name);
            return -1;
        }
        key_path(dir, keys[i].name, ".pub.pem", path);
        if (stat(path, &st) != 0)
        {
            snprintf(err, errsz, "state corrupt: public key file "
                                 "for '%s' is missing",
                     keys[i].name);
            return -1;
        }
    }
    return 0;
}

/* ---------------- add key ---------------- */

static void
now_string(char out[VTPM_CREATED_MAX])
{
    time_t t = time(NULL);
    struct tm tm;

    if (gmtime_r(&t, &tm) == NULL ||
        strftime(out, VTPM_CREATED_MAX, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0)
    {
        snprintf(out, VTPM_CREATED_MAX, "unknown");
    }
}

/* The one key type: Ed25519, PKCS#8 PEM pair written directly (same
 * encoding convention as boot key-management's pem.c, but with
 * vTPM-appropriate output - this tool never touches the boot
 * chain).  Private file 0600, public file 0644; a failure after the
 * private write rolls it back. */
static int
gen_keypair(const char *dir, const char *name,
            char key_id[VTPM_KEY_ID_HEX], char *err, size_t errsz)
{
    char priv_path[VTPM_PATHBUF];
    char pub_path[VTPM_PATHBUF];
    EVP_PKEY_CTX *kctx = NULL;
    EVP_PKEY *pkey = NULL;
    BIO *bio = NULL;
    char *pem = NULL;
    long pem_len = 0;
    uint8_t *der = NULL;
    int der_len;
    int rc = -1;

    kctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, NULL);
    if (kctx == NULL || EVP_PKEY_keygen_init(kctx) <= 0 ||
        EVP_PKEY_keygen(kctx, &pkey) <= 0 || pkey == NULL)
    {
        set_err(err, errsz, "Ed25519 key generation failed");
        print_openssl_errors();
        goto out;
    }

    der_len = i2d_PUBKEY(pkey, &der);
    if (der_len <= 0)
    {
        set_err(err, errsz, "cannot encode public key");
        print_openssl_errors();
        goto out;
    }
    {
        char full[65];

        sha256_hex(der, (size_t)der_len, full);
        memcpy(key_id, full, VTPM_KEY_ID_HEX - 1); /* 16 hex chars  */
        key_id[VTPM_KEY_ID_HEX - 1] = '\0';
    }
    OPENSSL_free(der);
    der = NULL;

    /* private key (0600) */
    bio = BIO_new(BIO_s_mem());
    if (bio == NULL || PEM_write_bio_PrivateKey(bio, pkey, NULL, NULL,
                                                0, NULL, NULL) != 1)
    {
        set_err(err, errsz, "cannot encode private key PEM");
        print_openssl_errors();
        goto out;
    }
    pem_len = BIO_get_mem_data(bio, &pem);
    key_path(dir, name, ".priv.pem", priv_path);
    if (pem_len <= 0 ||
        write_file_mode(priv_path, (const uint8_t *)pem,
                        (size_t)pem_len, 0600) != 0)
    {
        set_errf(err, errsz, "cannot write private key file: %s",
                 strerror(errno));
        goto out;
    }
    BIO_free(bio);
    bio = NULL;

    /* public key (0644) */
    bio = BIO_new(BIO_s_mem());
    if (bio == NULL || PEM_write_bio_PUBKEY(bio, pkey) != 1)
    {
        set_err(err, errsz, "cannot encode public key PEM");
        print_openssl_errors();
        unlink(priv_path);
        goto out;
    }
    pem_len = BIO_get_mem_data(bio, &pem);
    key_path(dir, name, ".pub.pem", pub_path);
    if (pem_len <= 0 ||
        write_file_mode(pub_path, (const uint8_t *)pem,
                        (size_t)pem_len, 0644) != 0)
    {
        set_errf(err, errsz, "cannot write public key file: %s",
                 strerror(errno));
        unlink(priv_path);
        goto out;
    }
    rc = 0;
out:
    BIO_free(bio);
    EVP_PKEY_free(pkey);
    EVP_PKEY_CTX_free(kctx);
    return rc;
}

int
vtpm_add_key(const char *dir, const char *name, VTPM_KEY *out_info,
             char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    char dirb[VTPM_PATHBUF];
    int n = 0;
    int i;
    char key_id[VTPM_KEY_ID_HEX] = "";

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;
    if (vtpm_validate_name(name, err, errsz) != 0)
    {
        return -1;
    }
    if (vtpm_state_open(dir, err, errsz) != 0)
    {
        return -1;
    }
    if (index_load(dir, keys, 256, &n, err, errsz) != 0)
    {
        return -1;                          /* fail safe on corruption */
    }
    if (n >= 256)
    {
        set_err(err, errsz, "state index is full (256 keys)");
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        if (strcmp(keys[i].name, name) == 0)
        {
            set_errf(err, errsz,
                     "a key named '%s' already exists (duplicate "
                     "names are rejected)",
                     name);
            return -1;
        }
    }

    if (gen_keypair(dir, name, key_id, err, errsz) != 0)
    {
        return -1;
    }

    /* append the index record (atomic whole-index rewrite) */
    {
        VTPM_KEY k;

        memset(&k, 0, sizeof(k));
        snprintf(k.name, sizeof(k.name), "%s", name);
        memcpy(k.key_id, key_id, VTPM_KEY_ID_HEX - 1); /* 16 hex,
                                                        * k zeroed so
                                                        * the NUL
                                                        * stays */
        now_string(k.created);
        keys[n] = k;
        if (index_store(dir, keys, n + 1, err, errsz) != 0)
        {
            /* roll the half-created files back */
            char p[VTPM_PATHBUF];

            key_path(dir, name, ".priv.pem", p);
            unlink(p);
            key_path(dir, name, ".pub.pem", p);
            unlink(p);
            return -1;
        }
        if (out_info != NULL)
        {
            *out_info = k;
        }
    }
    return 0;
}

/* ---------------- remove key ---------------- */

int
vtpm_remove_key(const char *dir, const char *name,
                char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    char dirb[VTPM_PATHBUF];
    char path[VTPM_PATHBUF];
    int n = 0;
    int i;
    int found = -1;

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;
    if (vtpm_validate_name(name, err, errsz) != 0)
    {
        return -1;
    }
    if (index_load(dir, keys, 256, &n, err, errsz) != 0)
    {
        return -1;                          /* fail safe on corruption */
    }
    for (i = 0; i < n; i++)
    {
        if (strcmp(keys[i].name, name) == 0)
        {
            found = i;
            break;
        }
    }
    if (found < 0)
    {
        set_errf(err, errsz, "key '%s' not found", name);
        return -1;
    }

    /* Index first: a crash from here on can only orphan key files
     * (harmless), never leave an index entry without its files. */
    for (i = found; i + 1 < n; i++)
    {
        keys[i] = keys[i + 1];
    }
    if (index_store(dir, keys, n - 1, err, errsz) != 0)
    {
        return -1;                          /* store untouched */
    }

    /* Then the files (ENOENT tolerated: already gone). */
    key_path(dir, name, ".priv.pem", path);
    if (unlink(path) != 0 && errno != ENOENT)
    {
        snprintf(err, errsz,
                 "key removed from the index but '%s' could not be "
                 "removed: %s", path, strerror(errno));
        return -1;
    }
    key_path(dir, name, ".pub.pem", path);
    if (unlink(path) != 0 && errno != ENOENT)
    {
        snprintf(err, errsz,
                 "key removed from the index but '%s' could not be "
                 "removed: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}
