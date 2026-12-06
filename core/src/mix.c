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

void ari_out_s16(int16_t *dst, const int32_t *acc, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n * 2; i++)
        dst[i] = ari_clip16(acc[i] >> ARI_MIX_SHIFT);
}

/* One step of a 32-bit LCG (Numerical Recipes constants); its top two bytes
 * give two independent uniform values for TPDF dither. */
static inline int32_t tpdf(uint32_t *state)
{
    uint32_t s = *state * 1664525u + 1013904223u;

    *state = s;
    return (int32_t)(s >> 24) - (int32_t)((s >> 16) & 0xff);
}

static inline int8_t to_s8(int32_t acc, uint32_t *dither)
{
    int32_t s = acc >> ARI_MIX_SHIFT;

    if (dither)
        s += tpdf(dither);
    return (int8_t)(ari_clip16(s) >> 8);
}

void ari_out_s8(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                uint32_t *dither)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        left[i] = to_s8(acc[0], dither);
        right[i] = to_s8(acc[1], dither);
        acc += 2;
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
};
