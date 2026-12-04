#ifndef NEB_TPM_H
#define NEB_TPM_H

#include <efi.h>
#include <stdint.h>

/*
 * Measure an already-authenticated image into TPM PCR 4 using the
 * UEFI TCG2 protocol. This does not authenticate the image; callers
 * must verify its signature before calling this function.
 */
EFI_STATUS NebTpmMeasureVerifiedImage(
    const void *image,
    uint64_t image_size,
    const char *description
);

#endif
