/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The 68020 assembler routines (core/src/mix_m68020.c) against the C ones
 * they replace: the same bytes for random and boundary accumulators, every
 * length near the ends and a few long, destinations at every alignment,
 * and nothing written outside the output. m68k only. */

#include <stddef.h>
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
static int8_t cp[4][MAXN + 2 * GUARD + 4], ap[4][MAXN + 2 * GUARD + 4];
static uint16_t cal_l[65536], cal_r[65536];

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

    /* Every entry but those in assembler is the C routine (and none is
     * missing, whatever fields the struct has). */
    CHECK(t.out_s16 != c->out_s16 && t.out_s8 != c->out_s8);
    CHECK(t.out_paula14 != c->out_paula14 && t.out_paula14_cal != c->out_paula14_cal);
    t.out_paula14 = c->out_paula14;
    t.out_paula14_cal = c->out_paula14_cal;
    CHECK(t.mix_s16_stereo != c->mix_s16_stereo);
    CHECK(t.mix_s16_stereo_linear != c->mix_s16_stereo_linear);
    CHECK(t.mix_s16_stereo_store != c->mix_s16_stereo_store);
    CHECK(t.mix_s16_stereo_linear_store != c->mix_s16_stereo_linear_store);
    t.mix_s16_stereo_store = c->mix_s16_stereo_store;
    t.mix_s16_stereo_linear_store = c->mix_s16_stereo_linear_store;
    CHECK(t.mix_s16_stereo_nearest != c->mix_s16_stereo_nearest);
    CHECK(t.mix_s16_stereo_nearest_store != c->mix_s16_stereo_nearest_store);
    CHECK(t.out_s16_peak != c->out_s16_peak);
    CHECK(t.mix_s16_stereo_peak != c->mix_s16_stereo_peak);
    CHECK(t.mix_s16_stereo_store_peak != c->mix_s16_stereo_store_peak);
    CHECK(t.out_s8_peak != c->out_s8_peak && t.out_paula14_peak != c->out_paula14_peak);
    CHECK(t.out_paula14_cal_peak != c->out_paula14_cal_peak);
    t.out_s8_peak = c->out_s8_peak;
    t.out_paula14_peak = c->out_paula14_peak;
    t.out_paula14_cal_peak = c->out_paula14_cal_peak;
    t.out_s16_peak = c->out_s16_peak;
    t.mix_s16_stereo_peak = c->mix_s16_stereo_peak;
    t.mix_s16_stereo_store_peak = c->mix_s16_stereo_store_peak;
    CHECK(t.mix_s16_mono != c->mix_s16_mono && t.mix_s8_stereo != c->mix_s8_stereo);
    CHECK(t.mix_s8_mono != c->mix_s8_mono);
    CHECK(t.mix_s16_mono_linear != c->mix_s16_mono_linear);
    CHECK(t.mix_s8_stereo_linear != c->mix_s8_stereo_linear);
    CHECK(t.mix_s8_mono_linear != c->mix_s8_mono_linear);
    CHECK(t.mix_s16_mono_nearest != c->mix_s16_mono_nearest);
    CHECK(t.mix_s8_stereo_nearest != c->mix_s8_stereo_nearest);
    CHECK(t.mix_s8_mono_nearest != c->mix_s8_mono_nearest);
    t.mix_s16_mono = c->mix_s16_mono;
    t.mix_s8_stereo = c->mix_s8_stereo;
    t.mix_s8_mono = c->mix_s8_mono;
    t.mix_s16_mono_linear = c->mix_s16_mono_linear;
    t.mix_s8_stereo_linear = c->mix_s8_stereo_linear;
    t.mix_s8_mono_linear = c->mix_s8_mono_linear;
    t.mix_s16_mono_nearest = c->mix_s16_mono_nearest;
    t.mix_s8_stereo_nearest = c->mix_s8_stereo_nearest;
    t.mix_s8_mono_nearest = c->mix_s8_mono_nearest;
    t.mix_s16_stereo_nearest = c->mix_s16_stereo_nearest;
    t.mix_s16_stereo_nearest_store = c->mix_s16_stereo_nearest_store;
    CHECK(t.mix_s16_mono_store != c->mix_s16_mono_store);
    t.mix_s16_mono_store = c->mix_s16_mono_store;
    CHECK(t.mix_s8_stereo_store != c->mix_s8_stereo_store);
    t.mix_s8_stereo_store = c->mix_s8_stereo_store;
    CHECK(t.mix_s8_mono_store != c->mix_s8_mono_store);
    t.mix_s8_mono_store = c->mix_s8_mono_store;
    CHECK(t.mix_s16_mono_linear_store != c->mix_s16_mono_linear_store);
    t.mix_s16_mono_linear_store = c->mix_s16_mono_linear_store;
    CHECK(t.mix_s8_stereo_linear_store != c->mix_s8_stereo_linear_store);
    t.mix_s8_stereo_linear_store = c->mix_s8_stereo_linear_store;
    CHECK(t.mix_s8_mono_linear_store != c->mix_s8_mono_linear_store);
    t.mix_s8_mono_linear_store = c->mix_s8_mono_linear_store;
    CHECK(t.mix_s16_mono_nearest_store != c->mix_s16_mono_nearest_store);
    t.mix_s16_mono_nearest_store = c->mix_s16_mono_nearest_store;
    CHECK(t.mix_s8_stereo_nearest_store != c->mix_s8_stereo_nearest_store);
    t.mix_s8_stereo_nearest_store = c->mix_s8_stereo_nearest_store;
    CHECK(t.mix_s8_mono_nearest_store != c->mix_s8_mono_nearest_store);
    t.mix_s8_mono_nearest_store = c->mix_s8_mono_nearest_store;
    CHECK(t.peak_acc != c->peak_acc && t.peak_s16_stereo != c->peak_s16_stereo);
    t.peak_acc = c->peak_acc;
    t.peak_s16_stereo = c->peak_s16_stereo;
    t.out_s16 = c->out_s16;
    t.out_s8 = c->out_s8;
    t.mix_s16_stereo = c->mix_s16_stereo;
    t.mix_s16_stereo_linear = c->mix_s16_stereo_linear;
    CHECK(memcmp(&t, c, sizeof(t)) == 0);
    CHECK(ARI_MIX_OPS_BEST == a);
}

/* The meters' scans: every length (the stride rounds up), random and
 * extreme data, and the outputs are set, not maximised. */
static void test_peaks(void)
{
    enum { PEAK_MAXN = 4300 };
    static int16_t src[2 * PEAK_MAXN];
    static int32_t pacc[2 * PEAK_MAXN];
    uint32_t n, rep, i;

    for (rep = 0; rep < 40; rep++)
        for (n = 0; n < 4200; n += n < 48 ? 1 : 97) {
            uint32_t cl = 7, cr = 7, al = 9, ar = 9;

            for (i = 0; i < 2 * n + 8; i++) {
                pacc[i] = sample();
                src[i] = (int16_t)(rnd() % 5 == 0 ? (rnd() & 1 ? -32768 : 32767) : (int32_t)rnd());
            }
            ari_peak_acc(pacc, n, &cl, &cr);
            ari_mix_ops_m68020.peak_acc(pacc, n, &al, &ar);
            CHECK(cl == al && cr == ar);
            ari_peak_s16_stereo(src, n, &cl, &cr);
            ari_mix_ops_m68020.peak_s16_stereo(src, n, &al, &ar);
            CHECK(cl == al && cr == ar);
        }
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

                /* And with the meter's scan in the same walk. */
                {
                    uint32_t pl = 1, pr = 2, ql = 3, qr = 4;

                    memset(a16, 0x5a, sizeof(a16));
                    ari_peak_acc(acc, n, &pl, &pr);
                    ari_mix_ops_m68020.out_s16_peak(a16 + GUARD + off, acc, n, &ql, &qr);
                    for (i = 0; i < sizeof(c16) / 2; i++)
                        if (c16[i] != a16[i])
                            ok = 0;
                    CHECK(ok && pl == ql && pr == qr);
                }
            }
}

/* One sample out of range in a block otherwise in range, at every place in
 * it: the turn it is in is done again exactly and the turns after it stay in
 * the exact loop for a while, to the end of the block or back to the fast
 * way. The 16-bit stage, with and without the meter's scan (whose frames in
 * those turns must still be looked at), and the 8-bit stage. Then with a
 * second such sample after it: in the exact turns, in the last of them, and
 * in the first turns done the fast way again. */
static void test_out_one_clip(void)
{
    static const uint32_t lens[] = { 1, 3, 4, 5, 8, 9, 63, 64, 67, 68, 69, 72, 75, 76, 140, 441 };
    static const uint32_t second[] = { 0, 9, 120, 128, 135, 136, 137, 144, 272 };
    uint32_t li, at, i, si, k;

    for (i = 0; i < 65536; i++) {
        cal_l[i] = (uint16_t)rnd();
        cal_r[i] = (uint16_t)rnd();
    }
    for (li = 0; li < sizeof(lens) / sizeof(lens[0]); li++)
      for (si = 0; si < sizeof(second) / sizeof(second[0]); si++) {
        uint32_t n = lens[li];

        if (si && second[si] >= 2 * n)
            continue;
        for (at = 0; at < 2 * n; at += n > 100 ? 7 : 1) {
            uint32_t pl = 1, pr = 2, ql = 3, qr = 4;
            int ok = 1;

            for (i = 0; i < 2 * n; i++)     /* in range for both stages */
                acc[i] = (int32_t)(rnd() % 0x0ff00000) - 0x07f80000;
            acc[at] = rnd() & 1 ? 0x08000000 + (int32_t)(rnd() % 0x1000000)
                                : -0x08000001 - (int32_t)(rnd() % 0x1000000);
            if (si && at + second[si] < 2 * n)
                acc[at + second[si]] = rnd() & 1 ? 0x08000000 : -0x08000001;
            memset(c16, 0x5a, sizeof(c16));
            memset(a16, 0x5a, sizeof(a16));
            ari_out_s16(c16 + GUARD, acc, n);
            ari_mix_ops_m68020.out_s16(a16 + GUARD, acc, n);
            for (i = 0; i < sizeof(c16) / 2; i++)
                if (c16[i] != a16[i])
                    ok = 0;
            CHECK(ok);

            memset(a16, 0x5a, sizeof(a16));
            ari_peak_acc(acc, n, &pl, &pr);
            ari_mix_ops_m68020.out_s16_peak(a16 + GUARD, acc, n, &ql, &qr);
            for (i = 0; i < sizeof(c16) / 2; i++)
                if (c16[i] != a16[i])
                    ok = 0;
            CHECK(ok && pl == ql && pr == qr);

            memset(c8l, 0x5a, sizeof(c8l));
            memset(c8r, 0x5a, sizeof(c8r));
            memset(a8l, 0x5a, sizeof(a8l));
            memset(a8r, 0x5a, sizeof(a8r));
            ari_out_s8(c8l + GUARD, c8r + GUARD, acc, n, NULL);
            ari_mix_ops_m68020.out_s8(a8l + GUARD, a8r + GUARD, acc, n, NULL);
            for (i = 0; i < sizeof(c8l); i++)
                if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                    ok = 0;
            CHECK(ok);

            ql = 3;
            qr = 4;
            memset(a8l, 0x5a, sizeof(a8l));
            memset(a8r, 0x5a, sizeof(a8r));
            ari_mix_ops_m68020.out_s8_peak(a8l + GUARD, a8r + GUARD, acc, n, NULL, &ql, &qr);
            for (i = 0; i < sizeof(c8l); i++)
                if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                    ok = 0;
            CHECK(ok && pl == ql && pr == qr);

            /* The Paula stages clip a sample at a time, each of their ten
             * copies of the sample's code with its own way out and back. */
            for (k = 0; k < 4; k++) {
                memset(cp[k], 0x5a, sizeof(cp[k]));
                memset(ap[k], 0x5a, sizeof(ap[k]));
            }
            ql = 3;
            qr = 4;
            ari_out_paula14(cp[0] + GUARD, cp[1] + GUARD, cp[2] + GUARD, cp[3] + GUARD, acc, n);
            ari_mix_ops_m68020.out_paula14_peak(ap[0] + GUARD, ap[1] + GUARD, ap[2] + GUARD,
                                                ap[3] + GUARD, acc, n, &ql, &qr);
            for (k = 0; k < 4; k++)
                for (i = 0; i < sizeof(cp[k]); i++)
                    if (cp[k][i] != ap[k][i])
                        ok = 0;
            CHECK(ok && pl == ql && pr == qr);
            for (k = 0; k < 4; k++) {
                memset(cp[k], 0x5a, sizeof(cp[k]));
                memset(ap[k], 0x5a, sizeof(ap[k]));
            }
            ql = 3;
            qr = 4;
            ari_out_paula14_cal(cp[0] + GUARD, cp[1] + GUARD, cp[2] + GUARD, cp[3] + GUARD, acc,
                                n, cal_l, cal_r);
            ari_mix_ops_m68020.out_paula14_cal_peak(ap[0] + GUARD, ap[1] + GUARD, ap[2] + GUARD,
                                                    ap[3] + GUARD, acc, n, cal_l, cal_r, &ql,
                                                    &qr);
            for (k = 0; k < 4; k++)
                for (i = 0; i < sizeof(cp[k]); i++)
                    if (cp[k][i] != ap[k][i])
                        ok = 0;
            CHECK(ok && pl == ql && pr == qr);
        }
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

                    /* With the meter's scan, plain and then dithered. */
                    {
                        uint32_t pl = 1, pr = 2, ql = 3, qr = 4, dc = 0x9e3779b9 + pass, da = dc;

                        ari_peak_acc(acc, n, &pl, &pr);
                        memset(a8l, 0x5a, sizeof(a8l));
                        memset(a8r, 0x5a, sizeof(a8r));
                        ari_mix_ops_m68020.out_s8_peak(a8l + GUARD + offl, a8r + GUARD + offr,
                                                       acc, n, NULL, &ql, &qr);
                        for (i = 0; i < sizeof(c8l); i++)
                            if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                                ok = 0;
                        CHECK(ok && pl == ql && pr == qr);

                        memset(c8l, 0x5a, sizeof(c8l));
                        memset(c8r, 0x5a, sizeof(c8r));
                        memset(a8l, 0x5a, sizeof(a8l));
                        memset(a8r, 0x5a, sizeof(a8r));
                        ql = 3;
                        qr = 4;
                        ari_out_s8(c8l + GUARD + offl, c8r + GUARD + offr, acc, n, &dc);
                        ari_mix_ops_m68020.out_s8_peak(a8l + GUARD + offl, a8r + GUARD + offr,
                                                       acc, n, &da, &ql, &qr);
                        for (i = 0; i < sizeof(c8l); i++)
                            if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                                ok = 0;
                        CHECK(ok && dc == da && pl == ql && pr == qr);
                    }
                }
}

/* Paula 14-bit, plain and through a calibration table: the four planes, on
 * the same random and boundary accumulators, odd start addresses included.
 * The tables are random, so a wrong index shows. */

static void test_out_paula14(void)
{
    static const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65,
                                     220, 441, 882, 1000, 1023 };
    uint32_t li, off, pass, k, i;

    for (i = 0; i < 65536; i++) {
        cal_l[i] = (uint16_t)rnd();
        cal_r[i] = (uint16_t)rnd();
    }
    for (pass = 0; pass < 6; pass++)
        for (li = 0; li < sizeof(lens) / sizeof(lens[0]); li++)
            for (off = 0; off < 2; off++) {
                uint32_t n = lens[li];
                int ok = 1, okc = 1;

                fill(n);
                for (k = 0; k < 4; k++) {
                    memset(cp[k], 0x5a, sizeof(cp[k]));
                    memset(ap[k], 0x5a, sizeof(ap[k]));
                }
                ari_out_paula14(cp[0] + GUARD + off, cp[1] + GUARD, cp[2] + GUARD + off,
                                cp[3] + GUARD + 1, acc, n);
                ari_mix_ops_m68020.out_paula14(ap[0] + GUARD + off, ap[1] + GUARD,
                                               ap[2] + GUARD + off, ap[3] + GUARD + 1, acc, n);
                for (k = 0; k < 4; k++)
                    for (i = 0; i < sizeof(cp[k]); i++)
                        if (cp[k][i] != ap[k][i])
                            ok = 0;
                CHECK(ok);

                for (k = 0; k < 4; k++) {
                    memset(cp[k], 0x5a, sizeof(cp[k]));
                    memset(ap[k], 0x5a, sizeof(ap[k]));
                }
                ari_out_paula14_cal(cp[0] + GUARD, cp[1] + GUARD + off, cp[2] + GUARD + 1,
                                    cp[3] + GUARD, acc, n, cal_l, cal_r);
                ari_mix_ops_m68020.out_paula14_cal(ap[0] + GUARD, ap[1] + GUARD + off,
                                                   ap[2] + GUARD + 1, ap[3] + GUARD, acc, n,
                                                   cal_l, cal_r);
                for (k = 0; k < 4; k++)
                    for (i = 0; i < sizeof(cp[k]); i++)
                        if (cp[k][i] != ap[k][i])
                            okc = 0;
                CHECK(okc);

                /* Both again with the meter's scan in the same walk: the
                 * planes the C stages just wrote, and the C scan's peaks. */
                {
                    uint32_t pl = 1, pr = 2, ql = 3, qr = 4;

                    ari_peak_acc(acc, n, &pl, &pr);
                    for (k = 0; k < 4; k++)
                        memset(ap[k], 0x5a, sizeof(ap[k]));
                    ari_mix_ops_m68020.out_paula14_cal_peak(ap[0] + GUARD, ap[1] + GUARD + off,
                                                            ap[2] + GUARD + 1, ap[3] + GUARD,
                                                            acc, n, cal_l, cal_r, &ql, &qr);
                    for (k = 0; k < 4; k++)
                        for (i = 0; i < sizeof(cp[k]); i++)
                            if (cp[k][i] != ap[k][i])
                                okc = 0;
                    CHECK(okc && pl == ql && pr == qr);

                    for (k = 0; k < 4; k++) {
                        memset(cp[k], 0x5a, sizeof(cp[k]));
                        memset(ap[k], 0x5a, sizeof(ap[k]));
                    }
                    ql = 3;
                    qr = 4;
                    ari_out_paula14(cp[0] + GUARD + off, cp[1] + GUARD, cp[2] + GUARD + off,
                                    cp[3] + GUARD + 1, acc, n);
                    ari_mix_ops_m68020.out_paula14_peak(ap[0] + GUARD + off, ap[1] + GUARD,
                                                        ap[2] + GUARD + off, ap[3] + GUARD + 1,
                                                        acc, n, &ql, &qr);
                    for (k = 0; k < 4; k++)
                        for (i = 0; i < sizeof(cp[k]); i++)
                            if (cp[k][i] != ap[k][i])
                                ok = 0;
                    CHECK(ok && pl == ql && pr == qr);
                }
            }
}

/* Every combination of the boundary accumulators on both channels, so each
 * of the four clamps is taken in both directions, with the noise at its
 * extremes (the states) and at none (a state that cancels both pairs). */
static void test_out_s8_dither_clamps(void)
{
    static const int32_t v[] = { 0x7fffffff, 0x07fff000, 0x07ffffff, 0x08000000, 0x0800ff00,
                                 0x08100000, -0x08000000, -0x08000001, -0x0800ff00,
                                 -0x08100000, (int32_t)0x80000000, 0, 0x000fffff, -0x00100001 };
    static const uint32_t states[] = { 0x1234abcd, 0xffffffff, 0x00ff00ff, 0xff00ff00,
                                       0x01010101, 0xff0000ff, 0x0000ffff };
    const uint32_t nv = sizeof(v) / sizeof(v[0]);
    uint32_t si, i, j, n = nv * nv, k = 0;
    int ok = 1;

    for (i = 0; i < nv; i++)
        for (j = 0; j < nv; j++) {
            acc[2 * k] = v[i];
            acc[2 * k + 1] = v[j];
            k++;
        }
    for (si = 0; si < sizeof(states) / sizeof(states[0]); si++) {
        uint32_t dc = states[si], da = states[si];

        memset(c8l, 0x5a, sizeof(c8l));
        memset(c8r, 0x5a, sizeof(c8r));
        memset(a8l, 0x5a, sizeof(a8l));
        memset(a8r, 0x5a, sizeof(a8r));
        ari_out_s8(c8l + GUARD, c8r + GUARD, acc, n, &dc);
        ari_mix_ops_m68020.out_s8(a8l + GUARD, a8r + GUARD, acc, n, &da);
        for (i = 0; i < sizeof(c8l); i++)
            if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                ok = 0;
        CHECK(ok && dc == da);
    }
}

/* With dither: the same planes and the same state after, for random and
 * boundary accumulators, every length to 1,023, odd plane addresses and
 * states that put the noise at its extremes (bytes 0x00 and 0xff). */
static void test_out_s8_dither(void)
{
    static const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65,
                                     220, 441, 882, 1000, 1023 };
    static const uint32_t states[] = { 0x1234abcd, 1, 0xffffffff, 0x80000000, 0x00ff00ff,
                                       0xff00ff00, 0xff0000ff, 0x0000ffff, 0xdeadbeef };
    uint32_t li, si, offl, offr, pass;

    for (pass = 0; pass < 3; pass++)
        for (si = 0; si < sizeof(states) / sizeof(states[0]); si++)
            for (li = 0; li < sizeof(lens) / sizeof(lens[0]); li++)
                for (offl = 0; offl < 2; offl++)
                    for (offr = 0; offr < 2; offr++) {
                        uint32_t n = lens[li], i;
                        uint32_t dc = states[si], da = states[si];
                        int ok = 1;

                        fill(n);
                        memset(c8l, 0x5a, sizeof(c8l));
                        memset(c8r, 0x5a, sizeof(c8r));
                        memset(a8l, 0x5a, sizeof(a8l));
                        memset(a8r, 0x5a, sizeof(a8r));
                        ari_out_s8(c8l + GUARD + offl, c8r + GUARD + offr, acc, n, &dc);
                        ari_mix_ops_m68020.out_s8(a8l + GUARD + offl, a8r + GUARD + offr, acc, n,
                                                  &da);
                        for (i = 0; i < sizeof(c8l); i++)
                            if (c8l[i] != a8l[i] || c8r[i] != a8r[i])
                                ok = 0;
                        CHECK(ok && dc == da);
                    }
}

/* The mix loops: the same accumulators and the same position, whatever the
 * data, the position, the step, the gains and the length. */
#define SRC_FRAMES 4600
static int16_t srcdata[2 * (SRC_FRAMES + 8)];
static int32_t macc_c[2 * 2200 + 16], macc_a[2 * 2200 + 16];

static void random_source(void)
{
    uint32_t i;

    for (i = 0; i < sizeof(srcdata) / sizeof(srcdata[0]); i++) {
        switch (rnd() % 5) {
        case 0: srcdata[i] = (int16_t)rnd(); break;
        case 1: srcdata[i] = INT16_MAX; break;
        case 2: srcdata[i] = INT16_MIN; break;
        default: srcdata[i] = (int16_t)((rnd() % 8000) - 4000); break;
        }
    }
}

static int16_t gain(void)
{
    static const int16_t g[] = { 0, 4096, 2048, 1, -1, 32767, -32768, 8191, -4096, 100 };

    return rnd() % 3 ? (int16_t)rnd() : g[rnd() % (sizeof(g) / sizeof(g[0]))];
}

typedef void (*mixfn)(int32_t *, struct ari_mix_src *, uint32_t);

static void compare_mix(mixfn c, mixfn a, const uint32_t *steps, uint32_t nsteps, uint32_t maxn)
{
    uint32_t round;

    for (round = 0; round < 400; round++) {
        struct ari_mix_src sc, sa;
        uint32_t n = rnd() % 8 == 0 ? rnd() % 6 : rnd() % maxn, i;
        uint32_t step = steps[rnd() % nsteps] + (rnd() % 4 == 0 ? rnd() % 300 : 0);
        uint32_t whole = rnd() % 40;
        int ok = 1;

        if (step * (uint64_t)n / 65536 + whole + 4 > SRC_FRAMES)
            continue;           /* the source would run out */
        sc.data = sa.data = srcdata;
        sc.pos = sa.pos = (whole << 16) | (rnd() % 65536);
        sc.step = sa.step = step;
        sc.gain_l = sa.gain_l = gain();
        sc.gain_r = sa.gain_r = gain();
        for (i = 0; i < 2 * 2200 + 16; i++)
            macc_c[i] = macc_a[i] = sample();
        c(macc_c + 4, &sc, n);
        a(macc_a + 4, &sa, n);
        for (i = 0; i < 2 * 2200 + 16; i++)
            if (macc_c[i] != macc_a[i])
                ok = 0;
        CHECK(ok);
        CHECK(sc.pos == sa.pos);
    }
}

static void test_mix_s16_stereo(void)
{
    static const uint32_t direct[] = { 0x10000 };

    random_source();
    compare_mix(ari_mix_s16_stereo, ari_mix_ops_m68020.mix_s16_stereo, direct, 1, 2200);
    random_source();            /* the store loops overwrite what was there */
    compare_mix(ari_mix_s16_stereo_store, ari_mix_ops_m68020.mix_s16_stereo_store, direct, 1,
                2200);
}

static void test_mix_s16_stereo_linear(void)
{
    static const uint32_t steps[] = { 0x10000, 0x8000, 0x1, 0xffff, 0x10001, 0x20000, 0x23456,
                                      0x18000, 0x7fff, 0x100000, 0x17ffff, 0x180000, 0x180001,
                                      0x2000000, 0xff00 };

    random_source();
    compare_mix(ari_mix_s16_stereo_linear, ari_mix_ops_m68020.mix_s16_stereo_linear, steps,
                sizeof(steps) / sizeof(steps[0]), 2200);
    random_source();
    compare_mix(ari_mix_s16_stereo_linear_store, ari_mix_ops_m68020.mix_s16_stereo_linear_store,
                steps, sizeof(steps) / sizeof(steps[0]), 2200);
    /* The nearest-frame loops, the same steps. */
    random_source();
    compare_mix(ari_mix_s16_stereo_nearest, ari_mix_ops_m68020.mix_s16_stereo_nearest, steps,
                sizeof(steps) / sizeof(steps[0]), 2200);
    random_source();
    compare_mix(ari_mix_s16_stereo_nearest_store,
                ari_mix_ops_m68020.mix_s16_stereo_nearest_store, steps,
                sizeof(steps) / sizeof(steps[0]), 2200);
}

/* The direct loops that scan for the meter as they go: the accumulators and
 * the position of the plain loop, and the scan's peaks, at every length
 * from 0 to 13 and at random ones. */
static void test_mix_peak(void)
{
    uint32_t round, v, i;

    random_source();
    for (round = 0; round < 300; round++)
        for (v = 0; v < 2; v++) {
            struct ari_mix_src sc, sa;
            uint32_t n = round < 14 ? round : rnd() % 2200;
            uint32_t pl = 1, pr = 2, ql = 3, qr = 4;
            int ok = 1;

            sc.data = sa.data = srcdata;
            sc.pos = sa.pos = (rnd() % 40) << 16 | (rnd() % 65536);
            sc.step = sa.step = 0x10000;
            sc.gain_l = sa.gain_l = gain();
            sc.gain_r = sa.gain_r = gain();
            for (i = 0; i < 2 * 2200 + 16; i++)
                macc_c[i] = macc_a[i] = sample();
            ari_peak_s16_stereo(srcdata + (sc.pos >> 16) * 2, n, &pl, &pr);
            if (v) {
                ari_mix_s16_stereo_store(macc_c + 4, &sc, n);
                ari_mix_ops_m68020.mix_s16_stereo_store_peak(macc_a + 4, &sa, n, &ql, &qr);
            } else {
                ari_mix_s16_stereo(macc_c + 4, &sc, n);
                ari_mix_ops_m68020.mix_s16_stereo_peak(macc_a + 4, &sa, n, &ql, &qr);
            }
            for (i = 0; i < 2 * 2200 + 16; i++)
                if (macc_c[i] != macc_a[i])
                    ok = 0;
            CHECK(ok && sc.pos == sa.pos);
            CHECK(pl == ql && pr == qr);
        }
}

/* The nearest-frame loops are four frames a turn and then the frames over:
 * every length from 0 to 13 at each step, add and store. */
static void test_mix_nearest_counts(void)
{
    static const uint32_t steps[] = { 0x10000, 0x8000, 0x1, 0xffff, 0x10001, 0x23456, 0x180000,
                                      0x180001, 0 };
    uint32_t si, n, i, v;

    random_source();
    for (si = 0; si < sizeof(steps) / sizeof(steps[0]); si++)
        for (n = 0; n <= 13; n++)
            for (v = 0; v < 2; v++) {
                struct ari_mix_src sc, sa;
                int ok = 1;

                sc.data = sa.data = srcdata;
                sc.pos = sa.pos = (rnd() % 40) << 16 | (rnd() % 65536);
                sc.step = sa.step = steps[si];
                sc.gain_l = sa.gain_l = gain();
                sc.gain_r = sa.gain_r = gain();
                for (i = 0; i < 2 * 2200 + 16; i++)
                    macc_c[i] = macc_a[i] = sample();
                if (v) {
                    ari_mix_s16_stereo_nearest_store(macc_c + 4, &sc, n);
                    ari_mix_ops_m68020.mix_s16_stereo_nearest_store(macc_a + 4, &sa, n);
                } else {
                    ari_mix_s16_stereo_nearest(macc_c + 4, &sc, n);
                    ari_mix_ops_m68020.mix_s16_stereo_nearest(macc_a + 4, &sa, n);
                }
                for (i = 0; i < 2 * 2200 + 16; i++)
                    if (macc_c[i] != macc_a[i])
                        ok = 0;
                CHECK(ok && sc.pos == sa.pos);
            }
}

/* Blocks longer than one call to the linear assembler takes (2,048 frames),
 * at steps small and large, and steps past what it takes (the C then runs):
 * the position across the pieces, and every accumulator, are the C's. */
#define LONG_SRC 70000
static int16_t long_src[2 * LONG_SRC];
static int32_t long_c[2 * 6000], long_a[2 * 6000];

/* The loops for mono and 8-bit sources (the same random source, read as
 * what each takes): against the C, at the stereo loops' steps and lengths,
 * and at every length from 0 to 13 (four frames a turn and the frames over,
 * or one at a time). */
#define OTHER(name, stepped) { ari_##name, offsetof(struct ari_mix_ops, name), stepped }
static const struct other_loop {
    mixfn c;
    size_t field;               /* the same loop in a table */
    int stepped;
} other_loops[] = {             /* each loop and its store form */
    OTHER(mix_s16_mono, 0), OTHER(mix_s16_mono_store, 0),
    OTHER(mix_s8_stereo, 0), OTHER(mix_s8_stereo_store, 0),
    OTHER(mix_s8_mono, 0), OTHER(mix_s8_mono_store, 0),
    OTHER(mix_s16_mono_linear, 1), OTHER(mix_s16_mono_linear_store, 1),
    OTHER(mix_s8_stereo_linear, 1), OTHER(mix_s8_stereo_linear_store, 1),
    OTHER(mix_s8_mono_linear, 1), OTHER(mix_s8_mono_linear_store, 1),
    OTHER(mix_s16_mono_nearest, 1), OTHER(mix_s16_mono_nearest_store, 1),
    OTHER(mix_s8_stereo_nearest, 1), OTHER(mix_s8_stereo_nearest_store, 1),
    OTHER(mix_s8_mono_nearest, 1), OTHER(mix_s8_mono_nearest_store, 1),
};
#define NOTHER (sizeof(other_loops) / sizeof(other_loops[0]))

static mixfn other_asm(uint32_t k)
{
    return *(const mixfn *)((const char *)&ari_mix_ops_m68020 + other_loops[k].field);
}

static void test_mix_other_sources(void)
{
    static const uint32_t direct[] = { 0x10000 };
    static const uint32_t steps[] = { 0x10000, 0x8000, 0x1, 0xffff, 0x10001, 0x20000, 0x23456,
                                      0x18000, 0x7fff, 0x100000, 0x17ffff, 0x180000, 0x180001,
                                      0x2000000, 0xff00, 0x1234, 0x54321 };
    static const uint32_t few[] = { 0x10000, 0x8000, 0xffff, 0x10001, 0x23456, 0x1c71, 0x180000,
                                    0x17ffff, 0 };  /* all steps the assembler takes */
    uint32_t k, n, si, i;

    for (k = 0; k < NOTHER; k++) {
        random_source();
        if (other_loops[k].stepped)
            compare_mix(other_loops[k].c, other_asm(k), steps, sizeof(steps) / sizeof(steps[0]),
                        2200);
        else
            compare_mix(other_loops[k].c, other_asm(k), direct, 1, 2200);
        for (n = 0; n <= 13; n++)
            for (si = 0; si < (other_loops[k].stepped ? sizeof(few) / sizeof(few[0]) : 1); si++) {
                struct ari_mix_src sc, sa;
                int ok = 1;

                sc.data = sa.data = srcdata;
                sc.pos = sa.pos = (rnd() % 40) << 16 | (rnd() % 65536);
                sc.step = sa.step = other_loops[k].stepped ? few[si] : 0x10000;
                sc.gain_l = sa.gain_l = gain();
                sc.gain_r = sa.gain_r = gain();
                for (i = 0; i < 2 * 2200 + 16; i++)
                    macc_c[i] = macc_a[i] = sample();
                other_loops[k].c(macc_c + 4, &sc, n);
                other_asm(k)(macc_a + 4, &sa, n);
                for (i = 0; i < 2 * 2200 + 16; i++)
                    if (macc_c[i] != macc_a[i])
                        ok = 0;
                CHECK(ok && sc.pos == sa.pos);
            }
    }
}

/* The same loops past one call to the assembler: 65,600 frames for the
 * direct ones (pieces of 65,535), and the stepped ones in pieces of 2,048
 * with the position carried from each to the next. */
static int32_t huge_c[2 * 65600], huge_a[2 * 65600];

static void test_mix_other_long(void)
{
    static const struct { uint32_t step, n; } cases[] = {
        { 0x8000, 5000 }, { 0xffff, 4500 }, { 0x10001, 4500 }, { 0x180000, 2700 },
        { 0x180001, 2000 }, { 0x23456, 5000 }, { 1, 5999 },
    };
    uint32_t k, ci, i;

    for (i = 0; i < 2 * LONG_SRC; i++)
        long_src[i] = (int16_t)rnd();
    for (k = 0; k < NOTHER; k++) {
        uint32_t ncases = other_loops[k].stepped ? sizeof(cases) / sizeof(cases[0]) : 1;

        for (ci = 0; ci < ncases; ci++) {
            struct ari_mix_src sc, sa;
            uint32_t n = other_loops[k].stepped ? cases[ci].n : 65600;
            int ok = 1;

            sc.data = sa.data = long_src;
            sc.pos = sa.pos = (rnd() % 50) << 16 | (rnd() % 65536);
            sc.step = sa.step = other_loops[k].stepped ? cases[ci].step : 0x10000;
            sc.gain_l = sa.gain_l = gain();
            sc.gain_r = sa.gain_r = gain();
            for (i = 0; i < 2 * n; i++)
                huge_c[i] = huge_a[i] = sample();
            other_loops[k].c(huge_c, &sc, n);
            other_asm(k)(huge_a, &sa, n);
            for (i = 0; i < 2 * n; i++)
                if (huge_c[i] != huge_a[i])
                    ok = 0;
            CHECK(ok && sc.pos == sa.pos);
        }
    }
}

static void test_mix_long_blocks(void)
{
    static const struct { uint32_t step, n; } cases[] = {
        { 0x10000, 5000 }, { 0x8000, 5000 }, { 0xffff, 4500 }, { 0x10001, 4500 },
        { 0x180000, 2700 },          /* the largest the assembler takes */
        { 0x180001, 2000 },          /* the C fallback */
        { 0x1000000, 5 },            /* and far past it */
        { 0x23456, 5000 }, { 1, 5999 }, { 0, 4100 },
    };
    uint32_t ci, i;

    for (i = 0; i < 2 * LONG_SRC; i++)
        long_src[i] = (int16_t)rnd();
    for (ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ci++) {
        struct ari_mix_src sc, sa;
        int ok = 1;

        sc.data = sa.data = long_src;
        sc.pos = sa.pos = (rnd() % 50) << 16 | (rnd() % 65536);
        sc.step = sa.step = cases[ci].step;
        sc.gain_l = sa.gain_l = gain();
        sc.gain_r = sa.gain_r = gain();
        if ((uint64_t)cases[ci].step * cases[ci].n / 65536 + 200 > LONG_SRC)
            continue;
        for (i = 0; i < 2 * 6000; i++)
            long_c[i] = long_a[i] = sample();
        ari_mix_s16_stereo_linear(long_c, &sc, cases[ci].n);
        ari_mix_ops_m68020.mix_s16_stereo_linear(long_a, &sa, cases[ci].n);
        for (i = 0; i < 2 * 6000; i++)
            if (long_c[i] != long_a[i])
                ok = 0;
        CHECK(ok);
        CHECK(sc.pos == sa.pos);

        /* The nearest-frame loops go in the same pieces. */
        sc.pos = sa.pos = (rnd() % 50) << 16 | (rnd() % 65536);
        ok = 1;
        ari_mix_s16_stereo_nearest(long_c, &sc, cases[ci].n);
        ari_mix_ops_m68020.mix_s16_stereo_nearest(long_a, &sa, cases[ci].n);
        CHECK(sc.pos == sa.pos);
        sc.pos = sa.pos = (rnd() % 50) << 16 | (rnd() % 65536);    /* from the start again */
        ari_mix_s16_stereo_nearest_store(long_c, &sc, cases[ci].n / 2);
        ari_mix_ops_m68020.mix_s16_stereo_nearest_store(long_a, &sa, cases[ci].n / 2);
        for (i = 0; i < 2 * 6000; i++)
            if (long_c[i] != long_a[i])
                ok = 0;
        CHECK(ok);
        CHECK(sc.pos == sa.pos);
    }
}

/* A block longer than the 65,535 frames one call takes goes in pieces. */
static int32_t big_acc[2 * 65600];
static int16_t big_c16[2 * 65600], big_a16[2 * 65600];
static int8_t big_c8l[65600], big_c8r[65600], big_a8l[65600], big_a8r[65600];
static int8_t big_cll[65600], big_clr[65600], big_all[65600], big_alr[65600];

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

    /* The 16-bit stage with the meter's scan, the same block. */
    {
        uint32_t pl = 1, pr = 2, ql = 3, qr = 4;
        int okp = 1;

        ari_peak_acc(big_acc, n, &pl, &pr);
        ari_mix_ops_m68020.out_s16_peak(big_a16, big_acc, n, &ql, &qr);
        for (i = 0; i < 2 * n; i++)
            if (big_c16[i] != big_a16[i])
                okp = 0;
        CHECK(okp && pl == ql && pr == qr);
    }

    /* Dither past the chunk: the state carries over from one piece to the next. */
    {
        uint32_t dc = 0x1234abcd, da = 0x1234abcd;
        int okd = 1;

        ari_out_s8(big_c8l, big_c8r, big_acc, n, &dc);
        ari_mix_ops_m68020.out_s8(big_a8l, big_a8r, big_acc, n, &da);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_c8r[i] != big_a8r[i])
                okd = 0;
        CHECK(okd && dc == da);
    }

    /* Paula 14-bit past the 65,535-frame chunk, plain and calibrated; the
     * planes are the s8 buffers (high) and four more (low). */
    {
        int okp = 1, okc = 1;

        for (i = 0; i < 65536; i++) {
            cal_l[i] = (uint16_t)rnd();
            cal_r[i] = (uint16_t)rnd();
        }
        ari_out_paula14(big_c8l, big_cll, big_c8r, big_clr, big_acc, n);
        ari_mix_ops_m68020.out_paula14(big_a8l, big_all, big_a8r, big_alr, big_acc, n);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_cll[i] != big_all[i] ||
                big_c8r[i] != big_a8r[i] || big_clr[i] != big_alr[i])
                okp = 0;
        ari_out_paula14_cal(big_c8l, big_cll, big_c8r, big_clr, big_acc, n, cal_l, cal_r);
        ari_mix_ops_m68020.out_paula14_cal(big_a8l, big_all, big_a8r, big_alr, big_acc, n,
                                           cal_l, cal_r);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_cll[i] != big_all[i] ||
                big_c8r[i] != big_a8r[i] || big_clr[i] != big_alr[i])
                okc = 0;
        CHECK(okp);
        CHECK(okc);
    }

    /* The Paula stages with the meter's scan take any length in one call. */
    {
        uint32_t pl = 1, pr = 2, ql, qr, dc = 0x51ed270b, da = dc;
        int okp = 1, okc = 1, ok8p = 1, okd = 1;

        ari_peak_acc(big_acc, n, &pl, &pr);
        ql = qr = 9;
        ari_mix_ops_m68020.out_paula14_cal_peak(big_a8l, big_all, big_a8r, big_alr, big_acc, n,
                                                cal_l, cal_r, &ql, &qr);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_cll[i] != big_all[i] ||
                big_c8r[i] != big_a8r[i] || big_clr[i] != big_alr[i])
                okc = 0;
        CHECK(okc && pl == ql && pr == qr);
        ql = qr = 9;
        ari_out_paula14(big_c8l, big_cll, big_c8r, big_clr, big_acc, n);
        ari_mix_ops_m68020.out_paula14_peak(big_a8l, big_all, big_a8r, big_alr, big_acc, n, &ql,
                                            &qr);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_cll[i] != big_all[i] ||
                big_c8r[i] != big_a8r[i] || big_clr[i] != big_alr[i])
                okp = 0;
        CHECK(okp && pl == ql && pr == qr);
        ql = qr = 9;
        ari_out_s8(big_c8l, big_c8r, big_acc, n, NULL);
        ari_mix_ops_m68020.out_s8_peak(big_a8l, big_a8r, big_acc, n, NULL, &ql, &qr);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_c8r[i] != big_a8r[i])
                ok8p = 0;
        CHECK(ok8p && pl == ql && pr == qr);
        ql = qr = 9;
        ari_out_s8(big_c8l, big_c8r, big_acc, n, &dc);
        ari_mix_ops_m68020.out_s8_peak(big_a8l, big_a8r, big_acc, n, &da, &ql, &qr);
        for (i = 0; i < n; i++)
            if (big_c8l[i] != big_a8l[i] || big_c8r[i] != big_a8r[i])
                okd = 0;
        CHECK(okd && dc == da && pl == ql && pr == qr);
    }
}

/* The direct loop with the scan, past one call to the assembler (65,532
 * frames): the scan's frames stay every fourth from the first. The source's
 * loudest samples are put only where a scan that lost step would miss them
 * or find others. */
static void test_mix_peak_long(void)
{
    struct ari_mix_src sc, sa;
    uint32_t n = 65600, i, v, pl = 1, pr = 2, ql = 3, qr = 4;
    int ok = 1;

    for (i = 0; i < 2 * LONG_SRC; i++)
        long_src[i] = (int16_t)(rnd() % 2001) - 1000;
    long_src[2 * 65536] = 30000;            /* a scanned frame, in the second piece */
    long_src[2 * 65537 + 1] = -31000;       /* not scanned */
    long_src[2 * 65596 + 1] = -29000;       /* scanned */
    ari_peak_s16_stereo(long_src, n, &pl, &pr);
    CHECK(pl == 30000 && pr == 29000);
    for (v = 0; v < 2; v++) {               /* adding, then storing */
        sc.data = sa.data = long_src;
        sc.pos = sa.pos = 0x4321;
        sc.step = sa.step = 0x10000;
        sc.gain_l = sa.gain_l = gain();
        sc.gain_r = sa.gain_r = gain();
        for (i = 0; i < 2 * n; i++)
            huge_c[i] = huge_a[i] = sample();
        ql = 3;
        qr = 4;
        if (v) {
            ari_mix_s16_stereo_store(huge_c, &sc, n);
            ari_mix_ops_m68020.mix_s16_stereo_store_peak(huge_a, &sa, n, &ql, &qr);
        } else {
            ari_mix_s16_stereo(huge_c, &sc, n);
            ari_mix_ops_m68020.mix_s16_stereo_peak(huge_a, &sa, n, &ql, &qr);
        }
        for (i = 0; i < 2 * n; i++)
            if (huge_c[i] != huge_a[i])
                ok = 0;
        CHECK(ok && sc.pos == sa.pos);
        CHECK(pl == ql && pr == qr);
    }
}

int main(void)
{
    test_table();
    test_long();
    test_mix_s16_stereo();
    test_mix_s16_stereo_linear();
    test_mix_nearest_counts();
    test_mix_other_sources();
    test_mix_other_long();
    test_mix_peak();
    test_mix_peak_long();
    test_mix_long_blocks();
    test_peaks();
    test_out_s16();
    test_out_s8();
    test_out_one_clip();
    test_out_s8_dither();
    test_out_s8_dither_clamps();
    test_out_paula14();
    return TEST_RESULT();
}
