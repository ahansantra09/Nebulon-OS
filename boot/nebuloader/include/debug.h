/*
 * debug.h - Debug output macros for Nebulon boot system
 *
 * All serial output is compiled out in release builds.
 * Define NEBULON_DEBUG=1 to enable serial debug output.
 */

#ifndef NEBULON_DEBUG_H
#define NEBULON_DEBUG_H

#include <stdint.h>

#ifdef NEBULON_DEBUG
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
void serial_puthex64(uint64_t value);
#endif

#ifdef NEBULON_DEBUG

    #define DBG_INIT()       serial_init()
    #define DBG_PUTS(s)      serial_puts(s)
    #define DBG_PUTC(c)      serial_putc(c)
    #define DBG_PHEX64(v)    serial_puthex64(v)

#else

    #define DBG_INIT()       ((void)0)
    #define DBG_PUTS(s)      ((void)0)
    #define DBG_PUTC(c)      ((void)0)
    #define DBG_PHEX64(v)    ((void)0)

#endif /* NEBULON_DEBUG */

#endif /* NEBULON_DEBUG_H */
