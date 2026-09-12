/*
 * neb_tpm_tcg.c - Minimal TPM 2.0 TIS Command Interface
 *
 * TPM 2.0 operations via TIS (TPM Interface Specification) MMIO.
 * Provides: Startup, PCR_Extend, PCR_Read, NV_Read, NV_Write.
 *
 * Designed for QEMU swtpm and real TPM 2.0 hardware.
 * No heap allocation, minimal code size.
 *
 * Nebulon Security Module v7.0
 */

#include "../include/neb_tpm_tcg.h"
#include <string.h>

/* ============================================================
 * TIS MMIO Access
 * ============================================================ */

static volatile uint8_t *tis_reg(NEB_TPM_CTX *ctx, uint32_t offset)
{
    return (volatile uint8_t *)((uintptr_t)ctx->tis_base + offset);
}

static void tis_write(NEB_TPM_CTX *ctx, uint32_t offset, uint8_t val)
{
    *tis_reg(ctx, offset) = val;
}

static void tis_write_u32(NEB_TPM_CTX *ctx, uint32_t offset, uint32_t val)
{
    tis_write(ctx, offset + 0, (uint8_t)(val));
    tis_write(ctx, offset + 1, (uint8_t)(val >> 8));
    tis_write(ctx, offset + 2, (uint8_t)(val >> 16));
    tis_write(ctx, offset + 3, (uint8_t)(val >> 24));
}

static uint8_t tis_read(NEB_TPM_CTX *ctx, uint32_t offset)
{
    return *tis_reg(ctx, offset);
}

/* ============================================================
 * TIS Protocol
 * ============================================================ */

static int tis_wait_ready(NEB_TPM_CTX *ctx, int timeout_ms)
{
    int i;
    for(i = 0; i < timeout_ms * 1000; i++)
    {
        uint8_t status = tis_read(ctx, TPM_TIS_REG_STATUS);
        if(status & TPM_TIS_STATUS_COMMAND_READY)
            return 0;
    }
    return -1;
}

static int tis_wait_data_avail(NEB_TPM_CTX *ctx, int timeout_ms)
{
    int i;
    for(i = 0; i < timeout_ms * 1000; i++)
    {
        uint8_t status = tis_read(ctx, TPM_TIS_REG_STATUS);
        if(status & TPM_TIS_STATUS_DATA_AVAIL)
            return 0;
    }
    return -1;
}

static int tis_waitkształc(NEB_TPM_CTX *ctx, int timeout_ms)
{
    int i;
    for(i = 0; i < timeout_ms * 1000; i++)
    {
        uint8_t status = tis_read(ctx, TPM_TIS_REG_STATUS);
        if(status & TPM_TIS_STATUS_VALID)
            return 0;
    }
    return -1;
}

static int tis_claim_access(NEB_TPM_CTX *ctx)
{
    tis_write(ctx, TPM_TIS_REG_ACCESS, TPM_TIS_ACCESS_REQUEST_USE);
    int i;
    for(i = 0; i < 1000000; i++)
    {
        uint8_t access = tis_read(ctx, TPM_TIS_REG_ACCESS);
        if(access & TPM_TIS_ACCESS_SEIZE_VALID)
        {
            if(access & TPM_TIS_ACCESS_SEIZED)
                return -1; /* Seized by another locality */
            return 0; /* Granted */
        }
    }
    return -1;
}

/* ============================================================
 * TIS Command Send/Receive
 * ============================================================ */

static int tis_send_command(NEB_TPM_CTX *ctx, const uint8_t *cmd, size_t cmd_size)
{
    size_t i;
    uint16_t burst;
    size_t sent = 0;

    /* Wait for command ready */
    if(tis_wait_ready(ctx, 3000) != 0)
        return -1;

    /* Reset FIFO */
    tis_write(ctx, TPM_TIS_REG_STATUS, TPM_TIS_STATUS_COMMAND_READY);

    /* Send command bytes */
    while(sent < cmd_size)
    {
        burst = tis_read(ctx, TPM_TIS_REG_BURST_COUNT);
        if(burst == 0)
            burst = 1;

        while(burst > 0 && sent < cmd_size)
        {
            tis_write(ctx, TPM_TIS_REG_DATA_FIFO, cmd[sent]);
            sent++;
            burst--;
        }
    }

    /* Trigger execution */
    tis_write(ctx, TPM_TIS_REG_STATUS, TPM_TIS_STATUS_GO);

    return 0;
}

static int tis_receive_response(NEB_TPM_CTX *ctx, uint8_t *rsp, size_t rsp_size, size_t *actual_size)
{
    size_t received = 0;
    uint16_t burst;

    /* Wait for data available */
    if(tis_wait_data_avail(ctx, 3000) != 0)
        return -1;

    /* Read response size first (4 bytes after tag) */
    uint32_t total_size = 0;

    /* Read header */
    while(received < 10 && received < rsp_size)
    {
        burst = tis_read(ctx, TPM_TIS_REG_BURST_COUNT);
        if(burst == 0)
            burst = 1;

        while(burst > 0 && received < rsp_size)
        {
            rsp[received] = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
            received++;
            burst--;
        }
    }

    /* Parse total size from response */
    if(received >= 6)
    {
        total_size = (uint32_t)rsp[2] | ((uint32_t)rsp[3] << 8) |
                     ((uint32_t)rsp[4] << 16) | ((uint32_t)rsp[5] << 24);
    }

    /* Read remaining bytes */
    while(received < total_size && received < rsp_size)
    {
        /* Check if more data available */
        uint8_t status = tis_read(ctx, TPM_TIS_REG_STATUS);
        if(!(status & TPM_TIS_STATUS_DATA_AVAIL))
            break;

        burst = tis_read(ctx, TPM_TIS_REG_BURST_COUNT);
        if(burst == 0)
            burst = 1;

        while(burst > 0 && received < rsp_size && received < total_size)
        {
            rsp[received] = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
            received++;
            burst--;
        }
    }

    *actual_size = received;

    /* Reset TPM to ready state */
    tis_write(ctx, TPM_TIS_REG_STATUS, TPM_TIS_STATUS_COMMAND_READY);

    return 0;
}

/* ============================================================
 * TPM 2.0 Command Builders
 * ============================================================ */

/*
 * TPM2_Startup(TPM_SU_CLEAR).
 * Tag: TPM_ST_COMMANDS (0x00C1)
 * CC: 0x00000143
 */
static uint32_t build_startup_cmd(uint8_t *cmd, size_t *cmd_size, uint16_t startup_type)
{
    TPM2_CMD_HEADER *hdr = (TPM2_CMD_HEADER *)cmd;

    hdr->tag = 0x00C1;  /* TPM_ST_COMMANDS */
    hdr->code = 0x00000143;  /* CC_Startup */

    /* Payload: startup_type (2 bytes) */
    cmd[10] = (uint8_t)(startup_type);
    cmd[11] = (uint8_t)(startup_type >> 8);

    hdr->size = 12;
    *cmd_size = 12;
    return TPM_RC_SUCCESS;
}

/*
 * TPM2_PCR_Extend.
 * Tag: TPM_ST_NO_SESSIONS (0x0080)
 * CC: 0x00000182
 *
 * Structure:
 *   pcrIndex (4)
 *   digestCount (2)
 *   digest[0].alg (2)
 *   digest[0].hash (32 for SHA-256)
 */
static uint32_t build_pcr_extend_cmd(uint8_t *cmd, size_t *cmd_size,
                                     uint32_t pcr_index,
                                     const uint8_t *digest, size_t digest_size)
{
    TPM2_CMD_HEADER *hdr = (TPM2_CMD_HEADER *)cmd;
    size_t offset = 10; /* After header */

    hdr->tag = 0x0080;  /* TPM_ST_NO_SESSIONS */
    hdr->code = 0x00000182;  /* CC_PCR_Extend */

    /* pcrIndex */
    cmd[offset++] = (uint8_t)(pcr_index);
    cmd[offset++] = (uint8_t)(pcr_index >> 8);
    cmd[offset++] = (uint8_t)(pcr_index >> 16);
    cmd[offset++] = (uint8_t)(pcr_index >> 24);

    /* digestCount = 1 */
    cmd[offset++] = 0x01;
    cmd[offset++] = 0x00;

    /* digest[0].hashAlg = TPM_ALG_SHA256 */
    cmd[offset++] = (uint8_t)(TPM_ALG_SHA256);
    cmd[offset++] = (uint8_t)(TPM_ALG_SHA256 >> 8);

    /* digest[0].digest */
    memcpy(cmd + offset, digest, digest_size);
    offset += digest_size;

    hdr->size = (uint32_t)offset;
    *cmd_size = offset;
    return TPM_RC_SUCCESS;
}

/*
 * TPM2_PCR_Read.
 * Tag: TPM_ST_NO_SESSIONS (0x0080)
 * CC: 0x0000017E
 */
static uint32_t build_pcr_read_cmd(uint8_t *cmd, size_t *cmd_size,
                                   uint32_t pcr_index)
{
    TPM2_CMD_HEADER *hdr = (TPM2_CMD_HEADER *)cmd;
    size_t offset = 10;

    hdr->tag = 0x0080;
    hdr->code = 0x0000017E;  /* CC_PCR_Read */

    /* TPML_PCR_SELECTION */
    /* count = 1 */
    cmd[offset++] = 0x01;
    cmd[offset++] = 0x00;
    cmd[offset++] = 0x00;
    cmd[offset++] = 0x00;

    /* hashAlg = TPM_ALG_SHA256 */
    cmd[offset++] = (uint8_t)(TPM_ALG_SHA256);
    cmd[offset++] = (uint8_t)(TPM_ALG_SHA256 >> 8);

    /* sizeofSelect = 1 (PCR 0-7 in one byte) */
    cmd[offset++] = 0x01;

    /* pcrSelect[0]: bit (pcr_index % 8) set */
    cmd[offset++] = (uint8_t)(1 << (pcr_index % 8));

    hdr->size = (uint32_t)offset;
    *cmd_size = offset;
    return TPM_RC_SUCCESS;
}

/* ============================================================
 * Public API
 * ============================================================ */

void neb_tpm_tcg_init(NEB_TPM_CTX *ctx, uint32_t base_addr, uint8_t locality)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->tis_base = base_addr;
    ctx->locality = locality;
    ctx->pcr_count = 24;  /* Default for TPM 2.0 */
}

uint32_t neb_tpm_startup(NEB_TPM_CTX *ctx, uint16_t startup_type)
{
    uint8_t cmd[TPM_MAX_CMD_SIZE];
    uint8_t rsp[TPM_MAX_RSP_SIZE];
    size_t cmd_size, rsp_size;
    uint32_t rc;

    /* Claim TIS access */
    if(tis_claim_access(ctx) != 0)
        return TPM_RC_DISABLED;

    /* Build and send Startup command */
    build_startup_cmd(cmd, &cmd_size, startup_type);
    if(tis_send_command(ctx, cmd, cmd_size) != 0)
        return TPM_RC_COMMAND_CODE;

    /* Receive response */
    if(tis_receive_response(ctx, rsp, sizeof(rsp), &rsp_size) != 0)
        return TPM_RC_COMMAND_CODE;

    /* Parse response code */
    if(rsp_size >= 10)
    {
        rc = (uint32_t)rsp[6] | ((uint32_t)rsp[7] << 8) |
             ((uint32_t)rsp[8] << 16) | ((uint32_t)rsp[9] << 24);
    }
    else
    {
        rc = TPM_RC_COMMAND_CODE;
    }

    if(rc == TPM_RC_SUCCESS)
        ctx->initialized = 1;

    return rc;
}

uint32_t neb_tpm_pcr_extend(NEB_TPM_CTX *ctx, uint32_t pcr_index,
                            const uint8_t *digest, size_t digest_size)
{
    uint8_t cmd[TPM_MAX_CMD_SIZE];
    uint8_t rsp[TPM_MAX_RSP_SIZE];
    size_t cmd_size, rsp_size;
    uint32_t rc;

    if(!ctx->initialized)
        return TPM_RC_DISABLED;

    if(pcr_index >= ctx->pcr_count)
        return TPM_RC_BAD_PARAM;

    if(digest_size != TPM_SHA256_DIGEST_SIZE)
        return TPM_RC_BAD_PARAM;

    build_pcr_extend_cmd(cmd, &cmd_size, pcr_index, digest, digest_size);

    if(tis_send_command(ctx, cmd, cmd_size) != 0)
        return TPM_RC_COMMAND_CODE;

    if(tis_receive_response(ctx, rsp, sizeof(rsp), &rsp_size) != 0)
        return TPM_RC_COMMAND_CODE;

    if(rsp_size >= 10)
    {
        rc = (uint32_t)rsp[6] | ((uint32_t)rsp[7] << 8) |
             ((uint32_t)rsp[8] << 16) | ((uint32_t)rsp[9] << 24);
    }
    else
    {
        rc = TPM_RC_COMMAND_CODE;
    }

    return rc;
}

uint32_t neb_tpm_pcr_read(NEB_TPM_CTX *ctx, uint32_t pcr_index,
                          uint8_t *out_digest, size_t digest_size)
{
    uint8_t cmd[TPM_MAX_CMD_SIZE];
    uint8_t rsp[TPM_MAX_RSP_SIZE];
    size_t cmd_size, rsp_size;
    uint32_t rc;

    if(!ctx->initialized)
        return TPM_RC_DISABLED;

    if(pcr_index >= ctx->pcr_count)
        return TPM_RC_BAD_PARAM;

    build_pcr_read_cmd(cmd, &cmd_size, pcr_index);

    if(tis_send_command(ctx, cmd, cmd_size) != 0)
        return TPM_RC_COMMAND_CODE;

    if(tis_receive_response(ctx, rsp, sizeof(rsp), &rsp_size) != 0)
        return TPM_RC_COMMAND_CODE;

    /* Parse response */
    if(rsp_size >= 10)
    {
        rc = (uint32_t)rsp[6] | ((uint32_t)rsp[7] << 8) |
             ((uint32_t)rsp[8] << 16) | ((uint32_t)rsp[9] << 24);
    }
    else
    {
        return TPM_RC_COMMAND_CODE;
    }

    if(rc != TPM_RC_SUCCESS)
        return rc;

    /* Extract PCR digest from response
     * Response format: tag(2) size(4) code(4) pcrUpdateCounter(4) ...
     * For simplicity, copy the first digest_size bytes after the fixed fields */
    if(rsp_size >= 14 + digest_size)
    {
        memcpy(out_digest, rsp + 14, digest_size);
    }
    else
    {
        return TPM_RC_COMMAND_CODE;
    }

    return TPM_RC_SUCCESS;
}

uint32_t neb_tpm_nv_write(NEB_TPM_CTX *ctx, uint32_t nv_index,
                           const uint8_t *data, size_t data_size)
{
    uint32_t cmd_size;
    uint32_t ret;

    if(!ctx || !data || data_size == 0)
        return TPM_RC_PARAMETER_NULL;

    if(!tis_wait_ready(ctx, 3000))
        return TPM_RC_TIMEOUT;

    /* Build TPM2_NV_Write command:
     *   tag = 0x00C1 (command, 1 auth session)
     *   commandSize = header(10) + authHandle(4) + nvIndex(4) + data size(4) + data
     *   commandCode = 0x00000138
     *   authHandle = TPM_RH_OWNER (0x00000040)
     *   nvIndex = nv_index
     *   data.size = data_size
     *   data[] = data
     */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00C1);       /* TAG */
    cmd_size = 10 + 4 + 4 + 4 + (uint32_t)data_size;
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, cmd_size);      /* commandSize */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00000138);   /* TPM2_NV_Write */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00000040);   /* authHandle = TPMS_H_OWNER */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, nv_index);      /* nvIndex */

    /* Write data with size prefix */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, (uint32_t)data_size);
    for(size_t i = 0; i < data_size; i++)
    {
        tis_write(ctx, TPM_TIS_REG_DATA_FIFO, data[i]);
    }

    if(!tis_wait_data_avail(ctx, 3000))
        return TPM_RC_TIMEOUT;

    /* Read response: tag(2) + size(4) + code(4) */
    uint8_t resp_tag_lo = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_tag_hi = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_0 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_1 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_2 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_3 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_0 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_1 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_2 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_3 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);

    ret = (uint32_t)resp_code_0 |
          ((uint32_t)resp_code_1 << 8) |
          ((uint32_t)resp_code_2 << 16) |
          ((uint32_t)resp_code_3 << 24);

    return ret;
}

uint32_t neb_tpm_nv_read(NEB_TPM_CTX *ctx, uint32_t nv_index,
                          uint8_t *out_data, size_t *out_size)
{
    uint32_t ret;

    if(!ctx || !out_data || !out_size)
        return TPM_RC_PARAMETER_NULL;

    if(!tis_wait_ready(ctx, 3000))
        return TPM_RC_TIMEOUT;

    /* Build TPM2_NV_Read command:
     *   tag = 0x00C1 (command, 1 auth session)
     *   commandSize = 10 + 4 + 4 + 4 = 22
     *   commandCode = 0x00000137
     *   authHandle = TPM_RH_OWNER (0x00000040)
     *   nvIndex = nv_index
     *   size = min(out_size, 1024)
     */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00C1);       /* TAG */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 22);            /* commandSize */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00000137);   /* TPM2_NV_Read */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, 0x00000040);   /* authHandle = TPMS_H_OWNER */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, nv_index);      /* nvIndex */
    tis_write_u32(ctx, TPM_TIS_REG_DATA_FIFO, (uint32_t)(*out_size > 1024 ? 1024 : *out_size));

    if(!tis_wait_data_avail(ctx, 3000))
        return TPM_RC_TIMEOUT;

    /* Read response header */
    uint8_t resp_tag_lo = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_tag_hi = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_0 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_1 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_2 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_size_3 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_0 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_1 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_2 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t resp_code_3 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);

    ret = (uint32_t)resp_code_0 |
          ((uint32_t)resp_code_1 << 8) |
          ((uint32_t)resp_code_2 << 16) |
          ((uint32_t)resp_code_3 << 24);

    if(ret != TPM_RC_SUCCESS)
        return ret;

    /* Read response data (size-prefixed) */
    uint8_t data_size_0 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t data_size_1 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t data_size_2 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint8_t data_size_3 = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    uint32_t data_size = (uint32_t)data_size_0 |
                         ((uint32_t)data_size_1 << 8) |
                         ((uint32_t)data_size_2 << 16) |
                         ((uint32_t)data_size_3 << 24);

    if(data_size > *out_size)
        data_size = (uint32_t)*out_size;

    for(size_t i = 0; i < data_size; i++)
    {
        out_data[i] = tis_read(ctx, TPM_TIS_REG_DATA_FIFO);
    }

    *out_size = data_size;
    return TPM_RC_SUCCESS;
}
