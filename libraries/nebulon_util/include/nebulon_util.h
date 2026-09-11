#ifndef NEBULON_UTIL_H
#define NEBULON_UTIL_H

/*
 * Nebulon Shared Utility Library
 *
 * Provides CRC32 (lookup-table), memory,
 * and string primitives shared across
 * NBT, NBM, NCFG, and NVTX.
 *
 * Freestanding compatible when built
 * without standard library.
 */

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 *  CRC32 (IEEE 802.3)
 * ================================================================ */

uint32_t nebulon_crc32_init(void);
uint32_t nebulon_crc32_update(uint32_t crc, const void *data, size_t size);
uint32_t nebulon_crc32_finalize(uint32_t crc);
uint32_t nebulon_crc32(const void *data, size_t size);
void     nebulon_crc32_build_table(void);

/* ================================================================
 *  Memory Operations (freestanding)
 * ================================================================ */

void nebulon_mem_copy(void *dst, const void *src, size_t size);
void nebulon_mem_zero(void *buf, size_t size);
int  nebulon_mem_compare(const void *a, const void *b, size_t size);

/* ================================================================
 *  String Operations (freestanding)
 * ================================================================ */

size_t      nebulon_strlen(const char *s, size_t max);
int         nebulon_strcmp(const char *a, const char *b);
int         nebulon_strncmp(const char *a, const char *b, size_t n);
const char *nebulon_strchr(const char *s, int c);
int         nebulon_strendswith(const char *s, const char *suffix);

/* ================================================================
 *  Byte-Order Helpers
 * ================================================================ */

uint16_t nebulon_bswap16(uint16_t v);
uint32_t nebulon_bswap32(uint32_t v);
uint64_t nebulon_bswap64(uint64_t v);

#endif /* NEBULON_UTIL_H */
