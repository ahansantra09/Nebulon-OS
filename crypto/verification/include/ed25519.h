/*
 * ed25519.h - Freestanding Ed25519 (RFC 8032) — VERIFICATION ONLY
 *
 * This header is the boot-path surface of libnbmcrypto.a. It exposes
 * ed25519_verify() and nothing else: a bootloader must be able to
 * CHECK a signature but never to MAKE one.
 *
 * Signing (ed25519_sign) is host-only and lives in
 * boot/nbm/security-host/ — it is deliberately not declared here so
 * no boot-linked translation unit can even reference it.
 *
 * No OpenSSL dependency — uses the embedded curve arithmetic in
 * ed25519.c and SHA-512 from sha512.c.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_ED25519_H
#define NEB_ED25519_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Sizes
 * ============================================================ */

#define ED25519_SEED_SIZE       32   /* private key seed */
#define ED25519_PUBLIC_SIZE     32   /* public key */
#define ED25519_SIGNATURE_SIZE  64   /* R (32) || S (32) */

/* ============================================================
 * Verification
 * ============================================================
 *
 * Returns 1 on success, 0 on failure.
 *
 * `signature` is R||S (64 bytes), `public_key` is 32 bytes,
 * `message` is arbitrary length.
 */
int
ed25519_verify(
    const uint8_t *signature,
    const uint8_t *public_key,
    const uint8_t *message,
    size_t message_len
);

#ifdef __cplusplus
}
#endif

#endif /* NEB_ED25519_H */
