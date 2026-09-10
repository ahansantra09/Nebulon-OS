#ifndef NEBULOADER_NVTX_H
#define NEBULOADER_NVTX_H

#include <efi.h>
#include <efilib.h>

#include "../../log/include/nvtx.h"


/*
 * NVTX Wrapper for Nebuloader
 *
 * Provides UEFI-specific file I/O, timestamp provider, UUID generator,
 * and convenience logging functions for the bootloader.
 */


/*
 * Initialize NVTX boot log.
 * Opens or creates \EFI\NEBULON\log\Boot.nvtx.
 * Returns EFI_SUCCESS on success.
 */
EFI_STATUS
NvtxInit(
    EFI_FILE_PROTOCOL *Root
);


/*
 * Log a boot event (failure=0).
 */
void
NvtxLog(
    const char *ev_code,
    enum nvtx_severity sev,
    const char *comp,
    const char *src,
    const char *task,
    const char *msg
);


/*
 * Log a boot failure event (failure=1, with error code).
 */
void
NvtxLogFail(
    const char *ev_code,
    enum nvtx_severity sev,
    const char *comp,
    const char *src,
    const char *task,
    const char *msg,
    uint32_t err
);


/*
 * Finalize and destroy the NVTX boot log.
 * Flushes all buffered records to disk.
 */
void
NvtxShutdown(void);


#endif /* NEBULOADER_NVTX_H */
