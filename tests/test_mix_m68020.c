/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The 68020 assembler routines (core/src/mix_m68020.c) against the C ones
 * they replace: the same bytes for random and boundary accumulators, every
 * length near the ends and a few long, destinations at every alignment,
 * and nothing written outside the output. m68k only. */

#include <string.h>

#include <ari/core/mix.h>

#include "test.h"

#define MAXN    1100
#define GUARD   8

static uint32_t rng = 0x2545f491;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* Where the clip boundaries are: acc >> 12 at the s16 ends, and the same
 * accumulators are the s8 ends (127 and -128 of acc >> 20). */
static const int32_t edge[] = {
    0, 1, -1, 4095, 4096, -4095, -4096, 0x7fffffe, 0x7ffffff, 0x8000000, 0x8000001,
    -0x7ffffff, -0x8000000, -0x8000001, -0x8000fff, -0x8001000, 0x7fffffff,
    (int32_t)0x80000000, 0x000fffff, 0x00100000, -0x00100000, -0x00100001, 0x07f00000,
    0x07ffffff, 0x08000000
};

static int32_t sample(void)
{
    switch (rnd() % 8) {
    case 0: return (int32_t)rnd();                              /* anywhere */
    case 1: return (int32_t)(rnd() % (1u << 28)) - (1 << 27);   /* the mixer's range */
    case 2: return (int32_t)(rnd() % (1u << 22)) - (1 << 21);   /* small */
    case 3: return edge[rnd() % (sizeof(edge) / sizeof(edge[0]))];
    case 4: return edge[rnd() % (sizeof(edge) / sizeof(edge[0]))] + (int32_t)(rnd() % 7) - 3;
    default: return (int32_t)(rnd() % (1u << 27)) - (1 << 26);  /* typical */
    }
}

static int32_t acc[2 * MAXN];
static int16_t c16[2 * MAXN + 2 * GUARD + 4], a16[2 * MAXN + 2 * GUARD + 4];
static int8_t c8l[MAXN + 2 * GUARD + 4], c8r[MAXN + 2 * GUARD + 4];
static int8_t a8l[MAXN + 2 * GUARD + 4], a8r[MAXN + 2 * GUARD + 4];

static void fill(uint32_t n)
{
    uint32_t i;

    for (i = 0; i < 2 * n; i++)
        acc[i] = sample();
}

static void test_table(void)
{
    const struct ari_mix_ops *c = &ari_mix_ops_c, *a = &ari_mix_ops_m68020;

    struct ari_mix_ops t = *a;

    /* Every entry but the two in assembler is the C routine (and none is
     * missing, whatever fields the struct has). */
    CHECK(t.out_s16 != c->out_s16 && t.out_s8 != c->out_s8);
    t.out_s16 = c->out_s16;
    t.out_s8 = c->out_s8;
    CHECK(memcmp(&t, c, sizeof(t)) == 0);
    CHECK(ARI_MIX_OPS_BEST == a);
}

static void test_out_s16(void)
{
    static const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17, 31, 63, 64, 65,
                                     220, 441, 882, 1000, 1023 };
    uint32_t li, off, pass;

    for (pass = 0; pass < 6; pass++)
        for (li = 0; li < sizeof(lens) / sizeof(lens[0]); li++)
            for (off = 0; off < 2; off++) {
                uint32_t n = lens[li], i;
                int ok = 1;

                fill(n);
                memset(c16, 0x5a, sizeof(c16));
                memset(a16, 0x5a, sizeof(a16));
                ari_out_s16(c16 + GUARD + off, acc, n);
                ari_mix_ops_m68020.out_s16(a16 + GUARD + off, acc, n);
                for (i = 0; i < sizeof(c16) / 2; i++)
                    if (c16[i] != a16[i])
                        ok = 0;
                CHECK(ok);
            }
}

static void test_out_s8(void)
{
    static const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17, 31, 63, 64, 65,
                                     220, 441, 882, 1000, 1023 };
    uint32_t li, offl, offr, pass;

    for (pass = 0; pass < 4; pass++)
        for (li = 0; li < sizeof(lens) / sizeof(lens[0]); li++)
            for (offl = 0; offl < 4; offl += 3)
                for (offr = 0; offr < 4; offr += 2) {
                    uint32_t n = lens[li], i;
                    int ok = 1;

                    fill(n);
                    memset(c8l, 0x5a, sizeof(c8l));
                    memset(c8r, 0x5a, sizeof(c8r));
                    memset(a8l, 0x5a, sizeof(a8l));
                    memset(a8r, 0x5a, sizeof(a8r));
                    ari_out_s8(c8l + GUARD + offl, c8r + GUARD + offr, acc, n, NULL);
                    ari_mix_ops_m68020.out_s8(a8l + GUARD + offl, a8r + GUARD + offr, acc, n,
                                              NULL);
                    for (i = 0; i < sizeof(c8l); i++)
                        if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                            ok = 0;
                    CHECK(ok);
                }
}

/* With dither the C routine runs, and the state it leaves is the same. */
static void test_out_s8_dither(void)
{
    uint32_t dc = 0x1234abcd, da = 0x1234abcd, n = 441, i;
    int ok = 1;

    fill(n);
    memset(c8l, 0, sizeof(c8l));
    memset(c8r, 0, sizeof(c8r));
    memset(a8l, 0, sizeof(a8l));
    memset(a8r, 0, sizeof(a8r));
    ari_out_s8(c8l, c8r, acc, n, &dc);
    ari_mix_ops_m68020.out_s8(a8l, a8r, acc, n, &da);
    for (i = 0; i < n; i++)
        if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
            ok = 0;
    CHECK(ok && dc == da);
}

/* A block longer than the 65,535 frames one call takes goes in pieces. */
static int32_t big_acc[2 * 65600];
static int16_t big_c16[2 * 65600], big_a16[2 * 65600];
static int8_t big_c8l[65600], big_c8r[65600], big_a8l[65600], big_a8r[65600];

static void test_long(void)
{
    uint32_t n = 65600, i;
    int ok16 = 1, ok8 = 1;

    for (i = 0; i < 2 * n; i++)
        big_acc[i] = sample();
    ari_out_s16(big_c16, big_acc, n);
    ari_mix_ops_m68020.out_s16(big_a16, big_acc, n);
    ari_out_s8(big_c8l, big_c8r, big_acc, n, NULL);
    ari_mix_ops_m68020.out_s8(big_a8l, big_a8r, big_acc, n, NULL);
    for (i = 0; i < 2 * n; i++)
        if (big_c16[i] != big_a16[i])
            ok16 = 0;
    for (i = 0; i < n; i++)
        if (big_c8l[i] != big_a8l[i] || big_c8r[i] != big_a8r[i])
            ok8 = 0;
    CHECK(ok16);
    CHECK(ok8);
}

int main(void)
{
    test_table();
    test_long();
    test_out_s16();
    test_out_s8();
    test_out_s8_dither();
    return TEST_RESULT();
}
