#include "kprint.h"

void kprint_init(void) { }

static inline void koutb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t kinb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

void kprint_char(char c)
{
    while ((kinb(0x3FD) & 0x20) == 0) {}
    koutb(0x3F8, (uint8_t)c);
}

void kprint_str(const char *s)
{
    while (*s) kprint_char(*s++);
}

void kprint_hex64(uint64_t v)
{
    const char h[] = "0123456789ABCDEF";
    int i;
    kprint_str("0x");
    for (i = 60; i >= 0; i -= 4)
        kprint_char(h[(v >> i) & 0xF]);
}

void kprint_hex32(uint32_t v)
{
    const char h[] = "0123456789ABCDEF";
    int i;
    kprint_str("0x");
    for (i = 28; i >= 0; i -= 4)
        kprint_char(h[(v >> i) & 0xF]);
}

void kprint_uint64(uint64_t v)
{
    char buf[21];
    int i = 20;
    buf[i] = 0;
    if (v == 0) { kprint_char('0'); return; }
    while (v > 0) { buf[--i] = '0' + (v % 10); v /= 10; }
    kprint_str(&buf[i]);
}

void kprint_dec(int64_t v)
{
    if (v < 0) { kprint_char('-'); v = -v; }
    kprint_uint64((uint64_t)v);
}
