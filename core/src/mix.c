/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/clip.h>
#include <ari/core/mix.h>

/* 16x16->32 signed multiply; the casts keep GCC on muls.w. */
static inline int32_t mul16(int16_t a, int16_t b)
{
    return (int32_t)a * (int32_t)b;
}

/* Interpolate between a and b at a 16-bit fraction. The difference is halved
 * and the fraction cut to 15 bits so both fit one 16x16 multiply; the result
 * always lies between a and b. */
static inline int16_t lerp16(int16_t a, int16_t b, uint32_t pos)
{
    int16_t diff = (int16_t)(((int32_t)b - a) >> 1);
    int16_t frac = (int16_t)((pos & 0xffff) >> 1);

    return (int16_t)(a + (mul16(diff, frac) >> 14));
}

static inline int16_t s8_to_s16(int8_t s)
{
    return (int16_t)(s * 256);
}

uint32_t ari_mix_frames_needed(const struct ari_mix_src *src, uint32_t n)
{
    if (n == 0)
        return 0;
    return ((src->pos + src->step * (n - 1)) >> 16) - (src->pos >> 16) + 2;
}

void ari_mix_s16_stereo(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16) * 2;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        acc[0] += mul16(in[0], gl);
        acc[1] += mul16(in[1], gr);
        acc += 2;
        in += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s16_stereo_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16) * 2;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        acc[0] = mul16(in[0], gl);
        acc[1] = mul16(in[1], gr);
        acc += 2;
        in += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s16_mono(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16);
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = *in++;

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s8_stereo(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *in = (const int8_t *)src->data + (src->pos >> 16) * 2;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        acc[0] += mul16(s8_to_s16(in[0]), gl);
        acc[1] += mul16(s8_to_s16(in[1]), gr);
        acc += 2;
        in += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s8_mono(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *in = (const int8_t *)src->data + (src->pos >> 16);
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = s8_to_s16(*in++);

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
    }
    src->pos += n << 16;
}

/* The linear loops index from the frame at the start of the call, so pos
 * can run up to 65535 frames past it before the relative index wraps. */

void ari_mix_s16_stereo_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16) * 2;

        acc[0] += mul16(lerp16(in[0], in[2], pos), gl);
        acc[1] += mul16(lerp16(in[1], in[3], pos), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s16_stereo_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16) * 2;

        acc[0] = mul16(lerp16(in[0], in[2], pos), gl);
        acc[1] = mul16(lerp16(in[1], in[3], pos), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s16_mono_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16);
        int16_t s = lerp16(in[0], in[1], pos);

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_stereo_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16) * 2;

        acc[0] += mul16(lerp16(s8_to_s16(in[0]), s8_to_s16(in[2]), pos), gl);
        acc[1] += mul16(lerp16(s8_to_s16(in[1]), s8_to_s16(in[3]), pos), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_mono_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16);
        int16_t s = lerp16(s8_to_s16(in[0]), s8_to_s16(in[1]), pos);

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

/* Nearest-sample resampling: the cheap fallback the overload policy switches
 * to. Same indexing as the linear loops, no interpolation, so only frames up
 * to the last one indexed are read. */

uint32_t ari_mix_frames_needed_nearest(const struct ari_mix_src *src, uint32_t n)
{
    if (n == 0)
        return 0;
    return ((src->pos + src->step * (n - 1)) >> 16) - (src->pos >> 16) + 1;
}

void ari_mix_s16_stereo_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16) * 2;

        acc[0] += mul16(in[0], gl);
        acc[1] += mul16(in[1], gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s16_stereo_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16) * 2;

        acc[0] = mul16(in[0], gl);
        acc[1] = mul16(in[1], gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s16_mono_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = base[pos >> 16];

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_stereo_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16) * 2;

        acc[0] += mul16(s8_to_s16(in[0]), gl);
        acc[1] += mul16(s8_to_s16(in[1]), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_mono_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = s8_to_s16(base[pos >> 16]);

        acc[0] += mul16(s, gl);
        acc[1] += mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

/* The store forms of the mono and 8-bit loops: the same frames, written
 * over what the accumulator held. */
void ari_mix_s16_mono_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16);
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = *in++;

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s8_stereo_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *in = (const int8_t *)src->data + (src->pos >> 16) * 2;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        acc[0] = mul16(s8_to_s16(in[0]), gl);
        acc[1] = mul16(s8_to_s16(in[1]), gr);
        acc += 2;
        in += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s8_mono_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *in = (const int8_t *)src->data + (src->pos >> 16);
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = s8_to_s16(*in++);

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
    }
    src->pos += n << 16;
}

void ari_mix_s16_mono_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int16_t *in = base + (pos >> 16);
        int16_t s = lerp16(in[0], in[1], pos);

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_stereo_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16) * 2;

        acc[0] = mul16(lerp16(s8_to_s16(in[0]), s8_to_s16(in[2]), pos), gl);
        acc[1] = mul16(lerp16(s8_to_s16(in[1]), s8_to_s16(in[3]), pos), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_mono_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16);
        int16_t s = lerp16(s8_to_s16(in[0]), s8_to_s16(in[1]), pos);

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s16_mono_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = base[pos >> 16];

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_stereo_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16) * 2;
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        const int8_t *in = base + (pos >> 16) * 2;

        acc[0] = mul16(s8_to_s16(in[0]), gl);
        acc[1] = mul16(s8_to_s16(in[1]), gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_mix_s8_mono_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    const int8_t *base = (const int8_t *)src->data + (src->pos >> 16);
    uint32_t pos = src->pos & 0xffff, step = src->step;
    int16_t gl = src->gain_l, gr = src->gain_r;
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t s = s8_to_s16(base[pos >> 16]);

        acc[0] = mul16(s, gl);
        acc[1] = mul16(s, gr);
        acc += 2;
        pos += step;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + pos;
}

void ari_out_s16(int16_t *dst, const int32_t *acc, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n * 2; i++)
        dst[i] = ari_clip16(acc[i] >> ARI_MIX_SHIFT);
}

static inline int8_t to_s8(int32_t s)
{
    return (int8_t)(ari_clip16(s) >> 8);
}

/* TPDF dither from one xorshift32 step per frame (shifts and xors, no
 * multiply): the left channel's noise is byte 3 minus byte 2, the right's
 * byte 1 minus byte 0. The state must not be 0. */
void ari_out_s8(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                uint32_t *dither)
{
    uint32_t i;

    if (dither) {
        uint32_t x = *dither;

        for (i = 0; i < n; i++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            left[i] = to_s8((acc[0] >> ARI_MIX_SHIFT) +
                            (int32_t)(x >> 24) - (int32_t)(x >> 16 & 0xff));
            right[i] = to_s8((acc[1] >> ARI_MIX_SHIFT) +
                             (int32_t)(x >> 8 & 0xff) - (int32_t)(x & 0xff));
            acc += 2;
        }
        *dither = x;
    } else {
        for (i = 0; i < n; i++) {
            left[i] = to_s8(acc[0] >> ARI_MIX_SHIFT);
            right[i] = to_s8(acc[1] >> ARI_MIX_SHIFT);
            acc += 2;
        }
    }
}

void ari_out_paula14(int8_t *left_hi, int8_t *left_lo,
                     int8_t *right_hi, int8_t *right_lo,
                     const int32_t *acc, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        int16_t l = ari_clip16(acc[0] >> ARI_MIX_SHIFT);
        int16_t r = ari_clip16(acc[1] >> ARI_MIX_SHIFT);

        left_hi[i] = (int8_t)(l >> 8);
        left_lo[i] = (int8_t)((l >> 2) & 0x3f);
        right_hi[i] = (int8_t)(r >> 8);
        right_lo[i] = (int8_t)((r >> 2) & 0x3f);
        acc += 2;
    }
}

void ari_out_paula14_cal(int8_t *left_hi, int8_t *left_lo,
                         int8_t *right_hi, int8_t *right_lo,
                         const int32_t *acc, uint32_t n,
                         const uint16_t *cal_left, const uint16_t *cal_right)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        uint16_t l = cal_left[(uint16_t)ari_clip16(acc[0] >> ARI_MIX_SHIFT)];
        uint16_t r = cal_right[(uint16_t)ari_clip16(acc[1] >> ARI_MIX_SHIFT)];

        left_hi[i] = (int8_t)(l >> 8);
        left_lo[i] = (int8_t)l;
        right_hi[i] = (int8_t)(r >> 8);
        right_lo[i] = (int8_t)r;
        acc += 2;
    }
}

void ari_peak_acc(const int32_t *acc, uint32_t frames, uint32_t *pl, uint32_t *pr)
{
    uint32_t l = 0, r = 0, i;

    for (i = 0; i < frames; i += ARI_METER_STRIDE) {
        int32_t a = acc[2 * i] >> ARI_MIX_SHIFT, b = acc[2 * i + 1] >> ARI_MIX_SHIFT;
        uint32_t al = (uint32_t)(a < 0 ? -a : a), ar = (uint32_t)(b < 0 ? -b : b);

        if (al > l)
            l = al;
        if (ar > r)
            r = ar;
    }
    *pl = l;
    *pr = r;
}

void ari_peak_s16_stereo(const int16_t *p, uint32_t frames, uint32_t *pl, uint32_t *pr)
{
    uint32_t l = 0, r = 0, i, a;

    for (i = 0; i < frames; i += ARI_METER_STRIDE) {
        a = (uint32_t)(p[2 * i] < 0 ? -p[2 * i] : p[2 * i]);
        if (a > l)
            l = a;
        a = (uint32_t)(p[2 * i + 1] < 0 ? -p[2 * i + 1] : p[2 * i + 1]);
        if (a > r)
            r = a;
    }
    *pl = l;
    *pr = r;
}

/* The loops with their meter scans: here simply one after the other. */
void ari_out_s16_peak(int16_t *dst, const int32_t *acc, uint32_t n, uint32_t *pl, uint32_t *pr)
{
    ari_peak_acc(acc, n, pl, pr);
    ari_out_s16(dst, acc, n);
}

void ari_out_s8_peak(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                     uint32_t *dither, uint32_t *pl, uint32_t *pr)
{
    ari_peak_acc(acc, n, pl, pr);
    ari_out_s8(left, right, acc, n, dither);
}

void ari_out_paula14_peak(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi, int8_t *right_lo,
                          const int32_t *acc, uint32_t n, uint32_t *pl, uint32_t *pr)
{
    ari_peak_acc(acc, n, pl, pr);
    ari_out_paula14(left_hi, left_lo, right_hi, right_lo, acc, n);
}

void ari_out_paula14_cal_peak(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                              int8_t *right_lo, const int32_t *acc, uint32_t n,
                              const uint16_t *cal_left, const uint16_t *cal_right, uint32_t *pl,
                              uint32_t *pr)
{
    ari_peak_acc(acc, n, pl, pr);
    ari_out_paula14_cal(left_hi, left_lo, right_hi, right_lo, acc, n, cal_left, cal_right);
}

void ari_mix_s16_stereo_peak(int32_t *acc, struct ari_mix_src *src, uint32_t n, uint32_t *pl,
                             uint32_t *pr)
{
    ari_peak_s16_stereo((const int16_t *)src->data + (src->pos >> 16) * 2, n, pl, pr);
    ari_mix_s16_stereo(acc, src, n);
}

void ari_mix_s16_stereo_store_peak(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                                   uint32_t *pl, uint32_t *pr)
{
    ari_peak_s16_stereo((const int16_t *)src->data + (src->pos >> 16) * 2, n, pl, pr);
    ari_mix_s16_stereo_store(acc, src, n);
}

const struct ari_mix_ops ari_mix_ops_c = {
    ARI_MIX_OPS_VERSION,
    ari_mix_s16_stereo,
    ari_mix_s16_mono,
    ari_mix_s8_stereo,
    ari_mix_s8_mono,
    ari_mix_s16_stereo_linear,
    ari_mix_s16_mono_linear,
    ari_mix_s8_stereo_linear,
    ari_mix_s8_mono_linear,
    ari_out_s16,
    ari_out_s8,
    ari_out_paula14,
    ari_mix_s16_stereo_nearest,
    ari_mix_s16_mono_nearest,
    ari_mix_s8_stereo_nearest,
    ari_mix_s8_mono_nearest,
    ari_out_paula14_cal,
    ari_peak_acc,
    ari_peak_s16_stereo,
    ari_mix_s16_stereo_store,
    ari_mix_s16_stereo_linear_store,
    ari_mix_s16_stereo_nearest_store,
    ari_out_s16_peak,
    ari_mix_s16_stereo_peak,
    ari_mix_s16_stereo_store_peak,
    ari_out_s8_peak,
    ari_out_paula14_peak,
    ari_out_paula14_cal_peak,
    ari_mix_s16_mono_store,
    ari_mix_s8_stereo_store,
    ari_mix_s8_mono_store,
    ari_mix_s16_mono_linear_store,
    ari_mix_s8_stereo_linear_store,
    ari_mix_s8_mono_linear_store,
    ari_mix_s16_mono_nearest_store,
    ari_mix_s8_stereo_nearest_store,
    ari_mix_s8_mono_nearest_store,
};
