/*
 * nba_deflate.c - Shared raw DEFLATE decoder for NBA frames
 *
 * Handles stored (type 0), fixed Huffman (type 1), and
 * dynamic Huffman (type 2) deflate blocks.
 *
 * Optimized: 64-bit bit buffer + lookup table Huffman decode.
 *
 * Nebulon Engineering Standard
 */

#include "nba.h"
#include <string.h>

int nba_deflate_error_code = 0;

#define MAX_MATCH  258
#define MAX_DIST  32768
#define MAX_BITS   15

#define LOOKUP_BITS 11
#define LOOKUP_SIZE (1 << LOOKUP_BITS)

/* Private decoder cursor; kept inside libnba so Nebuloader and host
 * validation callers use exactly the same DEFLATE implementation. */
typedef struct {
    const uint8_t *in;
    uint32_t in_len;
    uint32_t in_pos;
    uint64_t bit_buf;
    int bit_cnt;
} INFLATE_STREAM;

typedef struct {
    uint16_t symbol;
    uint8_t  len;
} HUFF_ENTRY;

typedef struct {
    HUFF_ENTRY lookup[LOOKUP_SIZE];
    uint16_t counts[MAX_BITS + 1];
    uint16_t symbols[288];
    int      max_bits;
} HUFF_TABLE;

static inline void
fill_bits(INFLATE_STREAM *s)
{
    /* Unrolled fill: grab up to 8 bytes at once */
    while(s->bit_cnt <= 56 && s->in_pos < s->in_len)
    {
        int avail = s->in_len - s->in_pos;
        int need = (57 - s->bit_cnt + 7) >> 3;
        if(need > avail) need = avail;
        if(need >= 8)
        {
            uint64_t v;
            memcpy(&v, s->in + s->in_pos, 8);
            s->bit_buf |= v << s->bit_cnt;
            s->in_pos += 8;
            s->bit_cnt += 64;
            if(s->bit_cnt > 64) break;
        }
        else if(need >= 4)
        {
            uint32_t v;
            memcpy(&v, s->in + s->in_pos, 4);
            s->bit_buf |= (uint64_t)v << s->bit_cnt;
            s->in_pos += 4;
            s->bit_cnt += 32;
        }
        else
        {
            s->bit_buf |= (uint64_t)s->in[s->in_pos++] << s->bit_cnt;
            s->bit_cnt += 8;
        }
    }
}

static inline uint32_t
read_bits(INFLATE_STREAM *s, int n)
{
    if(s->bit_cnt < n)
        fill_bits(s);
    uint32_t val = (uint32_t)(s->bit_buf & ((1ULL << n) - 1));
    s->bit_buf >>= n;
    s->bit_cnt -= n;
    return val;
}

static void
align_bits(INFLATE_STREAM *s)
{
    int skip = s->bit_cnt & 7;
    if(skip)
    {
        s->bit_buf >>= skip;
        s->bit_cnt -= skip;
    }
}

static inline uint32_t
reverse_bits(uint32_t v, int n)
{
    uint32_t r = 0;
    for(int i = 0; i < n; i++)
    {
        r = (r << 1) | (v & 1);
        v >>= 1;
    }
    return r;
}

static void
build_huff_table(
    HUFF_TABLE *table,
    const uint8_t *bit_lengths,
    int num_symbols
)
{
    int i;

    for(i = 0; i <= MAX_BITS; i++)
        table->counts[i] = 0;

    for(i = 0; i < num_symbols; i++)
    {
        int bl = bit_lengths[i];
        if(bl > 0 && bl <= MAX_BITS)
            table->counts[bl]++;
    }

    table->max_bits = 0;
    for(i = 1; i <= MAX_BITS; i++)
    {
        if(table->counts[i] > 0)
            table->max_bits = i;
    }

    /* Counting-sort symbols by code length in one pass.  The previous
     * length-by-symbol nested scan performed up to 15 full passes over the
     * alphabet for every dynamic block.  Prefix offsets preserve the exact
     * canonical symbol order while reducing this to O(MAX_BITS + symbols). */
    int offsets[MAX_BITS + 1];
    int pos = 0;
    for(int bits = 1; bits <= MAX_BITS; bits++)
    {
        offsets[bits] = pos;
        pos += table->counts[bits];
    }
    for(i = 0; i < num_symbols; i++)
    {
        int bl = bit_lengths[i];
        if(bl > 0 && bl <= MAX_BITS)
            table->symbols[offsets[bl]++] = (uint16_t)i;
    }

    int next_code[MAX_BITS + 1];
    int code = 0;
    for(int bits = 1; bits <= MAX_BITS; bits++)
    {
        code = (code + table->counts[bits - 1]) << 1;
        next_code[bits] = code;
    }

    memset(table->lookup, 0, sizeof(table->lookup));

    int sym_idx = 0;
    for(int bits = 1; bits <= table->max_bits; bits++)
    {
        int code_val = next_code[bits];
        for(int j = 0; j < table->counts[bits]; j++)
        {
            int sym = table->symbols[sym_idx++];
            if(bits <= LOOKUP_BITS)
            {
                int rev = reverse_bits(code_val, bits);
                int span = 1 << (LOOKUP_BITS - bits);

                for(int k = 0; k < span; k++)
                {
                    table->lookup[rev | (k << bits)].symbol = (uint16_t)sym;
                    table->lookup[rev | (k << bits)].len = (uint8_t)bits;
                }
            }
            code_val++;
        }
    }
}


static inline int
huff_decode(INFLATE_STREAM *s, const HUFF_TABLE *table)
{
    if(__builtin_expect(s->bit_cnt < LOOKUP_BITS, 0))
        fill_bits(s);

    uint32_t idx = (uint32_t)(s->bit_buf & (LOOKUP_SIZE - 1));
    HUFF_ENTRY e = table->lookup[idx];

    if(__builtin_expect(e.len > 0, 1))
    {
        s->bit_buf >>= e.len;
        s->bit_cnt -= e.len;
        return e.symbol;
    }

    int code = 0;
    int first = 0;
    int index = 0;

    for(int bits = 1; bits <= table->max_bits; bits++)
    {
        if(__builtin_expect(s->bit_cnt <= 0, 0))
            fill_bits(s);

        code = (code << 1) | ((int)(s->bit_buf & 1));
        s->bit_buf >>= 1;
        s->bit_cnt--;

        int count = table->counts[bits];
        if(count > 0 && (code - first) >= 0 && (code - first) < count)
        {
            return table->symbols[index + (code - first)];
        }
        index += count;
        first = (first + count) << 1;
    }

    return -1;
}


static HUFF_TABLE fixed_lit_table;
static HUFF_TABLE fixed_dist_table;
static int fixed_initialized = 0;

static void
init_fixed_tables(void)
{
    int i;
    uint8_t fbl[288];
    uint8_t fdb[32];

    if(fixed_initialized)
        return;

    for(i = 0; i <= 143; i++)  fbl[i] = 8;
    for(i = 144; i <= 255; i++) fbl[i] = 9;
    for(i = 256; i <= 279; i++) fbl[i] = 7;
    for(i = 280; i <= 287; i++) fbl[i] = 8;
    for(i = 0; i < 32; i++)    fdb[i] = 5;

    build_huff_table(&fixed_lit_table, fbl, 288);
    build_huff_table(&fixed_dist_table, fdb, 32);

    fixed_initialized = 1;
}

static const uint8_t cl_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int
decode_dynamic_tables(
    INFLATE_STREAM *s,
    HUFF_TABLE *lit_table,
    HUFF_TABLE *dist_table
)
{
    int hlit  = read_bits(s, 5) + 257;
    int hdist = read_bits(s, 5) + 1;
    int hclen = read_bits(s, 4) + 4;

    uint8_t cl_bitlen[19];
    int i;

    for(i = 0; i < 19; i++)
        cl_bitlen[i] = 0;

    for(i = 0; i < hclen; i++)
        cl_bitlen[cl_order[i]] = (uint8_t)read_bits(s, 3);

    HUFF_TABLE cl_table;
    build_huff_table(&cl_table, cl_bitlen, 19);

    int total = hlit + hdist;
    uint8_t bitlens[320];
    memset(bitlens, 0, sizeof(bitlens));
    int pos = 0;

    while(pos < total)
    {
        int sym = huff_decode(s, &cl_table);
        if(sym < 0)
            return -1;

        if(sym < 16)
        {
            bitlens[pos++] = (uint8_t)sym;
        }
        else if(sym == 16)
        {
            int rep = read_bits(s, 2) + 3;
            if(pos == 0 || pos + rep > total)
                return -1;
            uint8_t val = bitlens[pos - 1];
            for(int j = 0; j < rep; j++)
                bitlens[pos++] = val;
        }
        else if(sym == 17)
        {
            int rep = read_bits(s, 3) + 3;
            pos += rep;
        }
        else if(sym == 18)
        {
            int rep = read_bits(s, 7) + 11;
            pos += rep;
        }
        else
        {
            return -1;
        }
    }

    build_huff_table(lit_table, bitlens, hlit);
    build_huff_table(dist_table, bitlens + hlit, hdist);

    return 0;
}

static const uint16_t length_base[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,
    115,131,163,195,227,258
};

static const uint8_t length_extra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};

static const uint16_t dist_base[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};

static const uint8_t dist_extra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};


int
nba_decode_deflate(
    const uint8_t *in,
    uint32_t       in_len,
    uint8_t       *out,
    uint32_t       out_len
)
{
    INFLATE_STREAM s;
    uint32_t out_pos = 0;

    s.in = in;
    s.in_len = in_len;
    s.in_pos = 0;
    s.bit_buf = 0;
    s.bit_cnt = 0;

    init_fixed_tables();

    while(s.in_pos < s.in_len || s.bit_cnt > 0)
    {
        int bfinal = read_bits(&s, 1);
        int btype  = read_bits(&s, 2);

        if(btype == 0)
        {
            align_bits(&s);
            uint32_t len  = (uint32_t)s.in[s.in_pos]
                          | ((uint32_t)s.in[s.in_pos + 1] << 8);
            uint32_t nlen = (uint32_t)s.in[s.in_pos + 2]
                          | ((uint32_t)s.in[s.in_pos + 3] << 8);
            s.in_pos += 4;

            if(len != (nlen ^ 0xFFFF))
            {
                nba_deflate_error_code = 1;
                return -1;
            }

            if(out_pos + len > out_len)
            {
                nba_deflate_error_code = 2;
                return -1;
            }

            memcpy(out + out_pos, s.in + s.in_pos, len);
            s.in_pos += len;
            out_pos += len;
        }
        else if(btype == 1 || btype == 2)
        {
            /* Fixed tables are immutable after one-time initialization.
             * Refer to them directly instead of copying two ~8 KiB lookup
             * tables onto the stack for every decoded frame/rectangle.
             * Dynamic blocks retain private tables built from their header. */
            HUFF_TABLE dynamic_lit_table, dynamic_dist_table;
            const HUFF_TABLE *lit_table;
            const HUFF_TABLE *dist_table;

            if(btype == 1)
            {
                lit_table = &fixed_lit_table;
                dist_table = &fixed_dist_table;
            }
            else
            {
                if(decode_dynamic_tables(&s, &dynamic_lit_table,
                                         &dynamic_dist_table) < 0)
                {
                    nba_deflate_error_code = 3;
                    return -1;
                }
                lit_table = &dynamic_lit_table;
                dist_table = &dynamic_dist_table;
            }

            while(1)
            {
                int sym = huff_decode(&s, lit_table);
                if(__builtin_expect(sym < 0, 0))
                {
                    nba_deflate_error_code = 4;
                    return -1;
                }

                if(sym == 256)
                    break;

                if(__builtin_expect(sym < 256, 1))
                {
                    if(out_pos >= out_len)
                    {
                        nba_deflate_error_code = 5;
                        return -1;
                    }
                    out[out_pos++] = (uint8_t)sym;
                }
                else
                {
                    int len_idx = sym - 257;

                    uint32_t length = length_base[len_idx]
                                    + read_bits(&s, length_extra[len_idx]);

                    int dist_sym = huff_decode(&s, dist_table);

                    uint32_t dist = dist_base[dist_sym]
                                  + read_bits(&s, dist_extra[dist_sym]);

                    if(dist > out_pos || out_pos + length > out_len)
                    {
                        nba_deflate_error_code = 8;
                        return -1;
                    }

                    uint8_t *src = out + out_pos - dist;

                    if(dist >= length) {
                        memcpy(out + out_pos, src, length);
                    } else {
                        /* DEFLATE's overlapping LZ77 copy is a repeated
                         * distance-sized pattern. Seed one complete pattern,
                         * then double the copied prefix with non-overlapping
                         * memcpy operations. This avoids a byte-at-a-time
                         * dependency chain that is especially expensive in
                         * QEMU TCG, while producing identical output. */
                        uint8_t *match_dst = out + out_pos;
                        memcpy(match_dst, src, dist);
                        uint32_t copied = dist;
                        while(copied < length) {
                            uint32_t chunk = copied;
                            if(chunk > length - copied)
                                chunk = length - copied;
                            memcpy(match_dst + copied, match_dst, chunk);
                            copied += chunk;
                        }
                    }
                    out_pos += length;
                }
            }
        }
        else
        {
            nba_deflate_error_code = 9;
            return -1;
        }

        if(bfinal)
            break;
    }

    return (int)out_pos;
}
