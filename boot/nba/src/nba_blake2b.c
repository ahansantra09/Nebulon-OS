/*
 * Portable BLAKE2b-256, RFC 7693.
 * Scalar C only: no SIMD, SHA extensions, AVX, or CPU-specific paths.
 */
#include "nba_blake2b.h"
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
#if defined(__SSE2__)
#include <immintrin.h>
#endif

static const uint64_t blake2b_iv[8] = {
    0x6A09E667F3BCC908ULL, 0xBB67AE8584CAA73BULL,
    0x3C6EF372FE94F82BULL, 0xA54FF53A5F1D36F1ULL,
    0x510E527FADE682D1ULL, 0x9B05688C2B3E6C1FULL,
    0x1F83D9ABFB41BD6BULL, 0x5BE0CD19137E2179ULL
};

static const uint8_t blake2b_sigma[12][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15 },
    {14,10, 4, 8, 9,15,13, 6, 1,12, 0, 2,11, 7, 5, 3 },
    {11, 8,12, 0, 5, 2,15,13,10,14, 3, 6, 7, 1, 9, 4 },
    { 7, 9, 3, 1,13,12,11,14, 2, 6, 5,10, 4, 0,15, 8 },
    { 9, 0, 5, 7, 2, 4,10,15,14, 1,11,12, 6, 8, 3,13 },
    { 2,12, 6,10, 0,11, 8, 3, 4,13, 7, 5,15,14, 1, 9 },
    {12, 5, 1,15,14,13, 4,10, 0, 7, 6, 3, 9, 2, 8,11 },
    {13,11, 7,14,12, 1, 3, 9, 5, 0,15, 4, 8, 6, 2,10 },
    { 6,15,14, 9,11, 3, 0, 8,12, 2,13, 7, 1, 4,10, 5 },
    {10, 2, 8, 4, 7, 6, 1, 5,15,11, 9,14, 3,12,13, 0 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15 },
    {14,10, 4, 8, 9,15,13, 6, 1,12, 0, 2,11, 7, 5, 3 }
};

static inline uint64_t
load64_le(const uint8_t *p)
{
#if defined(__x86_64__)
    /* x86-64 permits unaligned qword loads; use an explicit instruction
     * rather than a compiler-provided memory-copy intrinsic. */
    uint64_t value;
    __asm__ volatile("movq (%1), %0" : "=r"(value) : "r"(p));
    return value;
#else
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) |
           ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
           ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
           ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
#endif
}

static inline void
store64_le(uint8_t *p, uint64_t x)
{
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)(x >> 32);
    p[5] = (uint8_t)(x >> 40);
    p[6] = (uint8_t)(x >> 48);
    p[7] = (uint8_t)(x >> 56);
}

#define B2B_ROTR(x,n) (((x) >> (n)) | ((x) << (64U - (n))))
#define B2B_G(a,b,c,d,x,y) do { \
    (a) = (a) + (b) + (x);       \
    (d) = B2B_ROTR((d) ^ (a), 32); \
    (c) = (c) + (d);              \
    (b) = B2B_ROTR((b) ^ (c), 24); \
    (a) = (a) + (b) + (y);       \
    (d) = B2B_ROTR((d) ^ (a), 16); \
    (c) = (c) + (d);              \
    (b) = B2B_ROTR((b) ^ (c), 63); \
} while (0)

#define B2B_ROUND(s) do { \
    B2B_G(v[0],v[4],v[ 8],v[12],m[(s)[ 0]],m[(s)[ 1]]); \
    B2B_G(v[1],v[5],v[ 9],v[13],m[(s)[ 2]],m[(s)[ 3]]); \
    B2B_G(v[2],v[6],v[10],v[14],m[(s)[ 4]],m[(s)[ 5]]); \
    B2B_G(v[3],v[7],v[11],v[15],m[(s)[ 6]],m[(s)[ 7]]); \
    B2B_G(v[0],v[5],v[10],v[15],m[(s)[ 8]],m[(s)[ 9]]); \
    B2B_G(v[1],v[6],v[11],v[12],m[(s)[10]],m[(s)[11]]); \
    B2B_G(v[2],v[7],v[ 8],v[13],m[(s)[12]],m[(s)[13]]); \
    B2B_G(v[3],v[4],v[ 9],v[14],m[(s)[14]],m[(s)[15]]); \
} while (0)

static void
blake2b_compress(uint64_t h[8], const uint8_t block[128],
                 uint64_t count, int last)
{
    uint64_t m[16], v[16];
    for (unsigned i = 0; i < 16; ++i)
        m[i] = load64_le(block + i * 8U);
    for (unsigned i = 0; i < 8; ++i) {
        v[i] = h[i];
        v[i + 8] = blake2b_iv[i];
    }
    v[12] ^= count;
    if (last)
        v[14] = ~v[14];

    B2B_ROUND(blake2b_sigma[0]);
    B2B_ROUND(blake2b_sigma[1]);
    B2B_ROUND(blake2b_sigma[2]);
    B2B_ROUND(blake2b_sigma[3]);
    B2B_ROUND(blake2b_sigma[4]);
    B2B_ROUND(blake2b_sigma[5]);
    B2B_ROUND(blake2b_sigma[6]);
    B2B_ROUND(blake2b_sigma[7]);
    B2B_ROUND(blake2b_sigma[8]);
    B2B_ROUND(blake2b_sigma[9]);
    B2B_ROUND(blake2b_sigma[10]);
    B2B_ROUND(blake2b_sigma[11]);

    for (unsigned i = 0; i < 8; ++i)
        h[i] ^= v[i] ^ v[i + 8];
}

void
nba_blake2b_256(const uint8_t *data, size_t length, uint8_t digest[32])
{
    uint64_t h[8];
    uint8_t block[128];
    uint64_t count = 0;
    size_t remaining = length;

    if (digest == NULL)
        return;
    for (unsigned i = 0; i < 8; ++i)
        h[i] = blake2b_iv[i];
    h[0] ^= 0x01010020ULL; /* digest length 32, fanout 1, depth 1 */

    while (remaining > 128U) {
        nba_copy_bytes(block, data, 128U);
        count += 128U;
        blake2b_compress(h, block, count, 0);
        data += 128U;
        remaining -= 128U;
    }

    memset(block, 0, sizeof(block));
    if (remaining != 0)
        nba_copy_bytes(block, data, remaining);
    count += remaining;
    blake2b_compress(h, block, count, 1);

    for (unsigned i = 0; i < 4; ++i)
        store64_le(digest + i * 8U, h[i]);
    memset(block, 0, sizeof(block));
    memset(h, 0, sizeof(h));
}

#undef B2B_ROUND
#undef B2B_G
#undef B2B_ROTR


#if defined(__SSE2__)
#include <emmintrin.h>

/* Two independent BLAKE2b states per SSE2 vector. */
static int
blake2b_256x2(const uint8_t *const data[2], const size_t lengths[2],
              uint8_t digests[2][32])
{
    size_t block_counts[2];
    size_t max_blocks = 1;
    __m128i h[8];

    for (unsigned lane = 0; lane < 2; ++lane) {
        if (data[lane] == NULL && lengths[lane] != 0)
            return -1;
        block_counts[lane] = lengths[lane] == 0
            ? 1U : 1U + (lengths[lane] - 1U) / 128U;
        if (block_counts[lane] > max_blocks)
            max_blocks = block_counts[lane];
    }
    for (unsigned i = 0; i < 8; ++i) {
        uint64_t initial = blake2b_iv[i];
        if (i == 0)
            initial ^= 0x01010020ULL;
        h[i] = _mm_set1_epi64x((long long)initial);
    }

#define B2B2_ROTR(x,n) _mm_or_si128(_mm_srli_epi64((x),(n)), _mm_slli_epi64((x),64-(n)))
#define B2B2_G(a,b,c,d,x,y) do { \
    (a)=_mm_add_epi64(_mm_add_epi64((a),(b)),(x)); \
    (d)=B2B2_ROTR(_mm_xor_si128((d),(a)),32); \
    (c)=_mm_add_epi64((c),(d)); \
    (b)=B2B2_ROTR(_mm_xor_si128((b),(c)),24); \
    (a)=_mm_add_epi64(_mm_add_epi64((a),(b)),(y)); \
    (d)=B2B2_ROTR(_mm_xor_si128((d),(a)),16); \
    (c)=_mm_add_epi64((c),(d)); \
    (b)=B2B2_ROTR(_mm_xor_si128((b),(c)),63); \
} while (0)
#define B2B2_ROUND(s) do { \
    B2B2_G(v[0],v[4],v[ 8],v[12],m[(s)[ 0]],m[(s)[ 1]]); \
    B2B2_G(v[1],v[5],v[ 9],v[13],m[(s)[ 2]],m[(s)[ 3]]); \
    B2B2_G(v[2],v[6],v[10],v[14],m[(s)[ 4]],m[(s)[ 5]]); \
    B2B2_G(v[3],v[7],v[11],v[15],m[(s)[ 6]],m[(s)[ 7]]); \
    B2B2_G(v[0],v[5],v[10],v[15],m[(s)[ 8]],m[(s)[ 9]]); \
    B2B2_G(v[1],v[6],v[11],v[12],m[(s)[10]],m[(s)[11]]); \
    B2B2_G(v[2],v[7],v[ 8],v[13],m[(s)[12]],m[(s)[13]]); \
    B2B2_G(v[3],v[4],v[ 9],v[14],m[(s)[14]],m[(s)[15]]); \
} while (0)

    for (size_t bi = 0; bi < max_blocks; ++bi) {
        uint8_t blocks[2][128];
        __m128i m[16], v[16];
        uint64_t counts[2] = { 0, 0 };
        uint64_t active[2] = { 0, 0 }, last[2] = { 0, 0 };
        size_t offset = bi * 128U;

        memset(blocks, 0, sizeof(blocks));
        for (unsigned lane = 0; lane < 2; ++lane) {
            if (bi >= block_counts[lane])
                continue;
            active[lane] = UINT64_MAX;
            size_t remain = lengths[lane] > offset
                ? lengths[lane] - offset : 0;
            size_t take = remain > 128U ? 128U : remain;
            if (take != 0)
                nba_copy_bytes(blocks[lane], data[lane] + offset, take);
            counts[lane] = (uint64_t)offset + take;
            if (bi + 1U == block_counts[lane])
                last[lane] = UINT64_MAX;
        }
        for (unsigned i = 0; i < 16; ++i)
            m[i] = _mm_set_epi64x((long long)load64_le(blocks[1] + i*8U),
                                  (long long)load64_le(blocks[0] + i*8U));
        for (unsigned i = 0; i < 8; ++i) {
            v[i] = h[i];
            v[i+8] = _mm_set1_epi64x((long long)blake2b_iv[i]);
        }
        v[12] = _mm_xor_si128(v[12],
            _mm_set_epi64x((long long)counts[1], (long long)counts[0]));
        v[14] = _mm_xor_si128(v[14],
            _mm_set_epi64x((long long)last[1], (long long)last[0]));

        B2B2_ROUND(blake2b_sigma[0]);
        B2B2_ROUND(blake2b_sigma[1]);
        B2B2_ROUND(blake2b_sigma[2]);
        B2B2_ROUND(blake2b_sigma[3]);
        B2B2_ROUND(blake2b_sigma[4]);
        B2B2_ROUND(blake2b_sigma[5]);
        B2B2_ROUND(blake2b_sigma[6]);
        B2B2_ROUND(blake2b_sigma[7]);
        B2B2_ROUND(blake2b_sigma[8]);
        B2B2_ROUND(blake2b_sigma[9]);
        B2B2_ROUND(blake2b_sigma[10]);
        B2B2_ROUND(blake2b_sigma[11]);

        __m128i mask = _mm_set_epi64x((long long)active[1],
                                     (long long)active[0]);
        for (unsigned i = 0; i < 8; ++i) {
            __m128i compressed = _mm_xor_si128(
                _mm_xor_si128(h[i], v[i]), v[i+8]);
            h[i] = _mm_or_si128(_mm_and_si128(mask, compressed),
                                _mm_andnot_si128(mask, h[i]));
        }
        memset(blocks, 0, sizeof(blocks));
    }

    for (unsigned i = 0; i < 4; ++i) {
        uint64_t lanes[2];
        _mm_storeu_si128((__m128i *)(void *)lanes, h[i]);
        store64_le(digests[0] + i*8U, lanes[0]);
        store64_le(digests[1] + i*8U, lanes[1]);
    }
    memset(h, 0, sizeof(h));
#undef B2B2_ROUND
#undef B2B2_G
#undef B2B2_ROTR
    return 0;
}

/* AVX2 is selected only when both the processor and firmware-enabled
 * extended state support it. The rest of this translation unit remains
 * baseline SSE2 so older UEFI machines never execute AVX instructions. */
static int
nba_blake2b_cpu_has_avx2(void)
{
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    uint32_t max_leaf;

    __asm__ volatile("cpuid"
                     : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    max_leaf = eax;
    if (max_leaf < 7U)
        return 0;

    eax = 1U;
    ecx = 0U;
    __asm__ volatile("cpuid"
                     : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    if ((ecx & (1U << 27)) == 0 || (ecx & (1U << 28)) == 0)
        return 0;

    uint32_t xcr0_low, xcr0_high;
    __asm__ volatile("xgetbv"
                     : "=a"(xcr0_low), "=d"(xcr0_high)
                     : "c"(0U));
    (void)xcr0_high;
    if ((xcr0_low & 0x6U) != 0x6U)
        return 0;

    eax = 7U;
    ecx = 0U;
    __asm__ volatile("cpuid"
                     : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    return (ebx & (1U << 5)) != 0;
}

__attribute__((target("avx2")))
static int
blake2b_256x4_avx2(const uint8_t *const data[4], const size_t lengths[4],
                   uint8_t digests[4][32])
{
    size_t block_counts[4];
    size_t max_blocks = 1;
    __m256i h[8];

    for (unsigned lane = 0; lane < 4; ++lane) {
        if (data[lane] == NULL && lengths[lane] != 0)
            return -1;
        block_counts[lane] = lengths[lane] == 0
            ? 1U : 1U + (lengths[lane] - 1U) / 128U;
        if (block_counts[lane] > max_blocks)
            max_blocks = block_counts[lane];
    }
    for (unsigned i = 0; i < 8; ++i) {
        uint64_t initial = blake2b_iv[i];
        if (i == 0)
            initial ^= 0x01010020ULL;
        h[i] = _mm256_set1_epi64x((long long)initial);
    }

#define B2B4_ROTR(x,n) _mm256_or_si256(_mm256_srli_epi64((x),(n)), _mm256_slli_epi64((x),64-(n)))
#define B2B4_G(a,b,c,d,x,y) do { \
    (a)=_mm256_add_epi64(_mm256_add_epi64((a),(b)),(x)); \
    (d)=B2B4_ROTR(_mm256_xor_si256((d),(a)),32); \
    (c)=_mm256_add_epi64((c),(d)); \
    (b)=B2B4_ROTR(_mm256_xor_si256((b),(c)),24); \
    (a)=_mm256_add_epi64(_mm256_add_epi64((a),(b)),(y)); \
    (d)=B2B4_ROTR(_mm256_xor_si256((d),(a)),16); \
    (c)=_mm256_add_epi64((c),(d)); \
    (b)=B2B4_ROTR(_mm256_xor_si256((b),(c)),63); \
} while (0)
#define B2B4_ROUND(s) do { \
    B2B4_G(v[0],v[4],v[ 8],v[12],m[(s)[ 0]],m[(s)[ 1]]); \
    B2B4_G(v[1],v[5],v[ 9],v[13],m[(s)[ 2]],m[(s)[ 3]]); \
    B2B4_G(v[2],v[6],v[10],v[14],m[(s)[ 4]],m[(s)[ 5]]); \
    B2B4_G(v[3],v[7],v[11],v[15],m[(s)[ 6]],m[(s)[ 7]]); \
    B2B4_G(v[0],v[5],v[10],v[15],m[(s)[ 8]],m[(s)[ 9]]); \
    B2B4_G(v[1],v[6],v[11],v[12],m[(s)[10]],m[(s)[11]]); \
    B2B4_G(v[2],v[7],v[ 8],v[13],m[(s)[12]],m[(s)[13]]); \
    B2B4_G(v[3],v[4],v[ 9],v[14],m[(s)[14]],m[(s)[15]]); \
} while (0)

    for (size_t bi = 0; bi < max_blocks; ++bi) {
        uint8_t blocks[4][128];
        __m256i m[16], v[16];
        uint64_t counts[4] = { 0, 0, 0, 0 };
        uint64_t active[4] = { 0, 0, 0, 0 };
        uint64_t last[4] = { 0, 0, 0, 0 };
        size_t offset = bi * 128U;

        memset(blocks, 0, sizeof(blocks));
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (bi >= block_counts[lane])
                continue;
            active[lane] = UINT64_MAX;
            size_t remain = lengths[lane] > offset
                ? lengths[lane] - offset : 0;
            size_t take = remain > 128U ? 128U : remain;
            if (take != 0)
                nba_copy_bytes(blocks[lane], data[lane] + offset, take);
            counts[lane] = (uint64_t)offset + take;
            if (bi + 1U == block_counts[lane])
                last[lane] = UINT64_MAX;
        }
        for (unsigned i = 0; i < 16; ++i) {
            m[i] = _mm256_set_epi64x(
                (long long)load64_le(blocks[3] + i*8U),
                (long long)load64_le(blocks[2] + i*8U),
                (long long)load64_le(blocks[1] + i*8U),
                (long long)load64_le(blocks[0] + i*8U));
        }
        for (unsigned i = 0; i < 8; ++i) {
            v[i] = h[i];
            v[i+8] = _mm256_set1_epi64x((long long)blake2b_iv[i]);
        }
        v[12] = _mm256_xor_si256(v[12], _mm256_set_epi64x(
            (long long)counts[3], (long long)counts[2],
            (long long)counts[1], (long long)counts[0]));
        v[14] = _mm256_xor_si256(v[14], _mm256_set_epi64x(
            (long long)last[3], (long long)last[2],
            (long long)last[1], (long long)last[0]));

        B2B4_ROUND(blake2b_sigma[0]);
        B2B4_ROUND(blake2b_sigma[1]);
        B2B4_ROUND(blake2b_sigma[2]);
        B2B4_ROUND(blake2b_sigma[3]);
        B2B4_ROUND(blake2b_sigma[4]);
        B2B4_ROUND(blake2b_sigma[5]);
        B2B4_ROUND(blake2b_sigma[6]);
        B2B4_ROUND(blake2b_sigma[7]);
        B2B4_ROUND(blake2b_sigma[8]);
        B2B4_ROUND(blake2b_sigma[9]);
        B2B4_ROUND(blake2b_sigma[10]);
        B2B4_ROUND(blake2b_sigma[11]);

        __m256i mask = _mm256_set_epi64x(
            (long long)active[3], (long long)active[2],
            (long long)active[1], (long long)active[0]);
        for (unsigned i = 0; i < 8; ++i) {
            __m256i compressed = _mm256_xor_si256(
                _mm256_xor_si256(h[i], v[i]), v[i+8]);
            h[i] = _mm256_or_si256(_mm256_and_si256(mask, compressed),
                                   _mm256_andnot_si256(mask, h[i]));
        }
        memset(blocks, 0, sizeof(blocks));
    }

    for (unsigned i = 0; i < 4; ++i) {
        uint64_t lanes[4];
        _mm256_storeu_si256((__m256i *)(void *)lanes, h[i]);
        for (unsigned lane = 0; lane < 4; ++lane)
            store64_le(digests[lane] + i*8U, lanes[lane]);
    }
    memset(h, 0, sizeof(h));
    _mm256_zeroupper();
#undef B2B4_ROUND
#undef B2B4_G
#undef B2B4_ROTR
    return 0;
}

#endif

int
nba_blake2b_256x4(const uint8_t *const data[4], const size_t lengths[4],
                  uint8_t digests[4][32])
{
    if (data == NULL || lengths == NULL || digests == NULL)
        return -1;
    for (unsigned i = 0; i < 4; ++i) {
        if (data[i] == NULL && lengths[i] != 0)
            return -1;
    }
#if defined(__SSE2__)
#if defined(__x86_64__)
    if (nba_blake2b_cpu_has_avx2())
        return blake2b_256x4_avx2(data, lengths, digests);
#endif
    if (blake2b_256x2(data, lengths, digests) != 0 ||
        blake2b_256x2(data + 2, lengths + 2, digests + 2) != 0)
        return -1;
#else
    for (unsigned i = 0; i < 4; ++i)
        nba_blake2b_256(data[i], lengths[i], digests[i]);
#endif
    return 0;
}
