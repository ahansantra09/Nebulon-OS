/*
 * ============================================================
 * Nebulon Boot Module - Recovery
 *
 * File:
 * Recovery.c
 *
 * Purpose:
 * Recovery module that resets the NCFG fail count through the
 * bootloader-provided persistence callback and performs a cold reset.
 * The callback uses the already-verified boot volume and mutable NCFG
 * buffer, recomputes the mutable-region CRC and persists the file before
 * the system restarts.
 * ============================================================
 */

#include "nbm_context.h"

#include <efi.h>
#include "neb_verify.h"
#include "neb_firmware_policy.h"


/*
 * ============================================================
 * External ABI wrapper
 * ============================================================
 */

extern __attribute__((visibility("hidden")))
void *
nebuloader_call_efi(
    void *Function,
    unsigned long ArgCount,
    ...
);

static void efi_print(EFI_SYSTEM_TABLE *ST, const CHAR16 *message)
{
    if (ST == NULL || ST->ConOut == NULL ||
        ST->ConOut->OutputString == NULL || message == NULL)
        return;

    (void)nebuloader_call_efi((void *)ST->ConOut->OutputString, 2,
                              ST->ConOut, (CHAR16 *)message);
}


/*
 * Persist the successful recovery state through the bootloader's
 * NCFG callback. The callback owns the verified boot-volume handle
 * and performs the mutable-field CRC update plus durable file write.
 */
static EFI_STATUS
rc_reset_fail_count(NBM_CONTEXT *Context)
{
    EFI_STATUS Status;

    if (Context == NULL || Context->TpmRecordBootSuccess == NULL)
        return EFI_SECURITY_VIOLATION;

    /* NCFG is an editable mirror; TPM counters remain authoritative. */
    if (Context->ncfg_buffer != NULL && Context->ncfg_size != 0) {
        if (Context->NcfgRoot == NULL || Context->NcfgSetFailCount == NULL)
            return EFI_NOT_FOUND;

        NEB_VERIFY_RESULT vrc = neb_verify_ncfg(
            (const uint8_t *)Context->ncfg_buffer,
            Context->ncfg_size
        );
        if (vrc != NEB_VERIFY_OK)
            return EFI_SECURITY_VIOLATION;

        Status = Context->NcfgSetFailCount(
            Context->NcfgRoot,
            Context->entry_id,
            Context->ncfg_buffer,
            Context->ncfg_size,
            0
        );
        if (EFI_ERROR(Status))
            return Status;

        vrc = neb_verify_ncfg(
            (const uint8_t *)Context->ncfg_buffer,
            Context->ncfg_size
        );
        if (vrc != NEB_VERIFY_OK)
            return EFI_SECURITY_VIOLATION;
    }

    Status = Context->TpmRecordBootSuccess();
    if (EFI_ERROR(Status))
        return Status;

    if (Context->NvtxLog != NULL)
        Context->NvtxLog("NBM0037", 0, "NBM_", "recovery",
                         "boot_state_reset", "TPM boot-failure state cleared");
    return EFI_SUCCESS;
}


/*
 * ============================================================
 * Module Entry Point
 * ============================================================
 */

EFI_STATUS
EFIAPI
nbm_main(
    NBM_CONTEXT *Context
)
{
    if(Context == NULL)
        return EFI_ABORTED;

    if(Context->SystemTable == NULL)
        return EFI_ABORTED;

    EFI_SYSTEM_TABLE *ST = Context->SystemTable;
    EFI_TIME firmware_time;
    UINT64 firmware_unix_time = 0;
    if (ST->RuntimeServices == NULL || ST->RuntimeServices->GetTime == NULL)
        return EFI_SECURITY_VIOLATION;
    EFI_STATUS time_status = (EFI_STATUS)nebuloader_call_efi(
        (void *)ST->RuntimeServices->GetTime, 2, &firmware_time, NULL);
    if (!EFI_ERROR(time_status))
        time_status = neb_firmware_time_to_unix(&firmware_time, &firmware_unix_time);
    if (EFI_ERROR(time_status) || firmware_unix_time == 0)
        return EFI_SECURITY_VIOLATION;
    neb_verify_set_time(firmware_unix_time);


    efi_print(ST, L"\r\n");
    efi_print(ST, L"========================================\r\n");
    efi_print(ST, L"  NEBULON RECOVERY MODE\r\n");
    efi_print(ST, L"========================================\r\n");
    efi_print(ST, L"\r\n");
    efi_print(ST, L"  System has entered recovery mode.\r\n");
    efi_print(ST, L"  Boot recovery has been requested.\r\n");
    efi_print(ST, L"\r\n");


    EFI_STATUS reset_status = rc_reset_fail_count(Context);
    if (EFI_ERROR(reset_status)) {
        efi_print(ST, L"  Failed to persist the boot failure counter.\r\n");
        efi_print(ST, L"  Recovery is halted to prevent a reboot loop.\r\n");
        return reset_status;
    }

    efi_print(ST, L"  Fail count reset and persisted. Rebooting...\r\n");

    if (Context->NvtxShutdown != NULL)
        Context->NvtxShutdown();

    /*
     * Cold reset the system. EFI_RESET_TYPE is an enum whose
     * EfiResetCold value is zero; passing an arbitrary integer
     * causes firmware to reject ResetSystem and return to this module.
     */
    {
        EFI_RUNTIME_SERVICES *RT = ST->RuntimeServices;
        typedef void (*ResetFn)(EFI_RESET_TYPE, EFI_STATUS, UINTN, void *);
        ResetFn fn = (ResetFn)RT->ResetSystem;
        nebuloader_call_efi(
            (void *)fn,
            4,
            EfiResetCold,
            EFI_SUCCESS,
            (UINTN)0,
            (void *)0
        );
    }

    /* ResetSystem should not return. Halt safely if firmware does. */
    for(;;)
    {
        __asm__ __volatile__("hlt");
    }
}
