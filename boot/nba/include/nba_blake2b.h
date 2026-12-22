#ifndef NEBULON_NBA_BLAKE2B_H
#define NEBULON_NBA_BLAKE2B_H

#include <stddef.h>
#include <stdint.h>

/* Portable scalar BLAKE2b-256 for 64-bit x86 and older compatible CPUs. */
void nba_blake2b_256(const uint8_t *data, size_t length, uint8_t digest[32]);

/* Hash four independent frame payloads using baseline SSE2 where available. */
int nba_blake2b_256x4(const uint8_t *const data[4], const size_t lengths[4],
                      uint8_t digests[4][32]);

#endif
