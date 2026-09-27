#ifndef KPOOL_H
#define KPOOL_H

#include <stdint.h>

void kpool_init(uint64_t base, uint64_t size);
void *kpool_alloc(uint32_t size);
void *kpool_zalloc(uint32_t size);
void  kpool_free(void *ptr);

#endif
