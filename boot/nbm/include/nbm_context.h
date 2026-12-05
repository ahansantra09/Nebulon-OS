#ifndef NEBULON_NBM_CONTEXT_H
#define NEBULON_NBM_CONTEXT_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Runtime Context
 *
 * File:
 * nbm_context.h
 *
 * Passed to every NBM module.
 *
 * Specification:
 * NBM v2.3.1.2
 * ============================================================
 */

#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>


/*
 * ------------------------------------------------------------
 * NVTX Logging Callbacks
 * ------------------------------------------------------------
 *
 * Function pointer types for NVTX logging.
 * The nebuloader populates these in the context
 * before calling nbm_main(). NBM modules use
 * them to write structured boot events.
 *
 * All pointers are NULL if NVTX is unavailable.
 */

typedef void (*NVTX_LOG_FN)(
    const char *event_code,
    int severity,
    const char *component,
    const char *source,
    const char *task,
    const char *message
);

typedef void (*NVTX_LOGFAIL_FN)(
    const char *event_code,
    int severity,
    const char *component,
    const char *source,
    const char *task,
    const char *message,
    uint32_t error_code
);

typedef void (*NVTX_SHUTDOWN_FN)(void);
typedef EFI_STATUS (*NBM_TPM_ENFORCE_VERSION_FN)(uint16_t security_version);
typedef EFI_STATUS (*NBM_TPM_MEASURE_IMAGE_FN)(const void *image, uint64_t image_size, const char *description);


/*
 * ------------------------------------------------------------
 * Runtime Context
 * ------------------------------------------------------------
 *
 * This is the only parameter passed to
 * nbm_main().
 *
 * ExitBootServices() is performed by the
 * NBM module itself when it is ready.
 *
 */

typedef struct
{

    /*
     * Original UEFI image handle.
     */
    EFI_HANDLE ImageHandle;



    /*
     * Original EFI System Table.
     */
    EFI_SYSTEM_TABLE *SystemTable;



    /*
     * NBT entry GUID (16 bytes).
     *
     * Unique identifier of the boot entry
     * selected by the bootloader. The NBM
     * module should validate this against
     * the partition it is booting from.
     */
    uint8_t entry_id[16];


    /*
     * NCFG file path (wide string).
     *
     * Full EFI path to the NCFG file for this
     * entry, e.g. L"\\EFI\\NEBULON\\Configuration\\{GUID}.ncfg".
     * Set by the bootloader. The NBM module
     * can use this to modify NCFG fields
     * (e.g. reset fail count).
     *
     * Empty string if no NCFG was loaded.
     */
    CHAR16 ncfg_path[128];


    /*
     * NVTX logging callbacks.
     *
     * Set by the nebuloader before calling
     * nbm_main(). NULL if NVTX is unavailable.
     *
     * Modules must check for NULL before calling.
     */
    NVTX_LOG_FN      NvtxLog;
    NVTX_LOGFAIL_FN  NvtxLogFail;
    NVTX_SHUTDOWN_FN NvtxShutdown;
    NBM_TPM_ENFORCE_VERSION_FN TpmEnforceSecurityVersion;
    NBM_TPM_MEASURE_IMAGE_FN TpmMeasureVerifiedImage;

} NBM_CONTEXT;


/*
 * ------------------------------------------------------------
 * NBM Entry Point
 * ------------------------------------------------------------
 *
 * Every executable NBM exports exactly one
 * entry point with this prototype.
 *
 */

/*
 * NBM entry points execute with the UEFI Microsoft x64 ABI, just like
 * the EFIAPI-qualified nbm_main() implementations. Keep the calling
 * convention on the function-pointer type so nbm_execute() emits the
 * correct register/stack argument layout at the module handoff.
 */
typedef
EFI_STATUS
(EFIAPI *NBM_ENTRY_POINT)
(
    NBM_CONTEXT *Context
);

#endif
