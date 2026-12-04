#ifndef NEB_TPM_H
#define NEB_TPM_H

#include <efi.h>
#include <stdint.h>

/*
 * Read the encryption master key from TPM NV index 0x01800001.
 * The index must enforce a SHA-256 PCR 7 policy (POLICYREAD).
 * No software/embedded fallback is permitted.
 */
EFI_STATUS NebTpmReadEncryptionKey(uint8_t key[32], uint8_t salt[32]);
EFI_STATUS NebTpmEnforceSecurityVersion(uint16_t security_version);

/*
 * Measure an already-authenticated image into TPM PCR 4 using the
 * UEFI TCG2 protocol. Callers must verify its signature first.
 */
EFI_STATUS NebTpmMeasureVerifiedImage(
    const void *image,
    uint64_t image_size,
    const char *description
);

#endif
