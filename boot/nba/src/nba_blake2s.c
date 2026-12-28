/*
 * Portable BLAKE2s-256 for authenticated NBA frame payloads.
 * RFC 7693 compression; baseline SSE2 fast paths with scalar fallback.
 */
#include "nba_blake2s.h"
#include <string.h>
#if defined(__x86_64__)
static inline void nba_copy_bytes(void *destination, const void *source,
                                  size_t length)
{
    void *dst = destination;
    const void *src = source;
    size_t count = length;
    __asm__ volatile("rep movsb"
                     : "+D"(dst), "+S"(src), "+c"(count)
                     :
                     : "memory");
}
#else
static inline void nba_copy_bytes(void *destination, const void *source,
                                  size_t length)
{
    volatile uint8_t *dst = (volatile uint8_t *)destination;
    const volatile uint8_t *src = (const volatile uint8_t *)source;
    while (length-- != 0)
        *dst++ = *src++;
}
#endif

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
#if defined(__x86_64__)
    /* Explicit unaligned-safe x86 load; do not depend on compiler memcpy. */
    __asm__ volatile("movl (%1), %0" : "=r"(value) : "r"(p));
#else
    value = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
            ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
#endif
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
#include <tmmintrin.h>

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
        nba_copy_bytes(block, data, remaining);
    count += remaining;
    blake2s_compress(h, block, count, 1);

    for (unsigned i = 0; i < 8; ++i)
        store32_le(digest + i * 4U, h[i]);
    memset(block, 0, sizeof(block));
    memset(h, 0, sizeof(h));
}


/*
 * Four-message BLAKE2s for independent NBA frames. SIMD lanes represent
 * four separate hashes, so each compression round performs the same G
 * operation on four frames at once. This avoids the diagonal lane shuffles
 * required by single-message SIMD and reduces per-frame hash latency.
 */
#if defined(__SSE2__)
static int
nba_ssse3_supported(void)
{
    uint32_t eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid"
                         : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(1U), "c"(0U));
    return (ecx & (1U << 9)) != 0;
}
#endif

#if defined(__SSE2__)
__attribute__((target("ssse3,no-avx")))
#endif
int
nba_blake2s_256x4(const uint8_t *const data[4],
                  const size_t lengths[4],
                  uint8_t digests[4][32])
{
    if (data == NULL || lengths == NULL || digests == NULL)
        return -1;
    for (unsigned lane = 0; lane < 4; ++lane) {
        if (data[lane] == NULL && lengths[lane] != 0)
            return -1;
    }

#if defined(__SSE2__)
    /* SSSE3 byte shuffles replace two shift/or rotate sequences per G
     * function. Keep the baseline SSE2/scalar fallback for older CPUs. */
    if (!nba_ssse3_supported()) {
        for (unsigned lane = 0; lane < 4; ++lane)
            nba_blake2s_256(data[lane], lengths[lane], digests[lane]);
        return 0;
    }

    size_t block_counts[4];
    size_t max_blocks = 1;
    __m128i h[8];
    const __m128i rotate16_mask =
        _mm_setr_epi8(2,3,0,1,6,7,4,5,10,11,8,9,14,15,12,13);
    const __m128i rotate8_mask =
        _mm_setr_epi8(1,2,3,0,5,6,7,4,9,10,11,8,13,14,15,12);

    for (unsigned lane = 0; lane < 4; ++lane) {
        block_counts[lane] = lengths[lane] == 0
            ? 1U : 1U + (lengths[lane] - 1U) / 64U;
        if (block_counts[lane] > max_blocks)
            max_blocks = block_counts[lane];
    }

    for (unsigned i = 0; i < 8; ++i) {
        uint32_t initial = blake2s_iv[i];
        if (i == 0)
            initial ^= 0x01010020U;
        h[i] = _mm_set1_epi32((int)initial);
    }

#define B2S_MB_ROTR(x, n) \
    ((n) == 16 ? _mm_shuffle_epi8((x), rotate16_mask) : \
     (n) == 8 ? _mm_shuffle_epi8((x), rotate8_mask) : \
        _mm_or_si128(_mm_srli_epi32((x), (n)), \
                     _mm_slli_epi32((x), 32 - (n))))
#define B2S_MB_G(a,b,c,d,x,y) do { \
    (a) = _mm_add_epi32(_mm_add_epi32((a), (b)), (x)); \
    (d) = B2S_MB_ROTR(_mm_xor_si128((d), (a)), 16); \
    (c) = _mm_add_epi32((c), (d)); \
    (b) = B2S_MB_ROTR(_mm_xor_si128((b), (c)), 12); \
    (a) = _mm_add_epi32(_mm_add_epi32((a), (b)), (y)); \
    (d) = B2S_MB_ROTR(_mm_xor_si128((d), (a)), 8); \
    (c) = _mm_add_epi32((c), (d)); \
    (b) = B2S_MB_ROTR(_mm_xor_si128((b), (c)), 7); \
} while (0)
#define B2S_MB_ROUND(s) do { \
    B2S_MB_G(v[0], v[4], v[ 8], v[12], m[(s)[ 0]], m[(s)[ 1]]); \
    B2S_MB_G(v[1], v[5], v[ 9], v[13], m[(s)[ 2]], m[(s)[ 3]]); \
    B2S_MB_G(v[2], v[6], v[10], v[14], m[(s)[ 4]], m[(s)[ 5]]); \
    B2S_MB_G(v[3], v[7], v[11], v[15], m[(s)[ 6]], m[(s)[ 7]]); \
    B2S_MB_G(v[0], v[5], v[10], v[15], m[(s)[ 8]], m[(s)[ 9]]); \
    B2S_MB_G(v[1], v[6], v[11], v[12], m[(s)[10]], m[(s)[11]]); \
    B2S_MB_G(v[2], v[7], v[ 8], v[13], m[(s)[12]], m[(s)[13]]); \
    B2S_MB_G(v[3], v[4], v[ 9], v[14], m[(s)[14]], m[(s)[15]]); \
} while (0)

    for (size_t block_index = 0; block_index < max_blocks; ++block_index) {
        uint8_t blocks[4][64];
        const uint8_t *message_lanes[4];
        uint32_t active[4], last[4], count_lo[4], count_hi[4];
        __m128i m[16], v[16];
        int needs_staging = 0;
        size_t offset = block_index * 64U;

        /*
         * Full 64-byte blocks are already stable in the authenticated frame
         * cache. Load those bytes directly instead of copying each lane into
         * a 256-byte stack buffer on every compression round. Only the final
         * partial/inactive lanes need zero-padded staging.
         */
        for (unsigned lane = 0; lane < 4; ++lane) {
            active[lane] = 0;
            last[lane] = 0;
            count_lo[lane] = 0;
            count_hi[lane] = 0;
            message_lanes[lane] = NULL;
            if (block_index >= block_counts[lane]) {
                needs_staging = 1;
                continue;
            }

            active[lane] = UINT32_MAX;
            size_t remaining = lengths[lane] > offset
                ? lengths[lane] - offset : 0;
            size_t block_len = remaining > 64U ? 64U : remaining;
            if (block_len == 64U) {
                message_lanes[lane] = data[lane] + offset;
            } else {
                needs_staging = 1;
            }

            uint64_t count = (uint64_t)offset + block_len;
            count_lo[lane] = (uint32_t)count;
            count_hi[lane] = (uint32_t)(count >> 32);
            if (block_index + 1U == block_counts[lane])
                last[lane] = UINT32_MAX;
        }

        if (needs_staging) {
            memset(blocks, 0, sizeof(blocks));
            for (unsigned lane = 0; lane < 4; ++lane) {
                if (message_lanes[lane] == NULL) {
                    size_t remaining = lengths[lane] > offset
                        ? lengths[lane] - offset : 0;
                    size_t block_len = remaining > 64U ? 64U : remaining;
                    if (block_len != 0)
                        nba_copy_bytes(blocks[lane], data[lane] + offset, block_len);
                    message_lanes[lane] = blocks[lane];
                }
            }
        }

        /*
         * Prefetch upcoming frame data while this four-lane block is being
         * compressed. Prefetch is advisory and does not affect verification.
         */
        for (unsigned lane = 0; lane < 4; ++lane) {
            size_t prefetch_offset = offset + 128U;
            if (prefetch_offset < lengths[lane])
                _mm_prefetch((const char *)(data[lane] + prefetch_offset),
                             _MM_HINT_T0);
        }

        /*
         * Transpose four 16-byte chunks at a time. Direct full-block loads
         * avoid per-lane copying while retaining exact zero-padded behavior.
         */
        for (unsigned group = 0; group < 4; ++group) {
            const uint8_t *base = message_lanes[0] + group * 16U;
            __m128i r0 = _mm_loadu_si128((const __m128i *)(const void *)base);
            __m128i r1 = _mm_loadu_si128((const __m128i *)(const void *)(message_lanes[1] + group * 16U));
            __m128i r2 = _mm_loadu_si128((const __m128i *)(const void *)(message_lanes[2] + group * 16U));
            __m128i r3 = _mm_loadu_si128((const __m128i *)(const void *)(message_lanes[3] + group * 16U));

            __m128i lo01 = _mm_unpacklo_epi32(r0, r1);
            __m128i hi01 = _mm_unpackhi_epi32(r0, r1);
            __m128i lo23 = _mm_unpacklo_epi32(r2, r3);
            __m128i hi23 = _mm_unpackhi_epi32(r2, r3);

            m[group * 4U + 0U] = _mm_unpacklo_epi64(lo01, lo23);
            m[group * 4U + 1U] = _mm_unpackhi_epi64(lo01, lo23);
            m[group * 4U + 2U] = _mm_unpacklo_epi64(hi01, hi23);
            m[group * 4U + 3U] = _mm_unpackhi_epi64(hi01, hi23);
        }

        v[0] = h[0]; v[1] = h[1]; v[2] = h[2]; v[3] = h[3];
        v[4] = h[4]; v[5] = h[5]; v[6] = h[6]; v[7] = h[7];
        for (unsigned i = 0; i < 8; ++i)
            v[i + 8] = _mm_set1_epi32((int)blake2s_iv[i]);
        v[12] = _mm_xor_si128(v[12],
            _mm_setr_epi32((int)count_lo[0], (int)count_lo[1],
                           (int)count_lo[2], (int)count_lo[3]));
        v[13] = _mm_xor_si128(v[13],
            _mm_setr_epi32((int)count_hi[0], (int)count_hi[1],
                           (int)count_hi[2], (int)count_hi[3]));
        v[14] = _mm_xor_si128(v[14],
            _mm_setr_epi32((int)last[0], (int)last[1],
                           (int)last[2], (int)last[3]));

        B2S_MB_ROUND(blake2s_sigma[0]);
        B2S_MB_ROUND(blake2s_sigma[1]);
        B2S_MB_ROUND(blake2s_sigma[2]);
        B2S_MB_ROUND(blake2s_sigma[3]);
        B2S_MB_ROUND(blake2s_sigma[4]);
        B2S_MB_ROUND(blake2s_sigma[5]);
        B2S_MB_ROUND(blake2s_sigma[6]);
        B2S_MB_ROUND(blake2s_sigma[7]);
        B2S_MB_ROUND(blake2s_sigma[8]);
        B2S_MB_ROUND(blake2s_sigma[9]);

        __m128i active_mask = _mm_setr_epi32(
            (int)active[0], (int)active[1],
            (int)active[2], (int)active[3]);
        for (unsigned i = 0; i < 8; ++i) {
            __m128i compressed = _mm_xor_si128(
                _mm_xor_si128(h[i], v[i]), v[i + 8]);
            h[i] = _mm_or_si128(
                _mm_and_si128(active_mask, compressed),
                _mm_andnot_si128(active_mask, h[i]));
        }
    }

    uint32_t h_lanes[8][4];
    for (unsigned i = 0; i < 8; ++i)
        _mm_storeu_si128((__m128i *)(void *)h_lanes[i], h[i]);
    for (unsigned lane = 0; lane < 4; ++lane) {
        for (unsigned i = 0; i < 8; ++i)
            store32_le(digests[lane] + i * 4U, h_lanes[i][lane]);
    }

    memset(h_lanes, 0, sizeof(h_lanes));
#undef B2S_MB_ROUND
#undef B2S_MB_G
#undef B2S_MB_ROTR
#else
    for (unsigned lane = 0; lane < 4; ++lane)
        nba_blake2s_256(data[lane], lengths[lane], digests[lane]);
#endif
    return 0;
}
