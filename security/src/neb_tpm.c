/*
 * neb_tpm.c - Nebulon TPM 2.0 Interface (Host-Side Only)
 *
 * Provides a backend-agnostic TPM interface. On the host side,
 * only the null backend is available (returns UNAVAILABLE).
 * A real TPM backend can be registered at runtime via
 * neb_tpm_register_backend().
 *
 * Nebulon Security Module v2.0
 */

#include "neb_tpm.h"
#include <string.h>
#include <stdlib.h>

/* ================================================================
 * TPM Context
 * ================================================================ */

struct neb_tpm_context {
    const NEB_TPM_OPS *ops;
    void *backend_ctx;
    int initialized;
};

/* ================================================================
 * Null backend (no TPM available)
 * ================================================================ */

static NEB_TPM_RESULT null_startup(void *ctx, uint32_t type) { (void)ctx; (void)type; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_shutdown(void *ctx) { (void)ctx; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_pcr_extend(void *ctx, uint32_t idx, const void *d, uint32_t s) { (void)ctx; (void)idx; (void)d; (void)s; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_pcr_read(void *ctx, uint32_t idx, uint8_t out[32]) { (void)ctx; (void)idx; memset(out, 0, 32); return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_nv_define(void *ctx, uint32_t idx, uint32_t sz) { (void)ctx; (void)idx; (void)sz; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_nv_read(void *ctx, uint32_t idx, void *out, uint32_t *sz) { (void)ctx; (void)idx; (void)out; (void)sz; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_nv_write(void *ctx, uint32_t idx, const void *d, uint32_t s) { (void)ctx; (void)idx; (void)d; (void)s; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_create_sealed(void *ctx, const uint32_t *pcr, uint32_t pcr_n, const void *d, uint32_t s, void **out, uint32_t *out_s) { (void)ctx; (void)pcr; (void)pcr_n; (void)d; (void)s; *out = NULL; *out_s = 0; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_load(void *ctx, const void *b, uint32_t s, uint32_t *h) { (void)ctx; (void)b; (void)s; *h = 0; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_unseal(void *ctx, uint32_t h, void **d, uint32_t *s) { (void)ctx; (void)h; *d = NULL; *s = 0; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_flush(void *ctx, uint32_t h) { (void)ctx; (void)h; return NEB_TPM_TPM_UNAVAILABLE; }
static NEB_TPM_RESULT null_raw_command(void *ctx, const void *c, uint32_t cs, void *r, uint32_t *rs) { (void)ctx; (void)c; (void)cs; (void)r; (void)rs; return NEB_TPM_TPM_UNAVAILABLE; }
static void null_destroy(void *ctx) { (void)ctx; }

static const NEB_TPM_OPS null_ops = {
    .name           = "null",
    .startup        = null_startup,
    .shutdown       = null_shutdown,
    .pcr_extend     = null_pcr_extend,
    .pcr_read       = null_pcr_read,
    .nv_define      = null_nv_define,
    .nv_read        = null_nv_read,
    .nv_write       = null_nv_write,
    .create_sealed  = null_create_sealed,
    .load           = null_load,
    .unseal         = null_unseal,
    .flush          = null_flush,
    .raw_command    = null_raw_command,
    .destroy        = null_destroy,
};

/* ================================================================
 * Backend Registration
 * ================================================================ */

static const NEB_TPM_OPS *g_registered_ops = NULL;
static void *g_registered_ctx = NULL;

void neb_tpm_register_backend(const NEB_TPM_OPS *ops, void *backend_ctx)
{
    g_registered_ops = ops;
    g_registered_ctx = backend_ctx;
}

/* ================================================================
 * Core API
 * ================================================================ */

NEB_TPM_RESULT neb_tpm_init(NEB_TPM_CONTEXT **ctx, const NEB_TPM_OPS *ops, void *backend_ctx)
{
    if (!ctx) return NEB_TPM_ERROR;
    *ctx = NULL;

    NEB_TPM_CONTEXT *c = (NEB_TPM_CONTEXT *)malloc(sizeof(NEB_TPM_CONTEXT));
    if (!c) return NEB_TPM_ERROR;

    memset(c, 0, sizeof(*c));

    if (ops) {
        c->ops = ops;
        c->backend_ctx = backend_ctx;
        c->initialized = 1;
    } else if (g_registered_ops) {
        c->ops = g_registered_ops;
        c->backend_ctx = g_registered_ctx;
        c->initialized = 1;
    } else {
        c->ops = &null_ops;
        c->backend_ctx = NULL;
        c->initialized = 0;
    }

    *ctx = c;
    return NEB_TPM_OK;
}

NEB_TPM_RESULT neb_tpm_init_uefi(NEB_TPM_CONTEXT **ctx)
{
    return neb_tpm_init(ctx, &null_ops, NULL);
}

NEB_TPM_RESULT neb_tpm_init_kernel(NEB_TPM_CONTEXT **ctx)
{
    if (!ctx) return NEB_TPM_ERROR;
    return neb_tpm_init(ctx, g_registered_ops, g_registered_ctx);
}

void neb_tpm_destroy(NEB_TPM_CONTEXT *ctx)
{
    if (!ctx) return;
    if (ctx->ops && ctx->ops->destroy)
        ctx->ops->destroy(ctx->backend_ctx);
    free(ctx);
}

int neb_tpm_is_available(NEB_TPM_CONTEXT *ctx)
{
    return ctx && ctx->initialized && ctx->ops;
}

const char *neb_tpm_backend_name(NEB_TPM_CONTEXT *ctx)
{
    if (!ctx || !ctx->ops || !ctx->ops->name)
        return "none";
    return ctx->ops->name;
}

/* ================================================================
 * Dispatch
 * ================================================================ */

NEB_TPM_RESULT neb_tpm_extend_pcr(
    NEB_TPM_CONTEXT *ctx, uint32_t pcr_index,
    const void *data, uint32_t data_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->pcr_extend)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->pcr_extend(ctx->backend_ctx, pcr_index, data, data_size);
}

NEB_TPM_RESULT neb_tpm_read_pcr(
    NEB_TPM_CONTEXT *ctx, uint32_t pcr_index,
    uint8_t out[32])
{
    if (!ctx || !ctx->ops || !ctx->ops->pcr_read)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->pcr_read(ctx->backend_ctx, pcr_index, out);
}

NEB_TPM_RESULT neb_tpm_seal(
    NEB_TPM_CONTEXT *ctx, const uint32_t *pcr_indices,
    uint32_t pcr_count, const void *data, uint32_t data_size,
    void **out_sealed, uint32_t *out_sealed_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->create_sealed)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->create_sealed(
        ctx->backend_ctx, pcr_indices, pcr_count,
        data, data_size, out_sealed, out_sealed_size);
}

NEB_TPM_RESULT neb_tpm_unseal(
    NEB_TPM_CONTEXT *ctx, const void *sealed,
    uint32_t sealed_size, void **out_data, uint32_t *out_data_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->load || !ctx->ops->unseal)
        return NEB_TPM_NO_BACKEND;

    uint32_t handle = 0;
    NEB_TPM_RESULT rc = ctx->ops->load(ctx->backend_ctx, sealed, sealed_size, &handle);
    if (rc != NEB_TPM_OK) return rc;

    rc = ctx->ops->unseal(ctx->backend_ctx, handle, out_data, out_data_size);
    ctx->ops->flush(ctx->backend_ctx, handle);
    return rc;
}

NEB_TPM_RESULT neb_tpm_nv_read(
    NEB_TPM_CONTEXT *ctx, uint32_t nv_index,
    void *out, uint32_t *out_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->nv_read)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->nv_read(ctx->backend_ctx, nv_index, out, out_size);
}

NEB_TPM_RESULT neb_tpm_nv_write(
    NEB_TPM_CONTEXT *ctx, uint32_t nv_index,
    const void *data, uint32_t data_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->nv_write)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->nv_write(ctx->backend_ctx, nv_index, data, data_size);
}

NEB_TPM_RESULT neb_tpm_read_key(
    NEB_TPM_CONTEXT *ctx, uint32_t key_slot,
    uint8_t key_out[32])
{
    if (!ctx || !ctx->ops) return NEB_TPM_NO_BACKEND;
    if (key_slot >= NEB_TPM_MAX_KEY_SLOTS || !key_out)
        return NEB_TPM_ERROR;

    uint32_t nv_index = NEB_TPM_NV_BASE + key_slot;
    uint32_t size = NEB_TPM_NV_SIZE;
    uint8_t buf[NEB_TPM_NV_SIZE];

    NEB_TPM_RESULT rc = neb_tpm_nv_read(ctx, nv_index, buf, &size);
    if (rc != NEB_TPM_OK) return rc;

    int all_zero = 1;
    for (int i = 0; i < 32; i++) {
        if (buf[i] != 0) { all_zero = 0; break; }
    }
    if (all_zero)
        return NEB_TPM_KEY_NOT_FOUND;

    memcpy(key_out, buf, 32);
    return NEB_TPM_OK;
}

NEB_TPM_RESULT neb_tpm_store_key(
    NEB_TPM_CONTEXT *ctx, uint32_t key_slot,
    const uint8_t key[32])
{
    if (!ctx || !ctx->ops) return NEB_TPM_NO_BACKEND;
    if (key_slot >= NEB_TPM_MAX_KEY_SLOTS || !key)
        return NEB_TPM_ERROR;

    uint32_t nv_index = NEB_TPM_NV_BASE + key_slot;
    return neb_tpm_nv_write(ctx, nv_index, key, 32);
}

NEB_TPM_RESULT neb_tpm_raw_command(
    NEB_TPM_CONTEXT *ctx,
    const void *cmd, uint32_t cmd_size,
    void *resp, uint32_t *resp_size)
{
    if (!ctx || !ctx->ops || !ctx->ops->raw_command)
        return NEB_TPM_NO_BACKEND;
    return ctx->ops->raw_command(ctx->backend_ctx, cmd, cmd_size, resp, resp_size);
}
