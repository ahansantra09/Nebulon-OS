/*
 * Portable BLAKE2s-256 for authenticated NBA frame payloads.
 * RFC 7693 compression; scalar C only, safe for older x86_64 CPUs.
 */
#include "nba_blake2s.h"
#include <string.h>

static const uint32_t blake2s_iv[8] = {
    0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
    0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U
};

static const uint8_t blake2s_sigma[10][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15 },
    {14,10, 4, 8, 9,15,13, 6, 1,12, 0, 2,11, 7, 5, 3 },
    {11, 8,12, 0, 5, 2,15,13,10,14, 3, 6, 7, 1, 9, 4 },
    { 7, 9, 3, 1,13,12,11,14, 2, 6, 5,10, 4, 0,15, 8 },
    { 9, 0, 5, 7, 2, 4,10,15,14, 1,11,12, 6, 8, 3,13 },
    { 2,12, 6,10, 0,11, 8, 3, 4,13, 7, 5,15,14, 1, 9 },
    {12, 5, 1,15,14,13, 4,10, 0, 7, 6, 3, 9, 2, 8,11 },
    {13,11, 7,14,12, 1, 3, 9, 5, 0,15, 4, 8, 6, 2,10 },
    { 6,15,14, 9,11, 3, 0, 8,12, 2,13, 7, 1, 4,10, 5 },
    {10, 2, 8, 4, 7, 6, 1, 5,15,11, 9,14, 3,12,13, 0 }
};

static inline uint32_t
load32_le(const uint8_t *p)
{
    uint32_t value;
    /* x86_64 UEFI is little-endian. memcpy also keeps this portable to
     * big-endian host builds, where the explicit swap below restores LE. */
    memcpy(&value, p, sizeof(value));
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    value = __builtin_bswap32(value);
#endif
    return value;
}

static inline void
store32_le(uint8_t *p, uint32_t x)
{
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
}

#define ROTR32(x, n) (((x) >> (n)) | ((x) << (32U - (n))))

#define B2S_G(a,b,c,d,x,y) do { \
    (a) = (a) + (b) + (x);      \
    (d) = ROTR32((d) ^ (a), 16); \
    (c) = (c) + (d);             \
    (b) = ROTR32((b) ^ (c), 12); \
    (a) = (a) + (b) + (y);      \
    (d) = ROTR32((d) ^ (a), 8);  \
    (c) = (c) + (d);             \
    (b) = ROTR32((b) ^ (c), 7);  \
} while (0)

#if defined(__SSE2__)
#include <emmintrin.h>

/* Four independent BLAKE2s G functions are evaluated in parallel using
 * baseline x86-64 SSE2. No SHA extensions, AVX, or optional CPU features.
 * The diagonal round permutes lanes, then restores the canonical layout. */
#define B2S_VROTR(x, n) _mm_or_si128(_mm_srli_epi32((x), (n)), _mm_slli_epi32((x), 32 - (n)))
#define B2S_VG(a,b,c,d,x,y) do { \
    (a) = _mm_add_epi32(_mm_add_epi32((a), (b)), (x)); \
    (d) = B2S_VROTR(_mm_xor_si128((d), (a)), 16); \
    (c) = _mm_add_epi32((c), (d)); \
    (b) = B2S_VROTR(_mm_xor_si128((b), (c)), 12); \
    (a) = _mm_add_epi32(_mm_add_epi32((a), (b)), (y)); \
    (d) = B2S_VROTR(_mm_xor_si128((d), (a)), 8); \
    (c) = _mm_add_epi32((c), (d)); \
    (b) = B2S_VROTR(_mm_xor_si128((b), (c)), 7); \
} while (0)

#define B2S_SSE_ROUND(s) do { \
    __m128i x = _mm_setr_epi32((int)m[(s)[0]], (int)m[(s)[2]], (int)m[(s)[4]], (int)m[(s)[6]]); \
    __m128i y = _mm_setr_epi32((int)m[(s)[1]], (int)m[(s)[3]], (int)m[(s)[5]], (int)m[(s)[7]]); \
    B2S_VG(a,b,c,d,x,y); \
    b = _mm_shuffle_epi32(b, _MM_SHUFFLE(0,3,2,1)); \
    c = _mm_shuffle_epi32(c, _MM_SHUFFLE(1,0,3,2)); \
    d = _mm_shuffle_epi32(d, _MM_SHUFFLE(2,1,0,3)); \
    x = _mm_setr_epi32((int)m[(s)[8]], (int)m[(s)[10]], (int)m[(s)[12]], (int)m[(s)[14]]); \
    y = _mm_setr_epi32((int)m[(s)[9]], (int)m[(s)[11]], (int)m[(s)[13]], (int)m[(s)[15]]); \
    B2S_VG(a,b,c,d,x,y); \
    b = _mm_shuffle_epi32(b, _MM_SHUFFLE(2,1,0,3)); \
    c = _mm_shuffle_epi32(c, _MM_SHUFFLE(1,0,3,2)); \
    d = _mm_shuffle_epi32(d, _MM_SHUFFLE(0,3,2,1)); \
} while (0)
#endif

static void
blake2s_compress(uint32_t h[8], const uint8_t *block,
                 uint64_t count, int last)
{
    uint32_t m[16], v[16];
    for (unsigned i = 0; i < 16; ++i)
        m[i] = load32_le(block + i * 4U);
    for (unsigned i = 0; i < 8; ++i) {
        v[i] = h[i];
        v[i + 8] = blake2s_iv[i];
    }
    v[12] ^= (uint32_t)count;
    v[13] ^= (uint32_t)(count >> 32);
    if (last)
        v[14] = ~v[14];

#if defined(__SSE2__)
    __m128i a = _mm_loadu_si128((const __m128i *)(const void *)(v + 0));
    __m128i b = _mm_loadu_si128((const __m128i *)(const void *)(v + 4));
    __m128i c = _mm_loadu_si128((const __m128i *)(const void *)(v + 8));
    __m128i d = _mm_loadu_si128((const __m128i *)(const void *)(v + 12));
    B2S_SSE_ROUND(blake2s_sigma[0]);
    B2S_SSE_ROUND(blake2s_sigma[1]);
    B2S_SSE_ROUND(blake2s_sigma[2]);
    B2S_SSE_ROUND(blake2s_sigma[3]);
    B2S_SSE_ROUND(blake2s_sigma[4]);
    B2S_SSE_ROUND(blake2s_sigma[5]);
    B2S_SSE_ROUND(blake2s_sigma[6]);
    B2S_SSE_ROUND(blake2s_sigma[7]);
    B2S_SSE_ROUND(blake2s_sigma[8]);
    B2S_SSE_ROUND(blake2s_sigma[9]);
    _mm_storeu_si128((__m128i *)(void *)(v + 0), a);
    _mm_storeu_si128((__m128i *)(void *)(v + 4), b);
    _mm_storeu_si128((__m128i *)(void *)(v + 8), c);
    _mm_storeu_si128((__m128i *)(void *)(v + 12), d);
#else
#define B2S_ROUND(s) do { \
    B2S_G(v[0], v[4], v[ 8], v[12], m[(s)[ 0]], m[(s)[ 1]]); \
    B2S_G(v[1], v[5], v[ 9], v[13], m[(s)[ 2]], m[(s)[ 3]]); \
    B2S_G(v[2], v[6], v[10], v[14], m[(s)[ 4]], m[(s)[ 5]]); \
    B2S_G(v[3], v[7], v[11], v[15], m[(s)[ 6]], m[(s)[ 7]]); \
    B2S_G(v[0], v[5], v[10], v[15], m[(s)[ 8]], m[(s)[ 9]]); \
    B2S_G(v[1], v[6], v[11], v[12], m[(s)[10]], m[(s)[11]]); \
    B2S_G(v[2], v[7], v[ 8], v[13], m[(s)[12]], m[(s)[13]]); \
    B2S_G(v[3], v[4], v[ 9], v[14], m[(s)[14]], m[(s)[15]]); \
} while (0)
    B2S_ROUND(blake2s_sigma[0]);
    B2S_ROUND(blake2s_sigma[1]);
    B2S_ROUND(blake2s_sigma[2]);
    B2S_ROUND(blake2s_sigma[3]);
    B2S_ROUND(blake2s_sigma[4]);
    B2S_ROUND(blake2s_sigma[5]);
    B2S_ROUND(blake2s_sigma[6]);
    B2S_ROUND(blake2s_sigma[7]);
    B2S_ROUND(blake2s_sigma[8]);
    B2S_ROUND(blake2s_sigma[9]);
#undef B2S_ROUND
#endif
#undef B2S_VROTR
#undef B2S_VG
#undef B2S_SSE_ROUND
#undef B2S_G
#undef ROTR32
    for (unsigned i = 0; i < 8; ++i)
        h[i] ^= v[i] ^ v[i + 8];
}

void
nba_blake2s_256(const uint8_t *data, size_t length, uint8_t digest[32])
{
    uint32_t h[8];
    uint8_t block[64];
    uint64_t count = 0;
    size_t remaining = length;

    if (digest == NULL)
        return;
    for (unsigned i = 0; i < 8; ++i)
        h[i] = blake2s_iv[i];
    h[0] ^= 0x01010020U; /* digest length 32, fanout 1, depth 1 */

    /* Compress full input blocks in place. The previous copy through a
     * 64-byte stack buffer caused an avoidable read+write+read pass over
     * every frame payload. BLAKE2s permits unaligned input bytes. */
    while (remaining > 64U) {
        count += 64U;
        blake2s_compress(h, data, count, 0);
        data += 64U;
        remaining -= 64U;
    }

    memset(block, 0, sizeof(block));
    if (remaining != 0)
        memcpy(block, data, remaining);
    count += remaining;
    blake2s_compress(h, block, count, 1);

    for (unsigned i = 0; i < 8; ++i)
        store32_le(digest + i * 4U, h[i]);
    memset(block, 0, sizeof(block));
    memset(h, 0, sizeof(h));
}
