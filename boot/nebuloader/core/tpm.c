#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "sha256.h"
#include "neb_tpm.h"


#define EV_EFI_ACTION 0x00000005U
#define NEB_TPM_PCR_BOOT 4U
#define EFI_TCG2_EVENT_HEADER_VERSION 1U

#define TPM_ST_NO_SESSIONS 0x8001U
#define TPM_ST_SESSIONS    0x8002U
#define TPM_CC_GET_RANDOM  0x0000017BU
#define TPM_CC_START_AUTH_SESSION 0x00000176U
#define TPM_CC_POLICY_PCR  0x0000017FU
#define TPM_CC_NV_READ     0x0000014EU
#define TPM_CC_NV_INCREMENT 0x00000134U
#define TPM_CC_FLUSH_CONTEXT 0x00000165U
#define TPM_CC_RSA_DECRYPT 0x00000159U
#define TPM_ALG_OAEP 0x0017U
#define TPM_ALG_SHA256 0x000BU
#define NEB_TPM_DEVICE_WRAP_HANDLE 0x81010002U
#define NEB_TPM_DEVICE_ID_NV_INDEX 0x01800007U
#define NEB_TPM_NBKM_SIZE 114U
#define NEB_TPM_RSA3072_SIZE 384U
#define NEB_TPM_NONCE_SIZE 32U
#define TPM_RH_NULL        0x40000007U
#define TPM_RS_PW           0x40000009U
#define NEB_TPM_ROLLBACK_NBM_NV_INDEX 0x01800002U
#define NEB_TPM_ROLLBACK_STAGE2_NV_INDEX 0x01800003U
#define NEB_TPM_ROLLBACK_NBT_NV_INDEX    0x01800004U
#define NEB_TPM_ROLLBACK_NCFG_NV_INDEX   0x01800005U
#define NEB_TPM_ROLLBACK_NBA_NV_INDEX    0x01800006U
#define NEB_TPM_ROLLBACK_NKRN_NV_INDEX   0x0180000AU
#define NEB_TPM_ROLLBACK_NBDRV_NV_INDEX  0x0180000BU
#define NEB_TPM_TRUST_POLICY_NV_INDEX     0x0180000CU
#define NEB_TPM_BOOT_ATTEMPTS_NV_INDEX    0x01800008U
#define NEB_TPM_BOOT_SUCCESSES_NV_INDEX   0x01800009U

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

/* Unpacked per the TCG2 protocol; x86-64 size is 36 bytes. */
typedef struct {
    uint8_t Size;
    uint8_t StructureVersion[2];
    uint8_t ProtocolVersion[2];
    uint32_t HashAlgorithmBitmap;
    uint32_t SupportedEventLogs;
    BOOLEAN TPMPresentFlag;
    uint16_t MaxCommandSize;
    uint16_t MaxResponseSize;
    uint32_t ManufacturerID;
    uint32_t NumberOfPCRBanks;
    uint32_t ActivePCRBanks;
} NEB_TCG2_BOOT_SERVICE_CAPABILITY;

_Static_assert(sizeof(NEB_TCG2_BOOT_SERVICE_CAPABILITY) == 36,
               "TCG2 capability structure must be 36 bytes on x86-64");


#ifdef NEBULON_DEBUG
#define NEB_TPM_SERIAL_PORT 0x3F8
static uint8_t neb_tpm_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static void neb_tpm_outb(uint8_t value, uint16_t port)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static void neb_tpm_debug_init(void)
{
    neb_tpm_outb(0x00, NEB_TPM_SERIAL_PORT + 1);
    neb_tpm_outb(0x80, NEB_TPM_SERIAL_PORT + 3);
    neb_tpm_outb(0x03, NEB_TPM_SERIAL_PORT + 0);
    neb_tpm_outb(0x00, NEB_TPM_SERIAL_PORT + 1);
    neb_tpm_outb(0x03, NEB_TPM_SERIAL_PORT + 3);
    neb_tpm_outb(0xC7, NEB_TPM_SERIAL_PORT + 2);
    neb_tpm_outb(0x0B, NEB_TPM_SERIAL_PORT + 4);
}
static void neb_tpm_debug_puts(const char *message)
{
    while (*message) {
        int timeout = 100000;
        while (!(neb_tpm_inb(NEB_TPM_SERIAL_PORT + 5) & 0x20) && --timeout) { }
        if (timeout > 0)
            neb_tpm_outb((uint8_t)*message, NEB_TPM_SERIAL_PORT);
        message++;
    }
}
static void neb_tpm_debug_hex(uint64_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4)
        neb_tpm_debug_puts((char[]){digits[(value >> shift) & 0x0F], 0});
}
#define TPM_DBG_PUTS(s) neb_tpm_debug_puts(s)
#define TPM_DBG_HEX(v)  neb_tpm_debug_hex((uint64_t)(v))
#else
#define neb_tpm_debug_init() ((void)0)
#define TPM_DBG_PUTS(s) ((void)0)
#define TPM_DBG_HEX(v) ((void)0)
#endif

static EFI_GUID gNebTcg2ProtocolGuid = {
    0x607f766c, 0x7455, 0x42be,
    {0x93, 0x0b, 0xe4, 0xd7, 0x6d, 0xb2, 0x72, 0x0f}
};

static void
neb_put16(uint8_t *buffer, UINTN *offset, uint16_t value)
{
    buffer[(*offset)++] = (uint8_t)(value >> 8);
    buffer[(*offset)++] = (uint8_t)value;
}

static void
neb_put32(uint8_t *buffer, UINTN *offset, uint32_t value)
{
    buffer[(*offset)++] = (uint8_t)(value >> 24);
    buffer[(*offset)++] = (uint8_t)(value >> 16);
    buffer[(*offset)++] = (uint8_t)(value >> 8);
    buffer[(*offset)++] = (uint8_t)value;
}

static uint16_t
neb_get16(const uint8_t *buffer)
{
    return (uint16_t)(((uint16_t)buffer[0] << 8) | buffer[1]);
}

static uint32_t
neb_get32(const uint8_t *buffer)
{
    return ((uint32_t)buffer[0] << 24) |
           ((uint32_t)buffer[1] << 16) |
           ((uint32_t)buffer[2] << 8) |
           (uint32_t)buffer[3];
}

static EFI_STATUS
neb_tpm_submit(
    NEB_TCG2_PROTOCOL *tcg2,
    const uint8_t *command,
    uint32_t command_size,
    uint8_t *response,
    uint32_t *response_size)
{
    EFI_STATUS status;
    uint32_t actual_size;

    if (tcg2 == NULL || tcg2->SubmitCommand == NULL ||
        command == NULL || response == NULL || response_size == NULL)
        return EFI_INVALID_PARAMETER;

    actual_size = *response_size;
    if (actual_size < 10)
        return EFI_INVALID_PARAMETER;

    TPM_DBG_PUTS("[TPM] protocol ");
    TPM_DBG_HEX((UINTN)tcg2);
    TPM_DBG_PUTS(" SubmitCommand ");
    TPM_DBG_HEX((UINTN)tcg2->SubmitCommand);
    TPM_DBG_PUTS(" command ");
    TPM_DBG_HEX(neb_get32(command + 6));
    TPM_DBG_PUTS("\n");
    status = uefi_call_wrapper(
        tcg2->SubmitCommand, 5,
        tcg2, command_size, (VOID *)command, actual_size, response
    );

    if (EFI_ERROR(status)) {
        TPM_DBG_PUTS("[TPM] SubmitCommand EFI error ");
        TPM_DBG_HEX(status);
        TPM_DBG_PUTS("\n");
        return status;
    }

    /* EFI_TCG2_PROTOCOL.SubmitCommand takes OutputParameterBlockSize by value.
     * The TPM response header carries the actual returned byte count. */
    actual_size = neb_get32(response + 2);
    if (actual_size < 10 || actual_size > *response_size) {
        TPM_DBG_PUTS("[TPM] malformed response size ");
        TPM_DBG_HEX(actual_size);
        TPM_DBG_PUTS("\n");
        return EFI_DEVICE_ERROR;
    }
    *response_size = actual_size;
    if (neb_get32(response + 6) != 0) {
        TPM_DBG_PUTS("[TPM] response code ");
        TPM_DBG_HEX(neb_get32(response + 6));
        TPM_DBG_PUTS("\n");
        return EFI_SECURITY_VIOLATION;
    }

    return EFI_SUCCESS;
}

static EFI_STATUS
neb_tpm_get_random(
    NEB_TCG2_PROTOCOL *tcg2,
    uint8_t random_bytes[NEB_TPM_NONCE_SIZE])
{
    uint32_t collected = 0;

    if (random_bytes == NULL)
        return EFI_INVALID_PARAMETER;

    memset(random_bytes, 0, NEB_TPM_NONCE_SIZE);

    /*
     * TPM2_GetRandom is permitted to return fewer bytes than requested.
     * Accumulate bounded non-empty responses until the nonce is complete.
     */
    while (collected < NEB_TPM_NONCE_SIZE) {
        uint8_t command[12];
        uint8_t response[3968];
        UINTN offset = 0;
        uint32_t response_size = sizeof(response);
        uint16_t requested = (uint16_t)(NEB_TPM_NONCE_SIZE - collected);
        uint16_t received;
        EFI_STATUS status;

        neb_put16(command, &offset, TPM_ST_NO_SESSIONS);
        neb_put32(command, &offset, sizeof(command));
        neb_put32(command, &offset, TPM_CC_GET_RANDOM);
        neb_put16(command, &offset, requested);

        status = neb_tpm_submit(tcg2, command, sizeof(command),
                                response, &response_size);
        if (EFI_ERROR(status)) {
            memset(random_bytes, 0, NEB_TPM_NONCE_SIZE);
            return status;
        }

        if (response_size < 12) {
            memset(random_bytes, 0, NEB_TPM_NONCE_SIZE);
            return EFI_DEVICE_ERROR;
        }

        received = neb_get16(response + 10);
        if (received == 0 || received > requested ||
            response_size < (uint32_t)(12U + received)) {
            memset(random_bytes, 0, NEB_TPM_NONCE_SIZE);
            return EFI_DEVICE_ERROR;
        }

        memcpy(random_bytes + collected, response + 12, received);
        collected += received;
        memset(response, 0, sizeof(response));
    }

    return EFI_SUCCESS;
}

static EFI_STATUS
neb_tpm_start_policy_session(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t *session_handle)
{
    uint8_t command[64];
    uint8_t response[128];
    uint8_t nonce[NEB_TPM_NONCE_SIZE];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);
    EFI_STATUS status;

    status = neb_tpm_get_random(tcg2, nonce);
    if (EFI_ERROR(status))
        return status;

    neb_put16(command, &offset, TPM_ST_NO_SESSIONS);
    neb_put32(command, &offset, 0);
    neb_put32(command, &offset, TPM_CC_START_AUTH_SESSION);
    neb_put32(command, &offset, TPM_RH_NULL);
    neb_put32(command, &offset, TPM_RH_NULL);
    neb_put16(command, &offset, sizeof(nonce));
    memcpy(command + offset, nonce, sizeof(nonce));
    offset += sizeof(nonce);
    neb_put16(command, &offset, 0);       /* encryptedSalt */
    command[offset++] = 0x01;             /* TPM_SE_POLICY */
    neb_put16(command, &offset, 0x0010);  /* TPM_ALG_NULL */
    neb_put16(command, &offset, 0x000B);  /* TPM_ALG_SHA256 */
    command[2] = (uint8_t)(offset >> 24);
    command[3] = (uint8_t)(offset >> 16);
    command[4] = (uint8_t)(offset >> 8);
    command[5] = (uint8_t)offset;

    status = neb_tpm_submit(tcg2, command, (uint32_t)offset,
                            response, &response_size);
    memset(nonce, 0, sizeof(nonce));
    if (EFI_ERROR(status))
        return status;
    if (response_size < 14)
        return EFI_DEVICE_ERROR;

    *session_handle = neb_get32(response + 10);
    return EFI_SUCCESS;
}

static EFI_STATUS
neb_tpm_policy_pcr7(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t session_handle)
{
    uint8_t command[32];
    uint8_t response[32];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);

    neb_put16(command, &offset, TPM_ST_NO_SESSIONS);
    neb_put32(command, &offset, 26);
    neb_put32(command, &offset, TPM_CC_POLICY_PCR);
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0);        /* empty digest: TPM reads PCRs */
    neb_put32(command, &offset, 1);        /* one PCR selection */
    neb_put16(command, &offset, 0x000B);  /* SHA-256 bank */
    command[offset++] = 3;
    command[offset++] = 0x80;              /* PCR 7 */
    command[offset++] = 0;
    command[offset++] = 0;

    return neb_tpm_submit(tcg2, command, (uint32_t)offset,
                          response, &response_size);
}

static EFI_STATUS
neb_tpm_nv_read_rollback_counter(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t session_handle,
    uint32_t nv_index,
    uint64_t *counter)
{
    uint8_t command[35];
    uint8_t response[64];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);
    uint32_t parameter_size;
    uint16_t data_size;
    EFI_STATUS status;

    if(counter == NULL)
        return EFI_INVALID_PARAMETER;

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, sizeof(command));
    neb_put32(command, &offset, TPM_CC_NV_READ);
    neb_put32(command, &offset, nv_index);
    neb_put32(command, &offset, nv_index);
    neb_put32(command, &offset, 9);
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0);
    command[offset++] = 0x01;
    neb_put16(command, &offset, 0);
    neb_put16(command, &offset, 8);
    neb_put16(command, &offset, 0);

    status = neb_tpm_submit(tcg2, command, (uint32_t)offset,
                            response, &response_size);
    if(EFI_ERROR(status))
        return EFI_SECURITY_VIOLATION;
    if(response_size < 16)
        return EFI_DEVICE_ERROR;

    parameter_size = neb_get32(response + 10);
    if(parameter_size < 10U || response_size < 14U + parameter_size)
        return EFI_DEVICE_ERROR;

    data_size = neb_get16(response + 14);
    if(data_size != 8)
        return EFI_SECURITY_VIOLATION;

    *counter = 0;
    for(uint32_t i = 0; i < 8; i++)
        *counter = (*counter << 8) | response[16 + i];
    return EFI_SUCCESS;
}

static EFI_STATUS
neb_tpm_nv_increment_rollback_counter(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t session_handle,
    uint32_t nv_index)
{
    uint8_t command[31];
    /*
     * NV_Increment with an authorization session returns an
     * authorization response (nonce + attributes + HMAC), which is
     * larger than the 10-byte no-session header. Some TCG2 firmware
     * reports EFI_BUFFER_TOO_SMALL when this buffer is only 32 bytes.
     */
    uint8_t response[128];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, sizeof(command));
    neb_put32(command, &offset, TPM_CC_NV_INCREMENT);
    neb_put32(command, &offset, nv_index);
    neb_put32(command, &offset, nv_index);
    neb_put32(command, &offset, 9);
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0);
    command[offset++] = 0x01;
    neb_put16(command, &offset, 0);

    return neb_tpm_submit(tcg2, command, (uint32_t)offset,
                          response, &response_size);
}

static void
neb_tpm_flush_session(NEB_TCG2_PROTOCOL *tcg2, uint32_t session_handle)
{
    uint8_t command[14];
    uint8_t response[32];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);

    neb_put16(command, &offset, TPM_ST_NO_SESSIONS);
    neb_put32(command, &offset, sizeof(command));
    neb_put32(command, &offset, TPM_CC_FLUSH_CONTEXT);
    neb_put32(command, &offset, session_handle);
    (void)neb_tpm_submit(tcg2, command, sizeof(command),
                         response, &response_size);
}


static EFI_STATUS
neb_tpm_nv_read_device_id(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t session_handle,
    uint8_t device_id[16])
{
    uint8_t command[35] __attribute__((aligned(16)));
    uint8_t response[3968] __attribute__((aligned(16)));
    uint8_t probe_command[22], probe_response[64];
    UINTN probe_offset = 0;
    uint32_t probe_response_size = sizeof(probe_response);
    uint8_t password_probe_command[35], password_probe_response[64];
    UINTN password_probe_offset = 0;
    uint32_t password_probe_response_size = sizeof(password_probe_response);
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);
    uint32_t parameter_size;
    uint16_t data_size;
    EFI_STATUS status;

    TPM_DBG_PUTS("[TPM] device-id NV_Read session ");
    TPM_DBG_HEX(session_handle);
    TPM_DBG_PUTS(" response-capacity ");
    TPM_DBG_HEX(response_size);
    TPM_DBG_PUTS("\\n");
    /* Diagnostic only: prove the transport can return the expected denial
     * for an unauthenticated read before exercising the PCR7 policy session.
     * No data is accepted from this probe and the authenticated read remains
     * mandatory below. */
    neb_put16(probe_command, &probe_offset, TPM_ST_NO_SESSIONS);
    neb_put32(probe_command, &probe_offset, sizeof(probe_command));
    neb_put32(probe_command, &probe_offset, TPM_CC_NV_READ);
    neb_put32(probe_command, &probe_offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put32(probe_command, &probe_offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put16(probe_command, &probe_offset, 16);
    neb_put16(probe_command, &probe_offset, 0);
    status = neb_tpm_submit(tcg2, probe_command, (uint32_t)probe_offset,
                            probe_response, &probe_response_size);
    if (status != EFI_SECURITY_VIOLATION)
        return EFI_ERROR(status) ? status : EFI_SECURITY_VIOLATION;
    TPM_DBG_PUTS("[TPM] unauthenticated NV_Read correctly denied\\n");

    /* A password-session read must also be denied: the index requires PCR7. */
    neb_put16(password_probe_command, &password_probe_offset, TPM_ST_SESSIONS);
    neb_put32(password_probe_command, &password_probe_offset, sizeof(password_probe_command));
    neb_put32(password_probe_command, &password_probe_offset, TPM_CC_NV_READ);
    neb_put32(password_probe_command, &password_probe_offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put32(password_probe_command, &password_probe_offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put32(password_probe_command, &password_probe_offset, 9);
    neb_put32(password_probe_command, &password_probe_offset, TPM_RS_PW);
    neb_put16(password_probe_command, &password_probe_offset, 0);
    password_probe_command[password_probe_offset++] = 0;
    neb_put16(password_probe_command, &password_probe_offset, 0);
    neb_put16(password_probe_command, &password_probe_offset, 16);
    neb_put16(password_probe_command, &password_probe_offset, 0);
    status = neb_tpm_submit(tcg2, password_probe_command,
                            (uint32_t)password_probe_offset,
                            password_probe_response, &password_probe_response_size);
    if (status != EFI_SECURITY_VIOLATION)
        return EFI_ERROR(status) ? status : EFI_SECURITY_VIOLATION;
    TPM_DBG_PUTS("[TPM] password-session NV_Read correctly denied\\n");

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, sizeof(command));
    neb_put32(command, &offset, TPM_CC_NV_READ);
    neb_put32(command, &offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put32(command, &offset, NEB_TPM_DEVICE_ID_NV_INDEX);
    neb_put32(command, &offset, 9);
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0);
    command[offset++] = 0x01; /* continueSession */
    neb_put16(command, &offset, 0);
    neb_put16(command, &offset, 16);
    neb_put16(command, &offset, 0);

    /* Diagnostic: request only the TPM response header. TCG2 must report
     * EFI_BUFFER_TOO_SMALL for the 69-byte authorized NV_Read response. */
    response_size = 10;
    status = neb_tpm_submit(tcg2, command, (uint32_t)offset,
                            response, &response_size);
    if (status == EFI_BUFFER_TOO_SMALL) {
        TPM_DBG_PUTS("[TPM] authorized NV_Read header probe returned BUFFER_TOO_SMALL\\n");
        return status;
    }
    if (EFI_ERROR(status))
        return EFI_SECURITY_VIOLATION;
    if (response_size < 16)
        return EFI_DEVICE_ERROR;

    parameter_size = neb_get32(response + 10);
    if (parameter_size < 18U || response_size < 14U + parameter_size)
        return EFI_DEVICE_ERROR;
    data_size = neb_get16(response + 14);
    if (data_size != 16)
        return EFI_SECURITY_VIOLATION;

    memcpy(device_id, response + 16, 16);
    memset(response, 0, sizeof(response));
    return EFI_SUCCESS;
}

EFI_STATUS
NebTpmUnwrapDeviceKey(
    const uint8_t *wrapped_key,
    uint16_t wrapped_size,
    const uint8_t expected_device_id[16],
    uint8_t nbkm_keyfile[NEB_TPM_NBKM_SIZE])
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    uint8_t device_id[16];
    NEB_TCG2_BOOT_SERVICE_CAPABILITY capability;
    uint8_t command[512], response[256];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);
    uint32_t parameter_size;
    uint32_t session_handle = 0;
    uint16_t plaintext_size;
    UINTN i;

    if (wrapped_key == NULL || expected_device_id == NULL ||
        nbkm_keyfile == NULL || wrapped_size != NEB_TPM_RSA3072_SIZE)
        return EFI_INVALID_PARAMETER;
    memset(nbkm_keyfile, 0, NEB_TPM_NBKM_SIZE);
    memset(device_id, 0, sizeof(device_id));

    status = uefi_call_wrapper(BS->LocateProtocol, 3,
        &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2);
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->SubmitCommand == NULL ||
        tcg2->GetCapability == NULL)
        return EFI_NOT_FOUND;

    /*
     * Probe the protocol method separately before issuing raw TPM commands.
     * This distinguishes a broken TCG2 interface from a command/transport
     * failure and validates the firmware capability structure is readable.
     */
    memset(&capability, 0, sizeof(capability));
    capability.Size = (uint8_t)sizeof(capability);
    status = uefi_call_wrapper(tcg2->GetCapability, 2, tcg2, &capability);
    TPM_DBG_PUTS("[TPM] GetCapability status ");
    TPM_DBG_HEX(status);
    TPM_DBG_PUTS(" size ");
    TPM_DBG_HEX(capability.Size);
    TPM_DBG_PUTS(" max-command ");
    TPM_DBG_HEX(capability.MaxCommandSize);
    TPM_DBG_PUTS(" max-response ");
    TPM_DBG_HEX(capability.MaxResponseSize);
    TPM_DBG_PUTS("\\n");
    if (EFI_ERROR(status))
        return status;

    /* Read the public-key ID from PCR7-protected TPM NV, not from the package. */
    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        goto done;
    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (!EFI_ERROR(status))
        status = neb_tpm_nv_read_device_id(tcg2, session_handle, device_id);
    if (EFI_ERROR(status))
        goto done;
    if (memcmp(device_id, expected_device_id, sizeof(device_id)) != 0) {
        status = EFI_SECURITY_VIOLATION;
        goto done;
    }

    /*
     * Keep the same PCR7-bound policy session for RSA_Decrypt. NV_Read uses
     * continueSession=1, so the session remains valid and need not be flushed
     * and recreated before unwrapping the device-bound DEK.
     */

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, 0);
    neb_put32(command, &offset, TPM_CC_RSA_DECRYPT);
    neb_put32(command, &offset, NEB_TPM_DEVICE_WRAP_HANDLE);
    neb_put32(command, &offset, 9); /* authorizationSize */
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0); /* nonce */
    command[offset++] = 0x01;       /* continueSession */
    neb_put16(command, &offset, 0); /* hmac */
    neb_put16(command, &offset, wrapped_size);
    memcpy(command + offset, wrapped_key, wrapped_size);
    offset += wrapped_size;
    neb_put16(command, &offset, TPM_ALG_OAEP);
    neb_put16(command, &offset, TPM_ALG_SHA256);
    neb_put16(command, &offset, 0); /* empty label */
    command[2] = (uint8_t)(offset >> 24);
    command[3] = (uint8_t)(offset >> 16);
    command[4] = (uint8_t)(offset >> 8);
    command[5] = (uint8_t)offset;

    status = neb_tpm_submit(tcg2, command, (uint32_t)offset,
                            response, &response_size);
    if (EFI_ERROR(status))
        goto done;
    if (response_size < 16) {
        status = EFI_DEVICE_ERROR;
        goto done;
    }
    parameter_size = neb_get32(response + 10);
    if (parameter_size < 2 || response_size < 14U + parameter_size) {
        status = EFI_DEVICE_ERROR;
        goto done;
    }
    plaintext_size = neb_get16(response + 14);
    if (plaintext_size != NEB_TPM_NBKM_SIZE ||
        parameter_size != (uint32_t)(2U + plaintext_size)) {
        status = EFI_SECURITY_VIOLATION;
        goto done;
    }
    memcpy(nbkm_keyfile, response + 16, NEB_TPM_NBKM_SIZE);
    status = EFI_SUCCESS;

done:
    if (session_handle != 0)
        neb_tpm_flush_session(tcg2, session_handle);
    if (EFI_ERROR(status))
        memset(nbkm_keyfile, 0, NEB_TPM_NBKM_SIZE);
    for (i = 0; i < sizeof(device_id); ++i)
        ((volatile uint8_t *)device_id)[i] = 0;
    for (i = 0; i < sizeof(command); ++i)
        ((volatile uint8_t *)command)[i] = 0;
    for (i = 0; i < sizeof(response); ++i)
        ((volatile uint8_t *)response)[i] = 0;
    return status;
}

static EFI_STATUS
neb_tpm_read_policy_counter(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t nv_index,
    uint64_t *value)
{
    EFI_STATUS status;
    uint32_t session_handle = 0;

    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        return status;
    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (!EFI_ERROR(status))
        status = neb_tpm_nv_read_rollback_counter(tcg2, session_handle,
                                                  nv_index, value);
    neb_tpm_flush_session(tcg2, session_handle);
    return status;
}

static EFI_STATUS
neb_tpm_increment_policy_counter(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t nv_index)
{
    EFI_STATUS status;
    uint32_t session_handle = 0;

    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        return status;
    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (!EFI_ERROR(status))
        status = neb_tpm_nv_increment_rollback_counter(tcg2, session_handle,
                                                       nv_index);
    neb_tpm_flush_session(tcg2, session_handle);
    return status;
}

static EFI_STATUS
neb_tpm_locate_tcg2(NEB_TCG2_PROTOCOL **tcg2)
{
    EFI_STATUS status;
    *tcg2 = NULL;
    status = uefi_call_wrapper(BS->LocateProtocol, 3,
        &gNebTcg2ProtocolGuid, NULL, (VOID **)tcg2);
    if (EFI_ERROR(status) || *tcg2 == NULL || (*tcg2)->SubmitCommand == NULL)
        return EFI_NOT_FOUND;
    return EFI_SUCCESS;
}

EFI_STATUS
NebTpmGetBootFailureCount(uint32_t *failure_count)
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    uint64_t attempts = 0, successes = 0, difference;

    if (failure_count == NULL)
        return EFI_INVALID_PARAMETER;
    *failure_count = 0;
    status = neb_tpm_locate_tcg2(&tcg2);
    if (EFI_ERROR(status))
        return status;

    status = neb_tpm_read_policy_counter(tcg2, NEB_TPM_BOOT_ATTEMPTS_NV_INDEX,
                                         &attempts);
    if (EFI_ERROR(status))
        return status;
    status = neb_tpm_read_policy_counter(tcg2, NEB_TPM_BOOT_SUCCESSES_NV_INDEX,
                                         &successes);
    if (EFI_ERROR(status))
        return status;
    if (successes > attempts)
        return EFI_SECURITY_VIOLATION;

    difference = attempts - successes;
    *failure_count = difference > UINT32_MAX ? UINT32_MAX : (uint32_t)difference;
    return EFI_SUCCESS;
}

EFI_STATUS
NebTpmRecordBootAttempt(void)
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;

    status = neb_tpm_locate_tcg2(&tcg2);
    if (EFI_ERROR(status))
        return status;
    return neb_tpm_increment_policy_counter(tcg2,
                                             NEB_TPM_BOOT_ATTEMPTS_NV_INDEX);
}

EFI_STATUS
NebTpmRecordBootSuccess(void)
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    uint64_t attempts = 0, successes = 0;

    status = neb_tpm_locate_tcg2(&tcg2);
    if (EFI_ERROR(status))
        return status;
    status = neb_tpm_read_policy_counter(tcg2, NEB_TPM_BOOT_ATTEMPTS_NV_INDEX,
                                         &attempts);
    if (EFI_ERROR(status))
        return status;
    status = neb_tpm_read_policy_counter(tcg2, NEB_TPM_BOOT_SUCCESSES_NV_INDEX,
                                         &successes);
    if (EFI_ERROR(status))
        return status;
    if (successes > attempts)
        return EFI_SECURITY_VIOLATION;

    /* Catch up all pending attempts after a verified NBM handoff/recovery. */
    while (successes < attempts) {
        status = neb_tpm_increment_policy_counter(tcg2,
                                                   NEB_TPM_BOOT_SUCCESSES_NV_INDEX);
        if (EFI_ERROR(status))
            return status;
        ++successes;
    }
    return EFI_SUCCESS;
}

EFI_STATUS
NebTpmEnforceSecurityVersion(NEB_TPM_ARTIFACT artifact, uint16_t security_version)
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    uint32_t session_handle = 0;
    uint64_t current_version = 0;
    uint32_t counter_index;

    switch (artifact) {
        case NEB_TPM_ARTIFACT_STAGE2: counter_index = NEB_TPM_ROLLBACK_STAGE2_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NBM:    counter_index = NEB_TPM_ROLLBACK_NBM_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NBT:    counter_index = NEB_TPM_ROLLBACK_NBT_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NCFG:   counter_index = NEB_TPM_ROLLBACK_NCFG_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NBA:    counter_index = NEB_TPM_ROLLBACK_NBA_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NKRN:   counter_index = NEB_TPM_ROLLBACK_NKRN_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_NBDRV:  counter_index = NEB_TPM_ROLLBACK_NBDRV_NV_INDEX; break;
        case NEB_TPM_ARTIFACT_TRUST_POLICY: counter_index = NEB_TPM_TRUST_POLICY_NV_INDEX; break;
        default: return EFI_INVALID_PARAMETER;
    }

    if (security_version == 0)
        return EFI_SECURITY_VIOLATION;

    status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2
    );
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->SubmitCommand == NULL)
        return EFI_NOT_FOUND;

    /*
     * Read and write authorization use separate policy sessions. This
     * avoids carrying a policy session across NV_Read into NV_Increment:
     * some TPM implementations invalidate/reject that reused session
     * for a policy-authorized counter write.
     */
    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        return status;

    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (!EFI_ERROR(status))
        status = neb_tpm_nv_read_rollback_counter(
            tcg2, session_handle, counter_index, &current_version
        );
    neb_tpm_flush_session(tcg2, session_handle);
    session_handle = 0;

    if (EFI_ERROR(status))
        return status;

    if (current_version > security_version) {
        TPM_DBG_PUTS("[TPM] anti-rollback rejected signed version ");
        TPM_DBG_HEX(security_version);
        TPM_DBG_PUTS(" below counter ");
        TPM_DBG_HEX(current_version);
        TPM_DBG_PUTS("\n");
        return EFI_SECURITY_VIOLATION;
    }

    while (current_version < security_version) {
        status = neb_tpm_start_policy_session(tcg2, &session_handle);
        if (EFI_ERROR(status))
            return status;

        status = neb_tpm_policy_pcr7(tcg2, session_handle);
        if (!EFI_ERROR(status))
            status = neb_tpm_nv_increment_rollback_counter(
                tcg2, session_handle, counter_index
            );

        neb_tpm_flush_session(tcg2, session_handle);
        session_handle = 0;
        if (EFI_ERROR(status))
            return status;

        current_version++;
    }

    TPM_DBG_PUTS("[TPM] anti-rollback accepted version ");
    TPM_DBG_HEX(security_version);
    TPM_DBG_PUTS("\n");
    return EFI_SUCCESS;
}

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
    uint8_t image_digest[32];

    if (image == NULL || image_size == 0 || description == NULL)
        return EFI_INVALID_PARAMETER;

    /*
     * Hash the authenticated image in Nebulon's freestanding SHA-256
     * implementation. TCG2's firmware-side hashing of the full multi-
     * megabyte NBM buffer is prohibitively slow under OVMF/QEMU TCG.
     *
     * The event binds the complete image digest. TCG2 hashes that fixed-size
     * digest and extends PCR 4, while recording the original SHA-256 digest
     * in the event payload. This retains a verifiable event-log record and
     * a collision-resistant commitment to every byte of the authenticated
     * image without making firmware re-hash the entire NBM.
     */
    neb_sha256((const uint8_t *)image, (size_t)image_size, image_digest);

    description_size = strlen(description) + 1;
    if (description_size > 256)
        return EFI_BAD_BUFFER_SIZE;

    status = uefi_call_wrapper(
        BS->LocateProtocol, 3, &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2);
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->HashLogExtendEvent == NULL)
        return EFI_NOT_FOUND;

    event_allocation = sizeof(uint32_t) +
                       sizeof(NEB_TCG2_EVENT_HEADER) +
                       description_size + sizeof(image_digest);
    event = AllocateZeroPool(event_allocation);
    if (event == NULL)
        return EFI_OUT_OF_RESOURCES;

    event->Size = (uint32_t)(sizeof(NEB_TCG2_EVENT_HEADER) +
                             description_size + sizeof(image_digest));
    event->Header.HeaderSize = sizeof(NEB_TCG2_EVENT_HEADER);
    event->Header.HeaderVersion = EFI_TCG2_EVENT_HEADER_VERSION;
    event->Header.PCRIndex = NEB_TPM_PCR_BOOT;
    event->Header.EventType = EV_EFI_ACTION;
    memcpy(event->Event, description, description_size);
    memcpy(event->Event + description_size, image_digest, sizeof(image_digest));

    status = uefi_call_wrapper(
        tcg2->HashLogExtendEvent,
        5,
        tcg2,
        0,
        (uint64_t)(uintptr_t)image_digest,
        sizeof(image_digest),
        event
    );

    memset(image_digest, 0, sizeof(image_digest));
    FreePool(event);
    return status;
}
