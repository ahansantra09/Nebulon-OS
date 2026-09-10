#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <string.h>

void nb_lock_init(NB_LOCK *lock) {
    if (lock) { lock->state = 0; lock->owner = 0; lock->recursion = 0; }
}

void nb_lock_acquire(NB_LOCK *lock) {
    if (!lock) return;
    while (__sync_lock_test_and_set(&lock->state, 1)) {
        __asm__ __volatile__("pause");
    }
    lock->owner = 1;
}

void nb_lock_release(NB_LOCK *lock) {
    if (!lock) return;
    lock->owner = 0;
    __sync_lock_release(&lock->state);
}

int nb_lock_try_acquire(NB_LOCK *lock) {
    if (!lock) return 0;
    return __sync_lock_test_and_set(&lock->state, 1) == 0;
}

void nb_ring_buffer_init(NB_RING_BUFFER *rb, uint8_t *data, uint32_t cap) {
    if (!rb) return;
    rb->buffer = data;
    rb->capacity = cap;
    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
}

int nb_ring_buffer_write(NB_RING_BUFFER *rb, const uint8_t *data, uint32_t len) {
    if (!rb || !data) return 0;
    if (len > rb->capacity - rb->count) return 0;
    for (uint32_t i = 0; i < len; i++) {
        rb->buffer[rb->tail] = data[i];
        rb->tail = (rb->tail + 1) % rb->capacity;
    }
    rb->count += len;
    return 1;
}

int nb_ring_buffer_read(NB_RING_BUFFER *rb, uint8_t *data, uint32_t len) {
    if (!rb || !data) return 0;
    if (len > rb->count) return 0;
    for (uint32_t i = 0; i < len; i++) {
        data[i] = rb->buffer[rb->head];
        rb->head = (rb->head + 1) % rb->capacity;
    }
    rb->count -= len;
    return 1;
}

uint32_t nb_ring_buffer_count(NB_RING_BUFFER *rb) {
    return rb ? rb->count : 0;
}

int nb_ring_buffer_is_full(NB_RING_BUFFER *rb) {
    return rb ? rb->count >= rb->capacity : 1;
}

int nb_ring_buffer_is_empty(NB_RING_BUFFER *rb) {
    return rb ? rb->count == 0 : 1;
}

uint32_t nb_crc32(const void *data, uint32_t size) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < size; i++) {
        crc ^= p[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320;
            else
                crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFF;
}

int nb_strncmp(const char *a, const char *b, uint32_t max) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    for (uint32_t i = 0; i < max; i++) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        if (a[i] == '\0') return 0;
    }
    return 0;
}

uint32_t nb_strlen(const char *s) {
    if (!s) return 0;
    uint32_t len = 0;
    while (s[len]) len++;
    return len;
}

void nb_strncpy(char *dst, const char *src, uint32_t max) {
    if (!dst || !src || max == 0) return;
    uint32_t i;
    for (i = 0; i < max - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}
