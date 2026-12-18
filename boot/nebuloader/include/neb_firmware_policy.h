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
    if (EFI_ERROR(status))
        return status;
    if (data_size != sizeof(secure_boot) || secure_boot != 1)
        return EFI_SECURITY_VIOLATION;

    data_size = sizeof(setup_mode);
    status = uefi_call_wrapper(
        system_table->RuntimeServices->GetVariable, 5,
        L"SetupMode", &global_variable_guid, NULL,
        &data_size, &setup_mode);
    if (EFI_ERROR(status))
        return status;
    if (data_size != sizeof(setup_mode) || setup_mode != 0)
        return EFI_ACCESS_DENIED;

    return EFI_SUCCESS;
}

/* Convert validated EFI_TIME to Unix seconds. This pure helper is shared
 * by EFI applications and SysV NBM modules. Callers must invoke GetTime
 * through the ABI wrapper appropriate to their image. */
static inline int neb_firmware_is_leap_year(UINT16 year)
{
    return ((year % 4U) == 0U && (year % 100U) != 0U) ||
           ((year % 400U) == 0U);
}

static inline EFI_STATUS
neb_firmware_time_to_unix(const EFI_TIME *now, UINT64 *unix_time)
{
    static const UINT8 month_days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    UINT64 days = 0;
    UINTN year;
    UINTN month;

    if (now == NULL || unix_time == NULL ||
        now->Year < 1970 || now->Month < 1 || now->Month > 12 ||
        now->Hour > 23 || now->Minute > 59 || now->Second > 59 ||
        now->Nanosecond >= 1000000000U)
        return EFI_INVALID_PARAMETER;

    UINT8 max_day = month_days[now->Month - 1U];
    if (now->Month == 2 && neb_firmware_is_leap_year(now->Year))
        ++max_day;
    if (now->Day < 1 || now->Day > max_day)
        return EFI_INVALID_PARAMETER;

    for (year = 1970; year < now->Year; ++year)
        days += neb_firmware_is_leap_year((UINT16)year) ? 366U : 365U;
    for (month = 1; month < now->Month; ++month) {
        days += month_days[month - 1U];
        if (month == 2 && neb_firmware_is_leap_year(now->Year))
            ++days;
    }
    days += (UINT64)(now->Day - 1U);

    UINT64 seconds = days * 86400U +
                     (UINT64)now->Hour * 3600U +
                     (UINT64)now->Minute * 60U +
                     (UINT64)now->Second;
    if (now->TimeZone != 0x07FF) {
        if (now->TimeZone < -1440 || now->TimeZone > 1440)
            return EFI_INVALID_PARAMETER;
        INT64 offset = (INT64)now->TimeZone * 60;
        if ((now->Daylight & 0x02U) != 0)
            offset += 3600;
        if (offset < 0)
            seconds += (UINT64)(-offset);
        else {
            if (seconds < (UINT64)offset)
                return EFI_INVALID_PARAMETER;
            seconds -= (UINT64)offset;
        }
    }
    *unix_time = seconds;
    return EFI_SUCCESS;
}

static inline EFI_STATUS
neb_firmware_get_unix_time(EFI_SYSTEM_TABLE *system_table, UINT64 *unix_time)
{
    EFI_TIME now;
    EFI_STATUS status;

    if (system_table == NULL || system_table->RuntimeServices == NULL ||
        system_table->RuntimeServices->GetTime == NULL || unix_time == NULL)
        return EFI_UNSUPPORTED;

    status = uefi_call_wrapper(system_table->RuntimeServices->GetTime, 2,
                               &now, NULL);
    if (EFI_ERROR(status))
        return status;
    return neb_firmware_time_to_unix(&now, unix_time);
}

#endif
