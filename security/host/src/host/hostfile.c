/*
 * hostfile.c - shared file helpers for the NBM host tools.
 *
 * See hostfile.h. Nothing here is cryptographic: it is pure stdio
 * plumbing shared by nbm-sign, nbm-verify, nbm-encrypt, nbm-decrypt.
 */

#include "hostfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>   /* strcasecmp() */


uint8_t *
neb_host_read_file(const char *path, size_t *out_size)
{
    FILE *f;
    long sz;
    uint8_t *buf;
    size_t got;

    if (path == NULL || out_size == NULL) {
        fprintf(stderr, "error: internal: read_file called with NULL\n");
        return NULL;
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "error: cannot open '%s'\n", path);
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "error: cannot seek '%s'\n", path);
        fclose(f);
        return NULL;
    }

    sz = ftell(f);
    if (sz <= 0) {
        fprintf(stderr, "error: '%s' is empty or unreadable\n", path);
        fclose(f);
        return NULL;
    }

    if (fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "error: cannot rewind '%s'\n", path);
        fclose(f);
        return NULL;
    }

    buf = malloc((size_t)sz);
    if (buf == NULL) {
        fprintf(stderr, "error: out of memory reading '%s' (%ld bytes)\n",
                path, sz);
        fclose(f);
        return NULL;
    }

    got = fread(buf, 1, (size_t)sz, f);
    fclose(f);

    if (got != (size_t)sz) {
        fprintf(stderr, "error: short read on '%s' (%zu of %ld bytes)\n",
                path, got, sz);
        free(buf);
        return NULL;
    }

    *out_size = (size_t)sz;
    return buf;
}


int
neb_host_write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f;
    size_t put;

    if (path == NULL || data == NULL) {
        fprintf(stderr, "error: internal: write_file called with NULL\n");
        return -1;
    }

    f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "error: cannot create '%s'\n", path);
        return -1;
    }

    put = fwrite(data, 1, size, f);
    if (put != size) {
        fprintf(stderr, "error: short write on '%s' (%zu of %zu bytes)\n",
                path, put, size);
        fclose(f);
        return -1;
    }

    if (fclose(f) != 0) {
        fprintf(stderr, "error: cannot close '%s'\n", path);
        return -1;
    }

    return 0;
}


int
neb_host_has_ext(const char *path, const char *ext)
{
    size_t path_len;
    size_t ext_len;

    if (path == NULL || ext == NULL) {
        return 0;
    }

    path_len = strlen(path);
    ext_len = strlen(ext);

    if (path_len <= ext_len) {
        return 0;
    }

    return strcasecmp(path + path_len - ext_len, ext) == 0;
}


int
neb_host_drop_ext(const char *path, const char *ext,
                  char *out, size_t out_size)
{
    size_t path_len;
    size_t ext_len;
    size_t keep;

    if (path == NULL || ext == NULL || out == NULL || out_size == 0) {
        return -1;
    }

    path_len = strlen(path);
    ext_len = strlen(ext);

    if (path_len <= ext_len) {
        return -1;
    }

    if (strcasecmp(path + path_len - ext_len, ext) != 0) {
        return -1;
    }

    keep = path_len - ext_len;
    if (keep >= out_size) {
        return -1;
    }

    memcpy(out, path, keep);
    out[keep] = '\0';
    return 0;
}


int
neb_host_read_head(const char *path, void *buf, size_t len)
{
    FILE *f;
    size_t got;

    if (path == NULL || buf == NULL || len == 0) {
        return -1;
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "error: cannot open '%s'\n", path);
        return -1;
    }

    got = fread(buf, 1, len, f);
    fclose(f);

    if (got != len) {
        fprintf(stderr, "error: '%s' is shorter than %zu bytes\n", path, len);
        return -1;
    }

    return 0;
}
