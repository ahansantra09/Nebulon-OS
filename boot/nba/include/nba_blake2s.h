#ifndef NEBULON_NBA_BLAKE2S_H
#define NEBULON_NBA_BLAKE2S_H

#include <stddef.h>
#include <stdint.h>

/* Portable scalar BLAKE2s-256. No SIMD or CPU-specific instructions. */
void nba_blake2s_256(const uint8_t *data, size_t length, uint8_t digest[32]);

#endif
