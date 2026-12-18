#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_queue_create(NB_REQUEST_QUEUE **out, uint32_t cap,
                          int serial, NB_DISPATCH_ROUTINE cb,
                          NB_DEVICE_OBJECT *dev) {
    if (!out || cap == 0) return NB_STATUS_INVALID_PARAMETER;
    NB_REQUEST_QUEUE *q = calloc(1, sizeof(NB_REQUEST_QUEUE));
    if (!q) return NB_STATUS_INSUFFICIENT_RESOURCES;
    q->requests = calloc(cap, sizeof(NB_REQUEST*));
    if (!q->requests) { free(q); return NB_STATUS_INSUFFICIENT_RESOURCES; }
    q->capacity = cap;
    q->serializable = serial;
    q->callback = cb;
    q->device = dev;
    nb_lock_init(&q->lock);
    *out = q;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_queue_destroy(NB_REQUEST_QUEUE *q) {
    if (!q) return NB_STATUS_INVALID_PARAMETER;
    nb_queue_cancel_all(q);
    free(q->requests);
    free(q);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_queue_insert(NB_REQUEST_QUEUE *q, NB_REQUEST *req) {
    if (!q || !req) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&q->lock);
    if (q->count >= q->capacity) {
        nb_lock_release(&q->lock);
        return NB_STATUS_INSUFFICIENT_RESOURCES;
    }
    q->requests[q->tail] = req;
    q->tail = (q->tail + 1) % q->capacity;
    q->count++;
    nb_lock_release(&q->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_queue_remove(NB_REQUEST_QUEUE *q, NB_REQUEST **out) {
    if (!q || !out) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&q->lock);
    if (q->count == 0) {
        nb_lock_release(&q->lock);
        return NB_STATUS_NOT_FOUND;
    }
    *out = q->requests[q->head];
    q->requests[q->head] = NULL;
    q->head = (q->head + 1) % q->capacity;
    q->count--;
    nb_lock_release(&q->lock);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_queue_cancel_all(NB_REQUEST_QUEUE *q) {
    if (!q) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&q->lock);
    for (uint32_t i = 0; i < q->count; i++) {
        uint32_t idx = (q->head + i) % q->capacity;
        if (q->requests[idx]) {
            nb_request_cancel(q->requests[idx]);
            q->requests[idx] = NULL;
        }
    }
    q->head = 0;
    q->tail = 0;
    q->count = 0;
    nb_lock_release(&q->lock);
    return NB_STATUS_SUCCESS;
}

uint32_t nb_queue_count(NB_REQUEST_QUEUE *q) {
    if (!q) return 0;
    nb_lock_acquire(&q->lock);
    uint32_t c = q->count;
    nb_lock_release(&q->lock);
    return c;
}
