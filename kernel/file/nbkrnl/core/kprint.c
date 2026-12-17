#include "kprint.h"

/* COM1: 16550-compatible UART used by QEMU's first serial device. */
#define UART_COM1 0x3F8
#define UART_DATA (UART_COM1 + 0)
#define UART_IER  (UART_COM1 + 1)
#define UART_FCR  (UART_COM1 + 2)
#define UART_LCR  (UART_COM1 + 3)
#define UART_MCR  (UART_COM1 + 4)
#define UART_LSR  (UART_COM1 + 5)

static inline void koutb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t kinb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void kprint_init(void)
{
    /* Disable UART interrupts while configuring the port. */
    koutb(UART_IER, 0x00);

    /* Set divisor to 1 (115200 baud), then restore 8N1 framing. */
    koutb(UART_LCR, 0x80);
    koutb(UART_DATA, 0x01);
    koutb(UART_IER, 0x00);
    koutb(UART_LCR, 0x03);

    /* Enable and clear FIFO; assert DTR, RTS and OUT2. */
    koutb(UART_FCR, 0xC7);
    koutb(UART_MCR, 0x0B);
}

void kprint_char(char c)
{
    /* QEMU debugcon gives CI a second capture path independent of COM1. */
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)c), "Nd"(0xE9));
    /* Never let a missing/unready UART freeze kernel initialization. */
    for (uint32_t wait = 0; wait < 1000000; ++wait) {
        if (kinb(UART_LSR) & 0x20) {
            koutb(UART_DATA, (uint8_t)c);
            return;
        }
    }
}

void kprint_str(const char *s)
{
    if (s == 0) return;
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
