#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_interrupt_create(NB_INTERRUPT **out, uint32_t vector,
                              NB_ISR_ROUTINE isr, NB_DPC_ROUTINE dpc,
                              void *ctx) {
    if (!out || !isr) return NB_STATUS_INVALID_PARAMETER;
    NB_INTERRUPT *intr = calloc(1, sizeof(NB_INTERRUPT));
    if (!intr) return NB_STATUS_INSUFFICIENT_RESOURCES;
    intr->vector = vector;
    intr->isr = isr;
    intr->dpc = dpc;
    intr->context = ctx;
    nb_lock_init(&intr->spin_lock);
    *out = intr;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_interrupt_connect(NB_INTERRUPT *intr, NB_KERNEL_IFACE *kernel) {
    if (!intr || !kernel) return NB_STATUS_INVALID_PARAMETER;
    if (kernel->connect_interrupt) {
        intr->kernel_handle = kernel->connect_interrupt(
            intr->vector, intr->isr, intr->dpc, intr->context);
    }
    intr->connected = 1;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_interrupt_disconnect(NB_INTERRUPT *intr, NB_KERNEL_IFACE *kernel) {
    if (!intr || !kernel) return NB_STATUS_INVALID_PARAMETER;
    if (intr->connected && kernel->disconnect_interrupt) {
        kernel->disconnect_interrupt(intr->kernel_handle);
    }
    intr->connected = 0;
    intr->kernel_handle = NULL;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_interrupt_destroy(NB_INTERRUPT *intr) {
    if (!intr) return NB_STATUS_INVALID_PARAMETER;
    if (intr->connected) {
        free(intr->kernel_handle);
        intr->connected = 0;
    }
    free(intr);
    return NB_STATUS_SUCCESS;
}
