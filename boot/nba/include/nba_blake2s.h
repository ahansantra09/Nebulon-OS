#ifndef NEBULON_NBA_BLAKE2S_H
#define NEBULON_NBA_BLAKE2S_H

#include <stddef.h>
#include <stdint.h>

/* Portable scalar BLAKE2s-256. No SIMD or CPU-specific instructions. */
void nba_blake2s_256(const uint8_t *data, size_t length, uint8_t digest[32]);

/* Hash four independent frame payloads in parallel. The SSE2 path is
 * baseline x86-64; non-SSE2 builds use the scalar implementation. */
int nba_blake2s_256x4(const uint8_t *const data[4],
                      const size_t lengths[4],
                      uint8_t digests[4][32]);

#endif
