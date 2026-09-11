#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_dma_create(NB_DMA_ENGINE **out, uint32_t max_desc,
                        uint32_t max_xfer) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    NB_DMA_ENGINE *e = calloc(1, sizeof(NB_DMA_ENGINE));
    if (!e) return NB_STATUS_INSUFFICIENT_RESOURCES;
    e->descriptors = calloc(max_desc, sizeof(NB_DMA_DESCRIPTOR));
    if (!e->descriptors) { free(e); return NB_STATUS_INSUFFICIENT_RESOURCES; }
    e->descriptor_count = max_desc;
    e->max_transfer_size = max_xfer;
    nb_lock_init(&e->lock);
    *out = e;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_dma_setup_transfer(NB_DMA_ENGINE *e, void *virt,
                                uint64_t phys, uint32_t len) {
    if (!e || !virt || len == 0) return NB_STATUS_INVALID_PARAMETER;
    if (len > e->max_transfer_size) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&e->lock);
    if (e->current_transfer >= e->descriptor_count) {
        nb_lock_release(&e->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }
    NB_DMA_DESCRIPTOR *d = &e->descriptors[e->current_transfer];
    d->virtual_address = virt;
    d->physical_address = phys;
    d->length = len;
    d->status = NB_DMA_STATUS_IDLE;
    e->current_transfer++;
    nb_lock_release(&e->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_dma_start_transfer(NB_DMA_ENGINE *e) {
    if (!e) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&e->lock);
    e->active = 1;
    for (uint32_t i = 0; i < e->current_transfer; i++) {
        e->descriptors[i].status = NB_DMA_STATUS_ACTIVE;
    }
    nb_lock_release(&e->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_dma_abort_transfer(NB_DMA_ENGINE *e) {
    if (!e) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&e->lock);
    for (uint32_t i = 0; i < e->current_transfer; i++) {
        if (e->descriptors[i].status == NB_DMA_STATUS_ACTIVE)
            e->descriptors[i].status = NB_DMA_STATUS_ERROR;
    }
    e->active = 0;
    e->current_transfer = 0;
    nb_lock_release(&e->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_dma_destroy(NB_DMA_ENGINE *e) {
    if (!e) return NB_STATUS_INVALID_PARAMETER;
    free(e->descriptors);
    free(e);
    return NB_STATUS_SUCCESS;
}
