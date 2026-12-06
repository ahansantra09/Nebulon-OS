#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "neb_tpm.h"
#include "sha256.h"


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
#define TPM_CC_READ_PUBLIC 0x00000173U
#define TPM_CC_RSA_DECRYPT 0x00000159U
#define TPM_RH_PW 0x40000009U
#define TPM_ALG_RSA 0x0001U
#define TPM_ALG_NULL 0x0010U
#define TPM_ALG_OAEP 0x0017U
#define TPM_ALG_SHA256 0x000BU
#define NEB_TPM_DEVICE_WRAP_HANDLE 0x81010002U
#define NEB_TPM_NBKM_SIZE 114U
#define NEB_TPM_RSA3072_SIZE 384U
#define TPM_RH_NULL        0x40000007U
#define NEB_TPM_KEY_NV_INDEX 0x01800001U
#define NEB_TPM_ROLLBACK_NBM_NV_INDEX 0x01800002U
#define NEB_TPM_ROLLBACK_STAGE2_NV_INDEX 0x01800003U
#define NEB_TPM_ROLLBACK_NBT_NV_INDEX    0x01800004U
#define NEB_TPM_ROLLBACK_NCFG_NV_INDEX   0x01800005U
#define NEB_TPM_ROLLBACK_NBA_NV_INDEX    0x01800006U
#define NEB_TPM_MASTER_KEY_SIZE 32U
#define NEB_TPM_SALT_SIZE       32U
#define NEB_TPM_NV_DATA_SIZE    (NEB_TPM_MASTER_KEY_SIZE + NEB_TPM_SALT_SIZE)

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

    TPM_DBG_PUTS("[TPM] command ");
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

    /* OutputParameterBlockSize is an IN capacity, not an IN/OUT pointer.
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
    uint8_t random_bytes[NEB_TPM_MASTER_KEY_SIZE])
{
    uint32_t collected = 0;

    if (random_bytes == NULL)
        return EFI_INVALID_PARAMETER;

    memset(random_bytes, 0, NEB_TPM_MASTER_KEY_SIZE);

    /*
     * TPM2_GetRandom is permitted to return fewer bytes than requested.
     * Accumulate bounded non-empty responses until the nonce is complete.
     */
    while (collected < NEB_TPM_MASTER_KEY_SIZE) {
        uint8_t command[12];
        uint8_t response[64];
        UINTN offset = 0;
        uint32_t response_size = sizeof(response);
        uint16_t requested = (uint16_t)(NEB_TPM_MASTER_KEY_SIZE - collected);
        uint16_t received;
        EFI_STATUS status;

        neb_put16(command, &offset, TPM_ST_NO_SESSIONS);
        neb_put32(command, &offset, sizeof(command));
        neb_put32(command, &offset, TPM_CC_GET_RANDOM);
        neb_put16(command, &offset, requested);

        status = neb_tpm_submit(tcg2, command, sizeof(command),
                                response, &response_size);
        if (EFI_ERROR(status)) {
            memset(random_bytes, 0, NEB_TPM_MASTER_KEY_SIZE);
            return status;
        }

        if (response_size < 12) {
            memset(random_bytes, 0, NEB_TPM_MASTER_KEY_SIZE);
            return EFI_DEVICE_ERROR;
        }

        received = neb_get16(response + 10);
        if (received == 0 || received > requested ||
            response_size < (uint32_t)(12U + received)) {
            memset(random_bytes, 0, NEB_TPM_MASTER_KEY_SIZE);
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
    uint8_t nonce[NEB_TPM_MASTER_KEY_SIZE];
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
neb_tpm_nv_read_key(
    NEB_TCG2_PROTOCOL *tcg2,
    uint32_t session_handle,
    uint8_t material[NEB_TPM_NV_DATA_SIZE])
{
    uint8_t command[48];
    uint8_t response[128];
    UINTN offset = 0;
    uint32_t response_size = sizeof(response);
    uint32_t parameter_size;
    uint16_t key_size;
    EFI_STATUS status;

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, 35);
    neb_put32(command, &offset, TPM_CC_NV_READ);
    neb_put32(command, &offset, NEB_TPM_KEY_NV_INDEX);
    neb_put32(command, &offset, NEB_TPM_KEY_NV_INDEX);
    neb_put32(command, &offset, 9);        /* authorizationSize */
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0);        /* nonce */
    command[offset++] = 0x01;              /* continueSession */
    neb_put16(command, &offset, 0);        /* hmac */
    neb_put16(command, &offset, NEB_TPM_NV_DATA_SIZE);
    neb_put16(command, &offset, 0);        /* offset */

    status = neb_tpm_submit(tcg2, command, (uint32_t)offset,
                            response, &response_size);
    if (EFI_ERROR(status))
        return EFI_NOT_FOUND;

    if (response_size < 16)
        return EFI_DEVICE_ERROR;
    parameter_size = neb_get32(response + 10);
    if (parameter_size < 2U + NEB_TPM_NV_DATA_SIZE ||
        response_size < 14U + parameter_size)
        return EFI_DEVICE_ERROR;

    key_size = neb_get16(response + 14);
    if (key_size != NEB_TPM_NV_DATA_SIZE)
        return EFI_SECURITY_VIOLATION;

    memcpy(material, response + 16, NEB_TPM_NV_DATA_SIZE);
    return EFI_SUCCESS;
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

/*
 * Read the 32-byte master key followed by its 32-byte HKDF salt from
 * TPM NV index 0x01800001. The index must have POLICYREAD bound to
 * SHA-256 PCR 7. This is
 * intentionally fail-closed: there is no embedded-key or plaintext
 * fallback when the TPM, index, or PCR policy is unavailable.
 */
EFI_STATUS
NebTpmReadEncryptionKey(
    uint8_t key[NEB_TPM_MASTER_KEY_SIZE],
    uint8_t salt[NEB_TPM_SALT_SIZE])
{
    EFI_STATUS status;
    NEB_TCG2_PROTOCOL *tcg2 = NULL;
    uint32_t session_handle = 0;
    uint8_t material[NEB_TPM_NV_DATA_SIZE];

    if (key == NULL || salt == NULL)
        return EFI_INVALID_PARAMETER;
    neb_tpm_debug_init();
    TPM_DBG_PUTS("[TPM] locate TCG2 protocol\n");
    memset(key, 0, NEB_TPM_MASTER_KEY_SIZE);
    memset(salt, 0, NEB_TPM_SALT_SIZE);
    memset(material, 0, sizeof(material));

    status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2
    );
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->SubmitCommand == NULL) {
        TPM_DBG_PUTS("[TPM] TCG2 protocol unavailable\n");
        TPM_DBG_HEX(status);
        TPM_DBG_PUTS("\n");
        return EFI_NOT_FOUND;
    }

    TPM_DBG_PUTS("[TPM] starting PCR7 policy session\n");
    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        return status;

    TPM_DBG_PUTS("[TPM] applying PCR7 policy\n");
    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (!EFI_ERROR(status)) {
        TPM_DBG_PUTS("[TPM] reading protected NV key material\n");
        status = neb_tpm_nv_read_key(tcg2, session_handle, material);
    }
    if (!EFI_ERROR(status)) {
        memcpy(key, material, NEB_TPM_MASTER_KEY_SIZE);
        memcpy(salt, material + NEB_TPM_MASTER_KEY_SIZE, NEB_TPM_SALT_SIZE);
    }
    memset(material, 0, sizeof(material));

    neb_tpm_flush_session(tcg2, session_handle);
    if (EFI_ERROR(status)) {
        memset(key, 0, NEB_TPM_MASTER_KEY_SIZE);
        memset(salt, 0, NEB_TPM_SALT_SIZE);
    }

    return status;
}



/* Read the TPM-resident RSA public area and convert it to DER SubjectPublicKeyInfo.
 * The DER encoding is identical to OpenSSL's i2d_PUBKEY output, allowing the
 * 16-byte NBDE device identifier to be checked without exporting private data.
 */
static int
neb_der_length(uint8_t *out, UINTN *offset, UINTN length)
{
    if (length < 128) {
        out[(*offset)++] = (uint8_t)length;
        return 0;
    }
    if (length <= 0xFF) {
        out[(*offset)++] = 0x81;
        out[(*offset)++] = (uint8_t)length;
        return 0;
    }
    if (length <= 0xFFFF) {
        out[(*offset)++] = 0x82;
        out[(*offset)++] = (uint8_t)(length >> 8);
        out[(*offset)++] = (uint8_t)length;
        return 0;
    }
    return -1;
}

static int
neb_der_integer(uint8_t *out, UINTN *offset, const uint8_t *value, UINTN size)
{
    UINTN first = 0;
    UINTN length;
    while (first + 1 < size && value[first] == 0)
        first++;
    length = size - first;
    out[(*offset)++] = 0x02;
    if ((value[first] & 0x80) != 0)
        length++;
    if (length < 128) {
        out[(*offset)++] = (uint8_t)length;
    } else if (length <= 255) {
        out[(*offset)++] = 0x81;
        out[(*offset)++] = (uint8_t)length;
    } else if (length <= 0xFFFF) {
        out[(*offset)++] = 0x82;
        out[(*offset)++] = (uint8_t)(length >> 8);
        out[(*offset)++] = (uint8_t)length;
    } else {
        return -1;
    }
    if ((value[first] & 0x80) != 0)
        out[(*offset)++] = 0;
    memcpy(out + *offset, value + first, size - first);
    *offset += size - first;
    return 0;
}

static EFI_STATUS
neb_tpm_read_device_public(
    NEB_TCG2_PROTOCOL *tcg2,
    uint8_t der_spki[512],
    UINTN *der_size)
{
    uint8_t command[14], response[1024];
    UINTN command_size = 0, offset, public_size, p;
    uint32_t response_size = sizeof(response);
    uint16_t type, name_alg, policy_size, sym_alg, scheme, key_bits;
    uint32_t exponent;
    uint16_t modulus_size;
    const uint8_t *modulus;
    uint8_t rsa_der[512], spki_body[512];
    UINTN rsa_off = 0, body_off = 0, final_off = 0;
    static const uint8_t rsa_alg[] = {
        0x30,0x0D,0x06,0x09,0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01,0x05,0x00
    };
    EFI_STATUS status;

    neb_put16(command, &command_size, TPM_ST_NO_SESSIONS);
    neb_put32(command, &command_size, sizeof(command));
    neb_put32(command, &command_size, TPM_CC_READ_PUBLIC);
    neb_put32(command, &command_size, NEB_TPM_DEVICE_WRAP_HANDLE);
    status = neb_tpm_submit(tcg2, command, (uint32_t)command_size,
                            response, &response_size);
    if (EFI_ERROR(status))
        return status;
    if (response_size < 16)
        return EFI_DEVICE_ERROR;

    public_size = neb_get16(response + 10);
    if (public_size < 16 || public_size > response_size - 12)
        return EFI_DEVICE_ERROR;
    p = 12;
    type = neb_get16(response + p); p += 2;
    name_alg = neb_get16(response + p); p += 2;
    p += 4; /* objectAttributes */
    policy_size = neb_get16(response + p); p += 2;
    if (p + policy_size + 2 > 12 + public_size)
        return EFI_DEVICE_ERROR;
    p += policy_size;
    if (type != TPM_ALG_RSA || name_alg != TPM_ALG_SHA256)
        return EFI_UNSUPPORTED;

    sym_alg = neb_get16(response + p); p += 2;
    if (sym_alg != TPM_ALG_NULL)
        return EFI_UNSUPPORTED;
    scheme = neb_get16(response + p); p += 2;
    if (scheme != TPM_ALG_NULL)
        return EFI_UNSUPPORTED;
    key_bits = neb_get16(response + p); p += 2;
    exponent = neb_get32(response + p); p += 4;
    if (exponent == 0)
        exponent = 65537;
    modulus_size = neb_get16(response + p); p += 2;
    if (key_bits != 3072 || modulus_size != NEB_TPM_RSA3072_SIZE ||
        p + modulus_size > 12 + public_size)
        return EFI_SECURITY_VIOLATION;
    modulus = response + p;

    /* DER RSAPublicKey ::= SEQUENCE { modulus INTEGER, publicExponent INTEGER }. */
    rsa_der[rsa_off++] = 0x30;
    {
        UINTN len_pos = rsa_off++;
        if (neb_der_integer(rsa_der, &rsa_off, modulus, modulus_size) != 0)
            return EFI_DEVICE_ERROR;
        {
            uint8_t exp_bytes[4] = {
                (uint8_t)(exponent >> 24), (uint8_t)(exponent >> 16),
                (uint8_t)(exponent >> 8), (uint8_t)exponent
            };
            if (neb_der_integer(rsa_der, &rsa_off, exp_bytes, sizeof(exp_bytes)) != 0)
                return EFI_DEVICE_ERROR;
        }
        if (rsa_off - len_pos - 1 >= 128) {
            UINTN body_len = rsa_off - len_pos - 1;
            memmove(rsa_der + len_pos + 2, rsa_der + len_pos + 1, body_len);
            rsa_der[len_pos] = 0x82;
            rsa_der[len_pos + 1] = (uint8_t)body_len;
            rsa_der[len_pos + 2] = (uint8_t)0; /* overwritten below */
            /* This branch is replaced by the exact two-byte length below. */
            rsa_der[len_pos + 1] = (uint8_t)(body_len >> 8);
            rsa_der[len_pos + 2] = (uint8_t)body_len;
            rsa_off++;
        } else {
            rsa_der[len_pos] = (uint8_t)(rsa_off - len_pos - 1);
        }
    }

    memcpy(spki_body + body_off, rsa_alg, sizeof(rsa_alg));
    body_off += sizeof(rsa_alg);
    spki_body[body_off++] = 0x03;
    {
        UINTN bit_len = 1 + rsa_off;
        if (neb_der_length(spki_body, &body_off, bit_len) != 0)
            return EFI_DEVICE_ERROR;
        spki_body[body_off++] = 0;
        memcpy(spki_body + body_off, rsa_der, rsa_off);
        body_off += rsa_off;
    }

    der_spki[final_off++] = 0x30;
    if (neb_der_length(der_spki, &final_off, body_off) != 0)
        return EFI_DEVICE_ERROR;
    memcpy(der_spki + final_off, spki_body, body_off);
    final_off += body_off;
    *der_size = final_off;
    memset(response, 0, sizeof(response));
    memset(rsa_der, 0, sizeof(rsa_der));
    memset(spki_body, 0, sizeof(spki_body));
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
    uint8_t der[512], digest[32];
    UINTN der_size = 0, offset = 0;
    uint8_t command[512], response[256];
    uint32_t response_size = sizeof(response);
    uint32_t parameter_size;
    uint16_t plaintext_size;
    uint32_t session_handle = 0;
    UINTN i;

    if (wrapped_key == NULL || expected_device_id == NULL ||
        nbkm_keyfile == NULL || wrapped_size != NEB_TPM_RSA3072_SIZE)
        return EFI_INVALID_PARAMETER;
    memset(nbkm_keyfile, 0, NEB_TPM_NBKM_SIZE);
    status = uefi_call_wrapper(BS->LocateProtocol, 3,
        &gNebTcg2ProtocolGuid, NULL, (VOID **)&tcg2);
    if (EFI_ERROR(status) || tcg2 == NULL || tcg2->SubmitCommand == NULL)
        return EFI_NOT_FOUND;

    status = neb_tpm_read_device_public(tcg2, der, &der_size);
    if (EFI_ERROR(status))
        goto done;
    neb_sha256(der, der_size, digest);
    if (memcmp(digest, expected_device_id, 16) != 0) {
        status = EFI_SECURITY_VIOLATION;
        goto done;
    }

    /* The TPM object is userwithpolicy: PCR 7 must match its creation policy. */
    status = neb_tpm_start_policy_session(tcg2, &session_handle);
    if (EFI_ERROR(status))
        goto done;
    status = neb_tpm_policy_pcr7(tcg2, session_handle);
    if (EFI_ERROR(status))
        goto done;

    neb_put16(command, &offset, TPM_ST_SESSIONS);
    neb_put32(command, &offset, 0);
    neb_put32(command, &offset, TPM_CC_RSA_DECRYPT);
    neb_put32(command, &offset, NEB_TPM_DEVICE_WRAP_HANDLE);
    neb_put32(command, &offset, 9); /* authorizationSize */
    neb_put32(command, &offset, session_handle);
    neb_put16(command, &offset, 0); /* nonce */
    command[offset++] = 0;          /* session attributes */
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
    for (i = 0; i < sizeof(der); ++i) ((volatile uint8_t *)der)[i] = 0;
    for (i = 0; i < sizeof(digest); ++i) ((volatile uint8_t *)digest)[i] = 0;
    for (i = 0; i < sizeof(command); ++i) ((volatile uint8_t *)command)[i] = 0;
    for (i = 0; i < sizeof(response); ++i) ((volatile uint8_t *)response)[i] = 0;
    return status;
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
