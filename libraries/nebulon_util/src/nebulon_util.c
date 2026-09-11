/**
 * nebulon_util.c - Shared utility library implementation
 *
 * CRC32 lookup table, memory ops, string ops.
 * Used by NBT, NBM, NCFG, NVTX.
 */

#include "nebulon_util.h"

/* ================================================================
 *  CRC32 (IEEE 802.3) — lookup table
 * ================================================================ */

static uint32_t crc32_table[256];
static int      crc32_table_ready = 0;

void nebulon_crc32_build_table(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t crc = i;
        for (int j = 0; j < 8; j++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
        crc32_table[i] = crc;
    }
    crc32_table_ready = 1;
}

uint32_t nebulon_crc32_init(void)
{
    if (!crc32_table_ready)
        nebulon_crc32_build_table();
    return 0xFFFFFFFFu;
}

uint32_t nebulon_crc32_update(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    if (!crc32_table_ready)
        nebulon_crc32_build_table();
    for (size_t i = 0; i < size; i++)
        crc = crc32_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

uint32_t nebulon_crc32_finalize(uint32_t crc)
{
    return crc ^ 0xFFFFFFFFu;
}

uint32_t nebulon_crc32(const void *data, size_t size)
{
    uint32_t crc = nebulon_crc32_init();
    crc = nebulon_crc32_update(crc, data, size);
    return nebulon_crc32_finalize(crc);
}

/* ================================================================
 *  Memory Operations
 * ================================================================ */

void nebulon_mem_copy(void *dst, const void *src, size_t size)
{
    if (!dst || !src)
        return;
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < size; i++)
        d[i] = s[i];
}

void nebulon_mem_zero(void *buf, size_t size)
{
    if (!buf)
        return;
    uint8_t *p = (uint8_t *)buf;
    for (size_t i = 0; i < size; i++)
        p[i] = 0;
}

int nebulon_mem_compare(const void *a, const void *b, size_t size)
{
    if (!a || !b)
        return -1;
    const uint8_t *x = (const uint8_t *)a;
    const uint8_t *y = (const uint8_t *)b;
    for (size_t i = 0; i < size; i++) {
        if (x[i] != y[i])
            return (int)x[i] - (int)y[i];
    }
    return 0;
}

/* ================================================================
 *  String Operations
 * ================================================================ */

size_t nebulon_strlen(const char *s, size_t max)
{
    if (!s)
        return 0;
    size_t len = 0;
    while (len < max && s[len] != '\0')
        len++;
    return len;
}

int nebulon_strcmp(const char *a, const char *b)
{
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int nebulon_strncmp(const char *a, const char *b, size_t n)
{
    if (!a || !b) return (a == b) ? 0 : (!a ? -1 : 1);
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return (unsigned char)a[i] - (unsigned char)b[i];
        if (a[i] == '\0')
            return 0;
    }
    return 0;
}

const char *nebulon_strchr(const char *s, int c)
{
    if (!s)
        return (const char *)0;
    while (*s) {
        if (*s == (char)c)
            return s;
        s++;
    }
    return (c == '\0') ? s : (const char *)0;
}

int nebulon_strendswith(const char *s, const char *suffix)
{
    if (!s || !suffix)
        return 0;
    size_t sl = nebulon_strlen(s, 4096);
    size_t fl = nebulon_strlen(suffix, 4096);
    if (fl > sl)
        return 0;
    return nebulon_strncmp(s + sl - fl, suffix, fl) == 0;
}

/* ================================================================
 *  Byte-Order Helpers
 * ================================================================ */

uint16_t nebulon_bswap16(uint16_t v)
{
    return (v >> 8) | (v << 8);
}

uint32_t nebulon_bswap32(uint32_t v)
{
    return ((v >> 24) & 0x000000FF) |
           ((v >>  8) & 0x0000FF00) |
           ((v <<  8) & 0x00FF0000) |
           ((v << 24) & 0xFF000000);
}

uint64_t nebulon_bswap64(uint64_t v)
{
    return ((v >> 56) & 0x00000000000000FFULL) |
           ((v >> 40) & 0x000000000000FF00ULL) |
           ((v >> 24) & 0x0000000000FF0000ULL) |
           ((v >>  8) & 0x00000000FF000000ULL) |
           ((v <<  8) & 0x000000FF00000000ULL) |
           ((v << 24) & 0x0000FF0000000000ULL) |
           ((v << 40) & 0x00FF000000000000ULL) |
           ((v << 56) & 0xFF00000000000000ULL);
}
