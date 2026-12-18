#ifndef NEB_FIRMWARE_POLICY_H
#define NEB_FIRMWARE_POLICY_H

#include <efi.h>
#include <efilib.h>

/*
 * Nebulon boot policy: firmware Secure Boot must be active and the platform
 * must be in User Mode. Firmware signature enforcement is the trust anchor
 * for BOOTX64.EFI and the Authenticode-signed Stage-2 PE image.
 *
 * Fail closed if either authenticated UEFI global variable is missing,
 * malformed, or reports an unsafe state.
 */
static inline EFI_STATUS
neb_require_firmware_secure_boot(EFI_SYSTEM_TABLE *system_table)
{
    static EFI_GUID global_variable_guid = {
        0x8BE4DF61, 0x93CA, 0x11D2,
        { 0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C }
    };
    UINT8 secure_boot = 0;
    UINT8 setup_mode = 1;
    UINTN data_size;
    EFI_STATUS status;

    if (system_table == NULL || system_table->RuntimeServices == NULL ||
        system_table->RuntimeServices->GetVariable == NULL)
        return EFI_UNSUPPORTED;

    data_size = sizeof(secure_boot);
    status = uefi_call_wrapper(
        system_table->RuntimeServices->GetVariable, 5,
        L"SecureBoot", &global_variable_guid, NULL,
        &data_size, &secure_boot);
    if (EFI_ERROR(status) || data_size != sizeof(secure_boot) ||
        secure_boot != 1)
        return EFI_SECURITY_VIOLATION;

    data_size = sizeof(setup_mode);
    status = uefi_call_wrapper(
        system_table->RuntimeServices->GetVariable, 5,
        L"SetupMode", &global_variable_guid, NULL,
        &data_size, &setup_mode);
    if (EFI_ERROR(status) || data_size != sizeof(setup_mode) ||
        setup_mode != 0)
        return EFI_SECURITY_VIOLATION;

    return EFI_SUCCESS;
}

#endif
