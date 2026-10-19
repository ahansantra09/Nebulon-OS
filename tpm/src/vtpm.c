/*
 * vtpm.c - Nebulon software Virtual TPM implementation (host only).
 *
 * State layout (dir and keys/ at mode 0700, private files 0600):
 *
 *   <dir>/index                     one record per key:
 *                                   name|type|key_id|created|wrapped|wrapkey
 *   <dir>/keys/<name>.priv.pem      signing private key  (0600)
 *   <dir>/keys/<name>.pub.pem       signing public key   (0644)
 *   <dir>/keys/<name>.key           storage/wrapping material, 32 raw B
 *   <dir>/keys/<name>.wrap          wrapped storage key, VTWP blob
 *
 * Every file store is atomic (tmp + rename); every load validates
 * before use.  A corrupted index fails every operation with a clear
 * error - the tool never guesses, never repairs silently and never
 * emits partial key listings.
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
#include <openssl/kdf.h>

/* OpenSSL 3.6 renamed EVP_PKEY_CTX_hkdf_md -> EVP_PKEY_CTX_set_hkdf_md;
 * keep building against 1.1.1-era headers too. */
#ifndef EVP_PKEY_CTX_hkdf_md
#define EVP_PKEY_CTX_hkdf_md EVP_PKEY_CTX_set_hkdf_md
#endif
#include <openssl/rand.h>
#include <openssl/err.h>

#define VTPM_WRAP_SALT "neb-vtpm-wrap-v1"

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

/* One-%s error helper (strerrno strings, names, ...). */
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

    return (env != NULL && env[0] != '\0') ? env : "./TPM/virtual";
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
        set_errf(err, errsz, "cannot create state directory: %s", strerror(errno));
        return -1;
    }
    if (chmod(dir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot restrict state directory: %s", strerror(errno));
        return -1;
    }
    keys_dir(dir, kdir);
    if (mkdir_p(kdir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot create key directory: %s", strerror(errno));
        return -1;
    }
    if (chmod(kdir, 0700) != 0)
    {
        set_errf(err, errsz, "cannot restrict key directory: %s", strerror(errno));
        return -1;
    }
    return 0;
}

/* ---------------- index ---------------- */

const char *
vtpm_key_type_name(VTPM_KEY_TYPE t)
{
    switch (t)
    {
    case VTPM_KEY_SIGNING:  return "signing";
    case VTPM_KEY_STORAGE:  return "storage";
    case VTPM_KEY_WRAPPING: return "wrapping";
    }
    return "?";
}

int
vtpm_key_type_parse(const char *s, VTPM_KEY_TYPE *out)
{
    if (s == NULL)
    {
        return -1;
    }
    if (strcmp(s, "signing") == 0)
    {
        *out = VTPM_KEY_SIGNING;
        return 0;
    }
    if (strcmp(s, "storage") == 0)
    {
        *out = VTPM_KEY_STORAGE;
        return 0;
    }
    if (strcmp(s, "wrapping") == 0)
    {
        *out = VTPM_KEY_WRAPPING;
        return 0;
    }
    return -1;
}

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

static int
parse_index_line(const char *line, VTPM_KEY *k)
{
    char buf[512];
    char *f[6];
    int i;
    VTPM_KEY_TYPE t;

    if (snprintf(buf, sizeof(buf), "%s", line) >= (int)sizeof(buf))
    {
        return -1;
    }
    {
        char *save = NULL;
        char *tok = strtok_r(buf, "|", &save);

        for (i = 0; i < 6 && tok != NULL; i++)
        {
            f[i] = tok;
            tok = strtok_r(NULL, "|", &save);
        }
        if (i != 6 || tok != NULL)
        {
            return -1;                      /* wrong field count */
        }
    }
    memset(k, 0, sizeof(*k));
    if (vtpm_validate_name(f[0], NULL, 0) != 0 ||
        vtpm_key_type_parse(f[1], &t) != 0)
    {
        return -1;
    }
    k->type = t;
    snprintf(k->name, sizeof(k->name), "%s", f[0]);
    if (strlen(f[2]) != 16)
    {
        return -1;
    }
    snprintf(k->key_id, sizeof(k->key_id), "%s", f[2]);
    if (strlen(f[3]) >= VTPM_CREATED_MAX)
    {
        return -1;
    }
    snprintf(k->created, sizeof(k->created), "%s", f[3]);
    if (strcmp(f[4], "0") != 0 && strcmp(f[4], "1") != 0)
    {
        return -1;
    }
    k->wrapped = atoi(f[4]);
    if (k->wrapped)
    {
        if (k->type != VTPM_KEY_STORAGE ||
            vtpm_validate_name(f[5], NULL, 0) != 0)
        {
            return -1;
        }
        snprintf(k->wrap_key, sizeof(k->wrap_key), "%s", f[5]);
    }
    else
    {
        snprintf(k->wrap_key, sizeof(k->wrap_key), "%s", "-");
    }
    return 0;
}

static int
index_serialize(const VTPM_KEY *keys, int n, char **out)
{
    size_t cap = (size_t)n * 256u + 64u;
    char *buf = malloc(cap);
    size_t used = 0;
    int i;

    if (buf == NULL)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        int w = snprintf(buf + used, cap - used,
                         "%s|%s|%s|%s|%d|%s\n",
                         keys[i].name,
                         vtpm_key_type_name(keys[i].type),
                         keys[i].key_id,
                         keys[i].created,
                         keys[i].wrapped,
                         keys[i].wrap_key);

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
 * line fails the load: the store is treated as corrupt. */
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
                "cannot read state index (corrupt or unreadable): %s", strerror(errno));
        return -1;
    }
    line = strtok_r((char *)data, "\n", &save);
    while (line != NULL)
    {
        VTPM_KEY k;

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
        if (n >= max)
        {
            set_err(err, errsz, "state corrupt: index has too many "
                    "records");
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
        set_errf(err, errsz, "cannot persist state index: %s", strerror(errno));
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

static int
mode_too_open(const struct stat *st, mode_t want)
{
    return (st->st_mode & 0777) != want;
}

int
vtpm_check_store(const char *dir, char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    int n;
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
        set_errf(err, errsz, "state directory missing: %s", strerror(errno));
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
        const char *ext = (keys[i].type == VTPM_KEY_SIGNING) ?
                          ".priv.pem" :
                          (keys[i].wrapped ? ".wrap" : ".key");

        key_path(dir, keys[i].name, ext, path);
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
        if (keys[i].type == VTPM_KEY_SIGNING)
        {
            key_path(dir, keys[i].name, ".pub.pem",
                     path);
            if (stat(path, &st) != 0)
            {
                snprintf(err, errsz, "state corrupt: public key "
                         "file for '%s' is missing", keys[i].name);
                return -1;
            }
        }
    }
    return 0;
}

/* ---------------- HKDF + AES-256-GCM ---------------- */

static int
hkdf_derive(const uint8_t *ikm, size_t ikm_len,
            const char *salt, const char *info, uint8_t out[32])
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, NULL);
    size_t outlen = 32;
    int ok;

    if (ctx == NULL)
    {
        return -1;
    }
    ok = (EVP_PKEY_derive_init(ctx) > 0 &&
          EVP_PKEY_CTX_hkdf_md(ctx, EVP_sha256()) > 0 &&
          EVP_PKEY_CTX_set1_hkdf_salt(ctx, (const uint8_t *)salt,
                                      strlen(salt)) > 0 &&
          EVP_PKEY_CTX_set1_hkdf_key(ctx, ikm, ikm_len) > 0 &&
          EVP_PKEY_CTX_add1_hkdf_info(ctx, (const uint8_t *)info,
                                      strlen(info)) > 0 &&
          EVP_PKEY_derive(ctx, out, &outlen) > 0 && outlen == 32);
    EVP_PKEY_CTX_free(ctx);
    return ok ? 0 : -1;
}

static int
gcm_seal(const uint8_t kek[32], const uint8_t nonce[12],
         const uint8_t *pt, size_t ptlen, uint8_t tag[16],
         uint8_t *ct)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int len = 0;
    int len2 = 0;
    int ok = 0;

    if (c == NULL ||
        EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1 ||
        EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1 ||
        EVP_EncryptInit_ex(c, NULL, NULL, kek, nonce) != 1 ||
        EVP_EncryptUpdate(c, ct, &len, pt, (int)ptlen) != 1 ||
        EVP_EncryptFinal_ex(c, ct + len, &len2) != 1 ||
        (size_t)(len + len2) != ptlen ||
        EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) != 1)
    {
        goto out;
    }
    ok = 1;
out:
    EVP_CIPHER_CTX_free(c);
    return ok ? 0 : -1;
}

static int
gcm_open(const uint8_t kek[32], const uint8_t nonce[12],
         const uint8_t tag[16], const uint8_t *ct, size_t ctlen,
         uint8_t *pt)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int len = 0;
    int len2 = 0;
    int ok = 0;

    if (c == NULL ||
        EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1 ||
        EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1 ||
        EVP_DecryptInit_ex(c, NULL, NULL, kek, nonce) != 1 ||
        EVP_DecryptUpdate(c, pt, &len, ct, (int)ctlen) != 1 ||
        EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16,
                            (void *)tag) != 1 ||
        EVP_DecryptFinal_ex(c, pt + len, &len2) != 1)
    {
        goto out;                           /* tag mismatch lands here */
    }
    ok = 1;
out:
    EVP_CIPHER_CTX_free(c);
    return ok ? 0 : -1;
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

/* Signing key: Ed25519, PKCS#8 PEM pair written directly (same
 * encoding convention as boot key-management's pem.c, but with
 * vTPM-appropriate output - this tool never touches the boot
 * chain). */
static int
add_signing_key(const char *dir, const char *name, char key_id[VTPM_KEY_ID_HEX],
                char *err, size_t errsz)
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
        memcpy(key_id, full, VTPM_KEY_ID_HEX - 1); /* 16 hex chars + NUL */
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
        set_errf(err, errsz, "cannot write private key file: %s", strerror(errno));
        goto out;
    }
    BIO_free(bio);
    bio = NULL;

    /* public key (0644) */
    bio = BIO_new(BIO_s_mem());
    if (bio == NULL || PEM_write_bio_PUBKEY(bio, pkey) != 1)
    {
        set_err(err, errsz, "cannot encode public key PEM");
        unlink(priv_path);
        goto out;
    }
    pem_len = BIO_get_mem_data(bio, &pem);
    key_path(dir, name, ".pub.pem", pub_path);
    if (pem_len <= 0 ||
        write_file_mode(pub_path, (const uint8_t *)pem,
                        (size_t)pem_len, 0644) != 0)
    {
        set_errf(err, errsz, "cannot write public key file: %s", strerror(errno));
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
vtpm_add_key(const char *dir, const char *name, VTPM_KEY_TYPE type,
             const char *wrap_kwk, VTPM_KEY *out_info,
             char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    char dirb[VTPM_PATHBUF];
    int n = 0;
    int i;
    char key_id[VTPM_KEY_ID_HEX] = "";
    int wrapped = 0;

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;
    if (vtpm_validate_name(name, err, errsz) != 0)
    {
        return -1;
    }
    if (wrap_kwk != NULL && type != VTPM_KEY_STORAGE)
    {
        set_err(err, errsz,
                "--wrap is only valid for storage keys");
        return -1;
    }
    if (wrap_kwk != NULL && vtpm_validate_name(wrap_kwk, err, errsz) != 0)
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

    if (type == VTPM_KEY_SIGNING)
    {
        if (wrap_kwk != NULL)
        {
            set_err(err, errsz,
                    "--wrap is only valid for storage keys");
            return -1;
        }
        if (add_signing_key(dir, name, key_id, err, errsz) != 0)
        {
            return -1;
        }
    }
    else
    {
        uint8_t material[32];
        char full_id[65];

        if (RAND_bytes(material, 32) != 1)
        {
            set_err(err, errsz, "CSPRNG unavailable (RAND_bytes)");
            return -1;
        }
        sha256_hex(material, 32, full_id);
        memcpy(key_id, full_id, VTPM_KEY_ID_HEX - 1);

        if (wrap_kwk == NULL)
        {
            char path[VTPM_PATHBUF];

            key_path(dir, name, ".key", path);
            if (write_file_mode(path, material, 32, 0600) != 0)
            {
                set_errf(err, errsz, "cannot write key file: %s", strerror(errno));
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
        }
        else
        {
            /* find the wrapping key, read its material, wrap */
            const VTPM_KEY *kwk = NULL;
            char kwk_path[VTPM_PATHBUF];
            uint8_t *kwk_mat = NULL;
            size_t kwk_len = 0;
            uint8_t kek[32];
            uint8_t blob[VTPM_WRAP_SIZE];
            char path[VTPM_PATHBUF];

            for (i = 0; i < n; i++)
            {
                if (strcmp(keys[i].name, wrap_kwk) == 0)
                {
                    kwk = &keys[i];
                    break;
                }
            }
            if (kwk == NULL)
            {
                snprintf(err, errsz,
                         "wrapping key '%s' not found", wrap_kwk);
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            if (kwk->type != VTPM_KEY_WRAPPING)
            {
                snprintf(err, errsz,
                         "'%s' is a %s key, not a wrapping key",
                         wrap_kwk, vtpm_key_type_name(kwk->type));
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            key_path(dir, wrap_kwk, ".key", kwk_path);
            if (read_file_all(kwk_path, &kwk_mat, &kwk_len, 64) != 0 ||
                kwk_len != 32)
            {
                snprintf(err, errsz,
                         "cannot read wrapping key material for '%s'"
                         " (missing or corrupt)",
                         wrap_kwk);
                free(kwk_mat);
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            /* KEK = HKDF-SHA256(kwk-material, salt, info=new key
             * name): per-destination keys, no material reuse */
            if (hkdf_derive(kwk_mat, 32, VTPM_WRAP_SALT, name,
                            kek) != 0)
            {
                set_err(err, errsz, "HKDF derivation failed");
                free(kwk_mat);
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            OPENSSL_cleanse(kwk_mat, 32);
            free(kwk_mat);
            if (RAND_bytes(blob + 8, 12) != 1) /* nonce */
            {
                set_err(err, errsz,
                        "CSPRNG unavailable (RAND_bytes)");
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            if (gcm_seal(kek, blob + 8, material, 32, blob + 20,
                         blob + 36) != 0)
            {
                set_err(err, errsz, "AES-256-GCM wrap failed");
                print_openssl_errors();
                OPENSSL_cleanse(kek, sizeof(kek));
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            OPENSSL_cleanse(kek, sizeof(kek));
            memcpy(blob, VTPM_WRAP_MAGIC, 4);
            blob[4] = (uint8_t)(VTPM_WRAP_VERSION & 0xFF);
            blob[5] = 0;
            blob[6] = 0;
            blob[7] = 0;
            key_path(dir, name, ".wrap", path);
            if (write_file_mode(path, blob, sizeof(blob), 0600) != 0)
            {
                set_errf(err, errsz, "cannot write wrap blob: %s", strerror(errno));
                OPENSSL_cleanse(material, sizeof(material));
                return -1;
            }
            wrapped = 1;
        }
        OPENSSL_cleanse(material, sizeof(material));
    }

    /* append the index record (atomic whole-index rewrite) */
    {
        VTPM_KEY k;

        memset(&k, 0, sizeof(k));
        snprintf(k.name, sizeof(k.name), "%s", name);
        k.type = type;
        memcpy(k.key_id, key_id, VTPM_KEY_ID_HEX - 1);
        now_string(k.created);
        k.wrapped = wrapped;
        if (wrapped)
        {
            snprintf(k.wrap_key, sizeof(k.wrap_key), "%s", wrap_kwk);
        }
        else
        {
            snprintf(k.wrap_key, sizeof(k.wrap_key), "%s", "-");
        }
        if (n == 256)
        {
            set_err(err, errsz, "state index is full (256 keys)");
            return -1;
        }
        keys[n] = k;
        if (index_store(dir, keys, n + 1, err, errsz) != 0)
        {
            /* roll the half-created files back */
            char p[VTPM_PATHBUF];
            const char *exts[] = { ".priv.pem", ".pub.pem", ".key",
                                   ".wrap" };
            int e;

            for (e = 0; e < 4; e++)
            {
                key_path(dir, name, exts[e], p);
                unlink(p);
            }
            return -1;
        }
        if (out_info != NULL)
        {
            *out_info = k;
        }
    }
    return 0;
}

/* ---------------- unwrap verification ---------------- */

int
vtpm_unwrap_verify(const char *dir, const char *name,
                   const char *kwk_name, char *err, size_t errsz)
{
    VTPM_KEY keys[256];
    int n = 0;
    int i;
    const VTPM_KEY *target = NULL;
    const VTPM_KEY *kwk = NULL;
    uint8_t *blob = NULL;
    size_t blob_len = 0;
    uint8_t *kwk_mat = NULL;
    size_t kwk_len = 0;
    uint8_t kek[32];
    uint8_t pt[32];
    uint8_t retag[16];
    uint8_t rect[32];
    char dirb[VTPM_PATHBUF];
    char path[VTPM_PATHBUF];
    int rc = -1;

    if (bound_dir(dir, dirb, err, errsz) != 0)
    {
        return -1;
    }
    dir = dirb;

    if (vtpm_validate_name(name, err, errsz) != 0 ||
        vtpm_validate_name(kwk_name, err, errsz) != 0)
    {
        return -1;
    }
    if (index_load(dir, keys, 256, &n, err, errsz) != 0)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        if (strcmp(keys[i].name, name) == 0)
        {
            target = &keys[i];
        }
        if (strcmp(keys[i].name, kwk_name) == 0)
        {
            kwk = &keys[i];
        }
    }
    if (target == NULL)
    {
        snprintf(err, errsz, "key '%s' not found", name);
        return -1;
    }
    if (target->type != VTPM_KEY_STORAGE || !target->wrapped)
    {
        snprintf(err, errsz,
                 "'%s' is not a wrapped storage key", name);
        return -1;
    }
    if (kwk == NULL)
    {
        snprintf(err, errsz, "wrapping key '%s' not found", kwk_name);
        return -1;
    }
    if (kwk->type != VTPM_KEY_WRAPPING)
    {
        snprintf(err, errsz, "'%s' is not a wrapping key", kwk_name);
        return -1;
    }
    if (strcmp(target->wrap_key, kwk_name) != 0)
    {
        snprintf(err, errsz,
                 "'%s' was wrapped under '%s', not under '%s'",
                 name, target->wrap_key, kwk_name);
        return -1;
    }

    key_path(dir, name, ".wrap", path);
    if (read_file_all(path, &blob, &blob_len, VTPM_WRAP_SIZE) != 0 ||
        blob_len != VTPM_WRAP_SIZE)
    {
        snprintf(err, errsz,
                 "wrap blob for '%s' is missing or truncated", name);
        free(blob);
        return -1;
    }
    if (memcmp(blob, VTPM_WRAP_MAGIC, 4) != 0 ||
        blob[4] != VTPM_WRAP_VERSION || blob[5] != 0 || blob[6] != 0 ||
        blob[7] != 0)
    {
        snprintf(err, errsz,
                 "wrap blob for '%s' is corrupt (bad magic/version)",
                 name);
        free(blob);
        return -1;
    }
    key_path(dir, kwk_name, ".key", path);
    if (read_file_all(path, &kwk_mat, &kwk_len, 64) != 0 ||
        kwk_len != 32)
    {
        snprintf(err, errsz,
                 "wrapping key material for '%s' unreadable", kwk_name);
        free(blob);
        free(kwk_mat);
        return -1;
    }
    if (hkdf_derive(kwk_mat, 32, VTPM_WRAP_SALT, name, kek) != 0)
    {
        set_err(err, errsz, "HKDF derivation failed");
        goto out;
    }
    OPENSSL_cleanse(kwk_mat, 32);
    free(kwk_mat);
    kwk_mat = NULL;

    /* authenticated decrypt: a wrong KWK fails the GCM tag check */
    if (gcm_open(kek, blob + 8, blob + 20, blob + 36, 32, pt) != 0)
    {
        snprintf(err, errsz,
                 "verification failed: tag mismatch under '%s' "
                 "(wrong wrapping key or corrupted blob)",
                 kwk_name);
        goto out;
    }
    /* deterministic re-wrap with the stored nonce must reproduce the
     * stored ciphertext and tag exactly */
    if (gcm_seal(kek, blob + 8, pt, 32, retag, rect) != 0 ||
        memcmp(rect, blob + 36, 32) != 0 ||
        memcmp(retag, blob + 20, 16) != 0)
    {
        snprintf(err, errsz,
                 "verification failed: re-wrap mismatch (corrupted "
                 "blob)");
        goto out;
    }
    rc = 0;
out:
    OPENSSL_cleanse(kek, sizeof(kek));
    OPENSSL_cleanse(pt, sizeof(pt));
    if (kwk_mat != NULL)
    {
        OPENSSL_cleanse(kwk_mat, 32);
        free(kwk_mat);
    }
    if (blob != NULL)
    {
        OPENSSL_cleanse(blob, blob_len);
        free(blob);
    }
    return rc;
}
