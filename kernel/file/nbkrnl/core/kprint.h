#ifndef KPRINT_H
#define KPRINT_H

#include <stdint.h>

void kprint_init(void);
void kprint_char(char c);
void kprint_str(const char *s);
void kprint_hex64(uint64_t v);
void kprint_hex32(uint32_t v);
void kprint_uint64(uint64_t v);
void kprint_dec(int64_t v);

#endif
