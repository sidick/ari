/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/mix.h>

#include "test.h"
#include "mix_vectors.h"

#define NCASES (sizeof(mix_cases) / sizeof(mix_cases[0]))

static int32_t acc[2 * 64];

static void test_mix_cases(void)
{
    unsigned c;

    for (c = 0; c < NCASES; c++) {
        const struct mix_case *mc = &mix_cases[c];
        struct ari_mix_src src;
        uint32_t i;
        int ok = 1;

        src.data = mc->is_s8 ? (const void *)vec_in_s8 : (const void *)vec_in_s16;
        src.pos = mc->pos;
        src.step = mc->step;
        src.gain_l = mc->gain_l;
        src.gain_r = mc->gain_r;

        if (mc->needed)
            CHECK((mc->nearest ? ari_mix_frames_needed_nearest(&src, mc->n)
                               : ari_mix_frames_needed(&src, mc->n)) == mc->needed);

        memset(acc, 0, sizeof(acc));
        mc->fn(acc, &src, mc->n);

        for (i = 0; i < mc->n * 2; i++) {
            if (acc[i] != mc->expect[i]) {
                fprintf(stderr, "%s: acc[%lu] = %ld, expected %ld\n", mc->name,
                        (unsigned long)i, (long)acc[i], (long)mc->expect[i]);
                ok = 0;
                break;
            }
        }
        CHECK(ok);
        CHECK(src.pos == mc->end_pos);
    }
}

/* Two sources into one accumulator add exactly. */
static void test_mix_accumulates(void)
{
    const struct mix_case *a = &mix_cases[0], *b = &mix_cases[NCASES - 1];
    struct ari_mix_src sa = { vec_in_s16, 0, 0, 0, 0 };
    struct ari_mix_src sb = { vec_in_s8, 0, 0, 0, 0 };
    uint32_t i, n = a->n < b->n ? a->n : b->n;

    sa.pos = a->pos; sa.step = a->step; sa.gain_l = a->gain_l; sa.gain_r = a->gain_r;
    sb.pos = b->pos; sb.step = b->step; sb.gain_l = b->gain_l; sb.gain_r = b->gain_r;
    CHECK(!a->is_s8 && b->is_s8);

    memset(acc, 0, sizeof(acc));
    a->fn(acc, &sa, n);
    b->fn(acc, &sb, n);
    for (i = 0; i < n * 2; i++)
        CHECK(acc[i] == a->expect[i] + b->expect[i]);
}

static void test_ops_table(void)
{
    CHECK(ari_mix_ops_c.version == ARI_MIX_OPS_VERSION);
    CHECK(ari_mix_ops_c.mix_s16_stereo == ari_mix_s16_stereo);
    CHECK(ari_mix_ops_c.mix_s8_mono_linear == ari_mix_s8_mono_linear);
    CHECK(ari_mix_ops_c.out_paula14 == ari_out_paula14);
    CHECK(ari_mix_ops_c.out_paula14_cal == ari_out_paula14_cal);
    CHECK(ari_mix_ops_c.mix_s16_stereo_nearest == ari_mix_s16_stereo_nearest);
    CHECK(ari_mix_ops_c.mix_s8_mono_nearest == ari_mix_s8_mono_nearest);
}

static void test_out_s16(void)
{
    static int16_t out[VEC_OUT_FRAMES * 2];

    ari_out_s16(out, vec_acc, VEC_OUT_FRAMES);
    CHECK(memcmp(out, vec_out_s16, sizeof(out)) == 0);
}

static void test_out_s8(void)
{
    static int8_t l[VEC_OUT_FRAMES], r[VEC_OUT_FRAMES];
    uint32_t seed = VEC_DITHER_SEED;

    ari_out_s8(l, r, vec_acc, VEC_OUT_FRAMES, NULL);
    CHECK(memcmp(l, vec_out_s8_trunc_l, sizeof(l)) == 0);
    CHECK(memcmp(r, vec_out_s8_trunc_r, sizeof(r)) == 0);

    ari_out_s8(l, r, vec_acc, VEC_OUT_FRAMES, &seed);
    CHECK(memcmp(l, vec_out_s8_dither_l, sizeof(l)) == 0);
    CHECK(memcmp(r, vec_out_s8_dither_r, sizeof(r)) == 0);
    CHECK(seed == VEC_DITHER_END);
}

static void test_out_paula14(void)
{
    static int8_t lh[VEC_OUT_FRAMES], ll[VEC_OUT_FRAMES];
    static int8_t rh[VEC_OUT_FRAMES], rl[VEC_OUT_FRAMES];

    ari_out_paula14(lh, ll, rh, rl, vec_acc, VEC_OUT_FRAMES);
    CHECK(memcmp(lh, vec_out_p14_lh, sizeof(lh)) == 0);
    CHECK(memcmp(ll, vec_out_p14_ll, sizeof(ll)) == 0);
    CHECK(memcmp(rh, vec_out_p14_rh, sizeof(rh)) == 0);
    CHECK(memcmp(rl, vec_out_p14_rl, sizeof(rl)) == 0);
}

/* The meters' scans, C against hand-worked values: every fourth frame
 * only (the loud frames here sit off the stride and must be missed), the
 * accumulator's as |x >> 12|, the source's as |x| with -32768 -> 32768. */
static void test_peaks(void)
{
    static int16_t src[2 * 13];
    static int32_t acc[2 * 13];
    uint32_t l = 99, r = 99, i;

    memset(src, 0, sizeof(src));
    memset(acc, 0, sizeof(acc));
    ari_peak_s16_stereo(src, 0, &l, &r);
    CHECK(l == 0 && r == 0);                    /* set, not maximised */
    src[2 * 0] = -32768;  src[2 * 0 + 1] = 5;   /* frame 0: looked at */
    src[2 * 4] = 100;     src[2 * 4 + 1] = -300;
    src[2 * 8] = 32767;   src[2 * 8 + 1] = -7;
    src[2 * 1] = 30000;   src[2 * 1 + 1] = 30000;   /* off the stride */
    src[2 * 12] = -1;     src[2 * 12 + 1] = 32000;  /* frame 12: looked at */
    ari_peak_s16_stereo(src, 13, &l, &r);
    CHECK(l == 32768 && r == 32000);
    ari_peak_s16_stereo(src, 12, &l, &r);       /* frame 12 is out */
    CHECK(l == 32768 && r == 300);
    ari_peak_s16_stereo(src + 2, 4, &l, &r);    /* from frame 1: looks at 1 only */
    CHECK(l == 30000 && r == 30000);

    acc[2 * 0] = 4095;    acc[2 * 0 + 1] = -1;      /* 0 and |-1| = 1 */
    acc[2 * 4] = -4096;   acc[2 * 4 + 1] = 8191;    /* 1 and 1 */
    acc[2 * 8] = -(3 << 12) - 1;                    /* >>12 = -4 */
    acc[2 * 8 + 1] = 5 << 12;
    acc[2 * 2] = 1 << 30;                           /* off the stride */
    ari_peak_acc(acc, 12, &l, &r);
    CHECK(l == 4 && r == 5);
    for (i = 0; i < 26; i++)
        acc[i] = 0;
    acc[0] = INT32_MIN;
    ari_peak_acc(acc, 1, &l, &r);
    CHECK(l == (1u << 19) && r == 0);
}

/* The same for the mono and 8-bit loops, each kind at each step it takes. */
static void test_store_other(void)
{
    typedef void (*fn)(int32_t *, struct ari_mix_src *, uint32_t);
    static const struct {
        fn add, store;
        int stepped;
    } loops[] = {
        { ari_mix_s16_mono, ari_mix_s16_mono_store, 0 },
        { ari_mix_s8_stereo, ari_mix_s8_stereo_store, 0 },
        { ari_mix_s8_mono, ari_mix_s8_mono_store, 0 },
        { ari_mix_s16_mono_linear, ari_mix_s16_mono_linear_store, 1 },
        { ari_mix_s8_stereo_linear, ari_mix_s8_stereo_linear_store, 1 },
        { ari_mix_s8_mono_linear, ari_mix_s8_mono_linear_store, 1 },
        { ari_mix_s16_mono_nearest, ari_mix_s16_mono_nearest_store, 1 },
        { ari_mix_s8_stereo_nearest, ari_mix_s8_stereo_nearest_store, 1 },
        { ari_mix_s8_mono_nearest, ari_mix_s8_mono_nearest_store, 1 },
    };
    static const uint32_t steps[] = { 0x10000, 0x8000, 0xffff, 0x10001, 0x23456, 0x180000 };
    static int16_t src[2 * 400];
    static int32_t a[2 * 300], b[2 * 300];
    uint32_t i, k, l;

    for (i = 0; i < 2 * 400; i++)
        src[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
    for (l = 0; l < sizeof(loops) / sizeof(loops[0]); l++)
        for (k = 0; k < (loops[l].stepped ? sizeof(steps) / sizeof(steps[0]) : 1); k++) {
            struct ari_mix_src sa, sb;
            uint32_t n = steps[k] > 0x20000 ? 10 : 300;
            int ok = 1;

            for (i = 0; i < 2 * 300; i++) {
                a[i] = 0x55555555 + (int32_t)i;
                b[i] = 0;
            }
            sa.data = sb.data = src;
            sa.pos = sb.pos = 0x1234;
            sa.step = sb.step = steps[k];
            sa.gain_l = sb.gain_l = 3000;
            sa.gain_r = sb.gain_r = -2500;
            loops[l].store(a, &sa, n);
            loops[l].add(b, &sb, n);
            for (i = 0; i < 2 * n; i++)
                if (a[i] != b[i])
                    ok = 0;
            for (i = 2 * n; i < 2 * 300; i++)
                if (a[i] != 0x55555555 + (int32_t)i)
                    ok = 0;
            CHECK(ok);
            CHECK(sa.pos == sb.pos);
        }
    CHECK(ari_mix_ops_c.mix_s16_mono_store == ari_mix_s16_mono_store);
    CHECK(ari_mix_ops_c.mix_s8_stereo_linear_store == ari_mix_s8_stereo_linear_store);
    CHECK(ari_mix_ops_c.mix_s8_mono_nearest_store == ari_mix_s8_mono_nearest_store);
}

/* The store loops: what the add loops give onto a cleared accumulator, and
 * the same final position, whatever was in the accumulator before. */
static void test_store(void)
{
    static int16_t src[2 * 400];
    static int32_t a[2 * 300], b[2 * 300];
    static const uint32_t steps[] = { 0x10000, 0x8000, 0xffff, 0x10001, 0x23456, 0x180000 };
    uint32_t i, k;

    for (i = 0; i < 2 * 400; i++)
        src[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
    for (k = 0; k < sizeof(steps) / sizeof(steps[0]); k++) {
        struct ari_mix_src sa, sb;
        int ok = 1;
        uint32_t n = steps[k] > 0x20000 ? 10 : 300;

        for (i = 0; i < 2 * 300; i++) {
            a[i] = 0x55555555 + (int32_t)i;     /* junk the store must overwrite */
            b[i] = 0;
        }
        sa.data = sb.data = src;
        sa.pos = sb.pos = 0x1234;
        sa.step = sb.step = steps[k];
        sa.gain_l = sb.gain_l = 3000;
        sa.gain_r = sb.gain_r = -2500;
        if (steps[k] == 0x10000) {
            ari_mix_s16_stereo_store(a, &sa, n);
            ari_mix_s16_stereo(b, &sb, n);
        } else {
            ari_mix_s16_stereo_linear_store(a, &sa, n);
            ari_mix_s16_stereo_linear(b, &sb, n);
        }
        for (i = 0; i < 2 * n; i++)
            if (a[i] != b[i])
                ok = 0;
        for (i = 2 * n; i < 2 * 300; i++)
            if (a[i] != 0x55555555 + (int32_t)i)        /* nothing past n touched */
                ok = 0;
        CHECK(ok);
        CHECK(sa.pos == sb.pos);

        /* The nearest-frame loop, at every step (1.0 too). */
        for (i = 0; i < 2 * 300; i++) {
            a[i] = 0x55555555 + (int32_t)i;
            b[i] = 0;
        }
        sa.pos = sb.pos = 0x1234;
        ok = 1;
        ari_mix_s16_stereo_nearest_store(a, &sa, n);
        ari_mix_s16_stereo_nearest(b, &sb, n);
        for (i = 0; i < 2 * n; i++)
            if (a[i] != b[i])
                ok = 0;
        for (i = 2 * n; i < 2 * 300; i++)
            if (a[i] != 0x55555555 + (int32_t)i)
                ok = 0;
        CHECK(ok);
        CHECK(sa.pos == sb.pos);
    }
}

/* The loops that scan for the meter as they go give what the loop and the
 * scan give separately, for every length from 0 to 9 and a long one. */
static void test_with_peak(void)
{
    static int16_t src[2 * 300], oa[2 * 300], ob[2 * 300];
    static int32_t a[2 * 300], b[2 * 300];
    static const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 257 };
    uint32_t i, k, v;

    for (i = 0; i < 2 * 300; i++)
        src[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
    for (k = 0; k < sizeof(lens) / sizeof(lens[0]); k++)
        for (v = 0; v < 2; v++) {
            struct ari_mix_src sa, sb;
            uint32_t n = lens[k], pl = 99, pr = 99, ql = 77, qr = 77;

            for (i = 0; i < 2 * 300; i++)
                a[i] = b[i] = (int32_t)(i * 2654435761u) >> 4;
            sa.data = sb.data = src;
            sa.pos = sb.pos = 0x31234;
            sa.step = sb.step = 0x10000;
            sa.gain_l = sb.gain_l = 3000;
            sa.gain_r = sb.gain_r = -2500;
            ari_peak_s16_stereo(src + 3 * 2, n, &ql, &qr);
            if (v) {
                ari_mix_s16_stereo_store_peak(a, &sa, n, &pl, &pr);
                ari_mix_s16_stereo_store(b, &sb, n);
            } else {
                ari_mix_s16_stereo_peak(a, &sa, n, &pl, &pr);
                ari_mix_s16_stereo(b, &sb, n);
            }
            CHECK(memcmp(a, b, sizeof(a)) == 0 && sa.pos == sb.pos);
            CHECK(pl == ql && pr == qr);

            pl = pr = 99;
            memset(oa, 0x5a, sizeof(oa));
            memset(ob, 0x5a, sizeof(ob));
            ari_peak_acc(a, n, &ql, &qr);
            ari_out_s16_peak(oa, a, n, &pl, &pr);
            ari_out_s16(ob, a, n);
            CHECK(memcmp(oa, ob, sizeof(oa)) == 0);
            CHECK(pl == ql && pr == qr);
        }
    /* The Paula stages with the scan: the stage's planes and state, the
     * scan's peaks. */
    {
        static int8_t pa[4][300], pb[4][300];
        static uint16_t cal[65536];
        uint32_t n = 257, pl, pr, ql, qr, da, db, d;

        for (i = 0; i < 65536; i++)
            cal[i] = (uint16_t)(i * 40503u + 7);
        for (i = 0; i < 2 * 300; i++)
            a[i] = (int32_t)(i * 2654435761u) >> 3;
        ari_peak_acc(a, n, &ql, &qr);
        CHECK(ql && qr);
        for (d = 0; d < 2; d++) {
            da = db = 0x12345678;
            pl = pr = 99;
            memset(pa, 0x5a, sizeof(pa));
            memset(pb, 0x5a, sizeof(pb));
            ari_out_s8_peak(pa[0], pa[1], a, n, d ? &da : NULL, &pl, &pr);
            ari_out_s8(pb[0], pb[1], a, n, d ? &db : NULL);
            CHECK(memcmp(pa, pb, sizeof(pa)) == 0 && da == db && pl == ql && pr == qr);
        }
        pl = pr = 99;
        memset(pa, 0x5a, sizeof(pa));
        memset(pb, 0x5a, sizeof(pb));
        ari_out_paula14_peak(pa[0], pa[1], pa[2], pa[3], a, n, &pl, &pr);
        ari_out_paula14(pb[0], pb[1], pb[2], pb[3], a, n);
        CHECK(memcmp(pa, pb, sizeof(pa)) == 0 && pl == ql && pr == qr);
        pl = pr = 99;
        memset(pa, 0x5a, sizeof(pa));
        memset(pb, 0x5a, sizeof(pb));
        ari_out_paula14_cal_peak(pa[0], pa[1], pa[2], pa[3], a, n, cal, cal, &pl, &pr);
        ari_out_paula14_cal(pb[0], pb[1], pb[2], pb[3], a, n, cal, cal);
        CHECK(memcmp(pa, pb, sizeof(pa)) == 0 && pl == ql && pr == qr);
    }
    CHECK(ari_mix_ops_c.out_s8_peak == ari_out_s8_peak);
    CHECK(ari_mix_ops_c.out_paula14_peak == ari_out_paula14_peak);
    CHECK(ari_mix_ops_c.out_paula14_cal_peak == ari_out_paula14_cal_peak);
    CHECK(ari_mix_ops_c.out_s16_peak == ari_out_s16_peak);
    CHECK(ari_mix_ops_c.mix_s16_stereo_peak == ari_mix_s16_stereo_peak);
    CHECK(ari_mix_ops_c.mix_s16_stereo_store_peak == ari_mix_s16_stereo_store_peak);
}

int main(void)
{
    test_store();
    test_store_other();
    test_with_peak();
    test_peaks();
    test_mix_cases();
    test_mix_accumulates();
    test_ops_table();
    test_out_s16();
    test_out_s8();
    test_out_paula14();

    if (!test_failures)
        printf("test_mix: %u mix cases, all passed\n", (unsigned)NCASES);
    return TEST_RESULT();
}
