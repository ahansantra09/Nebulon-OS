#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a;
    const unsigned char *q = b;
    while (n--) {
        if (*p != *q) return *p - *q;
        p++;
        q++;
    }
    return 0;
}

static unsigned char _heap[16384];
static size_t _heap_ptr = 0;

void *malloc(size_t n)
{
    size_t aligned = (n + 15) & ~(size_t)15;
    if (_heap_ptr + aligned > sizeof(_heap))
        return (void *)0;
    void *p = &_heap[_heap_ptr];
    _heap_ptr += aligned;
    return p;
}

void free(void *p)
{
    (void)p;
}
