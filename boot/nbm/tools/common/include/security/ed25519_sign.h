/*
 * ed25519_sign.h - HOST-ONLY Ed25519 signing (RFC 8032)
 *
 * Deliberately separate from boot/nbm/security/include/ed25519.h.
 * The bootloader links the verify-only archive; this declaration
 * exists solely on the host include path (security-host/) so that
 * no boot-linked translation unit can even see a signing prototype.
 *
 * Consumed by the NBM builder (nbm_sign.c -> mknbm).
 */

#ifndef NEB_ED25519_SIGN_H
#define NEB_ED25519_SIGN_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ED25519_SEED_SIZE
#define ED25519_SEED_SIZE       32   /* private key seed */
#endif
#ifndef ED25519_SIGNATURE_SIZE
#define ED25519_SIGNATURE_SIZE  64   /* R (32) || S (32) */
#endif

/*
 * Produce a 64-byte signature over `message` from a 32-byte seed.
 * The seed IS the private key (RFC 8032 "sk").
 *
 * Returns 1 on success, 0 on failure (only on bad parameters).
 */
int
ed25519_sign(
    const uint8_t *message,
    size_t message_len,
    const uint8_t seed[ED25519_SEED_SIZE],
    uint8_t signature[ED25519_SIGNATURE_SIZE]
);

#ifdef __cplusplus
}
#endif

#endif /* NEB_ED25519_SIGN_H */
