/*
 * ecdsa_p384.h - Freestanding ECDSA P-384 Verification API
 *
 * Full P-384 elliptic curve implementation for UEFI boot.
 * No stdlib, no OpenSSL, no heap.
 *
 * Nebulon Security Module v7.0
 */

#ifndef ECDSA_P384_H
#define ECDSA_P384_H

#include <stdint.h>
#include <stddef.h>

#define P384_FIELD_SIZE  48   /* 384 bits = 48 bytes */
#define P384_SIG_SIZE    96   /* r || s, each 48 bytes */
#define P384_PUBKEY_SIZE 97   /* Uncompressed: 0x04 || x || y */

/*
 * P-384 field element: 6 x uint64 limbs (little-endian).
 * Represents value: limb[0] + limb[1]*2^64 + ... + limb[5]*2^320
 */
typedef struct {
    uint64_t v[6];
} P384_FIELD;

/*
 * P-384 point in affine coordinates.
 */
typedef struct {
    P384_FIELD x;
    P384_FIELD y;
    P384_FIELD z;   /* Jacobian coordinate (affine when z=1) */
    int        infinity;  /* 1 if point at infinity */
} P384_POINT;

/*
 * Verify an ECDSA P-384 signature.
 *
 * signature: 96 bytes (r[48] || s[48])
 * public_key: 97 bytes (0x04 || x[48] || y[48])
 * message_hash: SHA-384 hash of the message (48 bytes)
 *
 * Returns 0 if signature is valid, -1 if invalid.
 */
int ecdsa_p384_verify(
    const uint8_t signature[P384_SIG_SIZE],
    const uint8_t public_key[P384_PUBKEY_SIZE],
    const uint8_t message_hash[P384_FIELD_SIZE]
);

#endif /* ECDSA_P384_H */
