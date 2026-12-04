#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "neb_tpm.h"

#define EV_EFI_ACTION 0x00000005U
#define NEB_TPM_PCR_BOOT 4U
#define EFI_TCG2_EVENT_HEADER_VERSION 1U

#pragma pack(push, 1)
typedef struct {
    uint32_t HeaderSize;
    uint16_t HeaderVersion;
    uint32_t PCRIndex;
    uint32_t EventType;
} NEB_TCG2_EVENT_HEADER;

typedef struct {
    uint32_t Size;
    NEB_TCG2_EVENT_HEADER Header;
    uint8_t Event[1];
} NEB_TCG2_EVENT;
#pragma pack(pop)

typedef EFI_STATUS (EFIAPI *NEB_TCG2_GET_CAPABILITY)(VOID *, VOID *);
typedef EFI_STATUS (EFIAPI *NEB_TCG2_GET_EVENT_LOG)(
    VOID *, uint32_t, EFI_PHYSICAL_ADDRESS *, EFI_PHYSICAL_ADDRESS *, BOOLEAN *);
typedef EFI_STATUS (EFIAPI *NEB_TCG2_HASH_LOG_EXTEND_EVENT)(
    VOID *, uint64_t, uint64_t, uint64_t, NEB_TCG2_EVENT *);
typedef EFI_STATUS (EFIAPI *NEB_TCG2_SUBMIT_COMMAND)(
    VOID *, uint32_t, VOID *, uint32_t, VOID *);

typedef struct {
    NEB_TCG2_GET_CAPABILITY GetCapability;
    NEB_TCG2_GET_EVENT_LOG GetEventLog;
    NEB_TCG2_HASH_LOG_EXTEND_EVENT HashLogExtendEvent;
    NEB_TCG2_SUBMIT_COMMAND SubmitCommand;
    VOID *GetActivePcrBanks;
    VOID *SetActivePcrBanks;
    VOID *GetResultOfSetActivePcrBanks;
} NEB_TCG2_PROTOCOL;

static EFI_GUID gNebTcg2ProtocolGuid = {
    0x607f766c, 0x7455, 0x42be,
    {0x93, 0x0b, 0xe4, 0xd7, 0x6d, 0xb2, 0x72, 0x0f}
};

EFI_STATUS
NebTpmMeasureVerifiedImage(
    const void *image,
    uint64_t image_size,
    const char *description
)
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    NEB_TCG2_EVENT *event;
    UINTN description_size;
    UINTN event_allocation;

    if (image == NULL || image_size == 0 || description == NULL)
        return EFI_INVALID_PARAMETER;

    description_size = strlen(description) + 1;
    if (description_size > 256)
        return EFI_BAD_BUFFER_SIZE;

    status = uefi_call_wrapper(
        BS->LocateProtocol, 3, &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2);
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->HashLogExtendEvent == NULL)
        return EFI_NOT_FOUND;

    event_allocation = sizeof(uint32_t) +
                       sizeof(NEB_TCG2_EVENT_HEADER) +
                       description_size;
    event = AllocateZeroPool(event_allocation);
    if (event == NULL)
        return EFI_OUT_OF_RESOURCES;

    event->Size = (uint32_t)(sizeof(NEB_TCG2_EVENT_HEADER) + description_size);
    event->Header.HeaderSize = sizeof(NEB_TCG2_EVENT_HEADER);
    event->Header.HeaderVersion = EFI_TCG2_EVENT_HEADER_VERSION;
    event->Header.PCRIndex = NEB_TPM_PCR_BOOT;
    event->Header.EventType = EV_EFI_ACTION;
    memcpy(event->Event, description, description_size);

    status = uefi_call_wrapper(
        tcg2->HashLogExtendEvent,
        5,
        tcg2,
        0,
        (uint64_t)(UINTN)image,
        image_size,
        event
    );

    FreePool(event);
    return status;
}
