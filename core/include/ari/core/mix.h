/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_MIX_H
#define ARI_CORE_MIX_H

/* Mixer inner loops.
 *
 * Streams are mixed into an interleaved stereo accumulator of int32_t, at
 * ARI_MIX_SHIFT bits above 16-bit sample scale. A full-scale 16-bit sample at
 * unity gain is 2^27, so the accumulator holds sixteen such streams before it
 * can overflow. Output stages shift back down and clip.
 *
 * Arithmetic is limited to 16x16->32 multiplies (the dither generator uses
 * only shifts and xors), so it maps onto muls.w on any 68k and
 * avoids the 64-bit forms the 68060 lacks. Right shifts of negative values
 * are assumed to be arithmetic, as they are with GCC on every target.
 *
 * The results are bit-exact across hosts; tests/gen_vectors.py is an
 * independent model of the same arithmetic. */

#include <stdint.h>

#define ARI_MIX_SHIFT 12
#define ARI_MIX_UNITY (1 << ARI_MIX_SHIFT)  /* gain is Q12: 4096 = 1.0, max ~8.0 */

struct ari_mix_src {
    const void *data;   /* interleaved samples: int16_t or int8_t, mono or stereo */
    uint32_t pos;       /* read position in frames, 16.16 fixed point */
    uint32_t step;      /* source frames per output frame, 16.16; linear loops only */
    int16_t gain_l;     /* Q12 */
    int16_t gain_r;     /* Q12; for mono sources, the gain into the right channel */
};

/* Frames a linear-resampling loop reads to produce n output frames from
 * src->pos, including the extra frame that interpolation looks ahead to. */
uint32_t ari_mix_frames_needed(const struct ari_mix_src *src, uint32_t n);

/* Direct loops: source rate equals output rate. Read frames pos>>16 onward
 * and advance pos by n frames. The fractional part of pos is ignored. */
void ari_mix_s16_stereo(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono(int32_t *acc, struct ari_mix_src *src, uint32_t n);

/* Linear-interpolation loops: advance pos by step per output frame. */
void ari_mix_s16_stereo_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n);

/* Nearest-sample resampling with the same 16.16 indexing as the linear loops,
 * for the overload policy. They read one frame fewer than the linear loops:
 * ari_mix_frames_needed_nearest() frames. */
uint32_t ari_mix_frames_needed_nearest(const struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_stereo_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono_nearest(int32_t *acc, struct ari_mix_src *src, uint32_t n);

/* Output stages. All read n stereo frames from acc. */

/* Interleaved 16-bit stereo. */
void ari_out_s16(int16_t *dst, const int32_t *acc, uint32_t n);

/* Planar 8-bit, one buffer per channel (Paula). With dither non-null, adds
 * TPDF dither of +-1 8-bit LSB from the generator state *dither; with
 * dither null, truncates. */
void ari_out_s8(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                uint32_t *dither);

/* Paula 14-bit: per channel a coarse byte (played at volume 64) and a fine
 * byte (volume 1) holding the next 6 bits. No calibration table. */
void ari_out_paula14(int8_t *left_hi, int8_t *left_lo,
                     int8_t *right_hi, int8_t *right_lo,
                     const int32_t *acc, uint32_t n);

/* The same through calibration tables (ari_paula_cal_table()), one per
 * side; they may be the same table. */
void ari_out_paula14_cal(int8_t *left_hi, int8_t *left_lo,
                         int8_t *right_hi, int8_t *right_lo,
                         const int32_t *acc, uint32_t n,
                         const uint16_t *cal_left, const uint16_t *cal_right);

/* The loops behind a table, so CPU-specific variants can replace them. */
struct ari_mix_ops {
    uint16_t version;
    void (*mix_s16_stereo)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_mono)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_stereo_linear)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_mono_linear)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo_linear)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono_linear)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*out_s16)(int16_t *, const int32_t *, uint32_t);
    void (*out_s8)(int8_t *, int8_t *, const int32_t *, uint32_t, uint32_t *);
    void (*out_paula14)(int8_t *, int8_t *, int8_t *, int8_t *,
                        const int32_t *, uint32_t);
    /* Version 2 */
    void (*mix_s16_stereo_nearest)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_mono_nearest)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo_nearest)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono_nearest)(int32_t *, struct ari_mix_src *, uint32_t);
    /* Version 3 */
    void (*out_paula14_cal)(int8_t *, int8_t *, int8_t *, int8_t *,
                            const int32_t *, uint32_t, const uint16_t *,
                            const uint16_t *);
    /* Version 4: the meters. Peak per channel of every ARI_METER_STRIDE-th
     * frame, as |x >> ARI_MIX_SHIFT| of the accumulator, and |x| of 16-bit
     * stereo source frames; *pl and *pr are set (not maximised). */
    void (*peak_acc)(const int32_t *, uint32_t, uint32_t *, uint32_t *);
    void (*peak_s16_stereo)(const int16_t *, uint32_t, uint32_t *, uint32_t *);
    /* Version 5: the 16-bit stereo direct and linear loops that store into
     * the accumulator instead of adding to it, for the first stream of a
     * pass when it fills the whole of it (the clear is then not needed). */
    void (*mix_s16_stereo_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_stereo_linear_store)(int32_t *, struct ari_mix_src *, uint32_t);
    /* Version 6: the same for the nearest-frame loop. */
    void (*mix_s16_stereo_nearest_store)(int32_t *, struct ari_mix_src *, uint32_t);
    /* Version 7: a loop and its meter scan in one walk over the data, with
     * the scan's own results (peak_acc's for the output stage, and
     * peak_s16_stereo's over the n frames mixed for the direct loops). Any
     * may be NULL: the engine then calls the two separately. */
    void (*out_s16_peak)(int16_t *, const int32_t *, uint32_t, uint32_t *, uint32_t *);
    void (*mix_s16_stereo_peak)(int32_t *, struct ari_mix_src *, uint32_t, uint32_t *,
                                uint32_t *);
    void (*mix_s16_stereo_store_peak)(int32_t *, struct ari_mix_src *, uint32_t, uint32_t *,
                                      uint32_t *);
    /* Version 8: the same for the Paula stages (the arguments of the stage,
     * then the two peaks). */
    void (*out_s8_peak)(int8_t *, int8_t *, const int32_t *, uint32_t, uint32_t *, uint32_t *,
                        uint32_t *);
    void (*out_paula14_peak)(int8_t *, int8_t *, int8_t *, int8_t *, const int32_t *, uint32_t,
                             uint32_t *, uint32_t *);
    void (*out_paula14_cal_peak)(int8_t *, int8_t *, int8_t *, int8_t *, const int32_t *,
                                 uint32_t, const uint16_t *, const uint16_t *, uint32_t *,
                                 uint32_t *);
    /* Version 9: store forms of the other nine loops, for the channel
     * mixer's first voice of a block (chmix.h). Any may be NULL. */
    void (*mix_s16_mono_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_mono_linear_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo_linear_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono_linear_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s16_mono_nearest_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_stereo_nearest_store)(int32_t *, struct ari_mix_src *, uint32_t);
    void (*mix_s8_mono_nearest_store)(int32_t *, struct ari_mix_src *, uint32_t);
};

#define ARI_METER_STRIDE 4

#define ARI_MIX_OPS_VERSION 9

void ari_mix_s16_stereo_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_stereo_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_stereo_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono_linear_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s16_mono_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_stereo_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_mix_s8_mono_nearest_store(int32_t *acc, struct ari_mix_src *src, uint32_t n);
void ari_out_s16_peak(int16_t *dst, const int32_t *acc, uint32_t n, uint32_t *pl, uint32_t *pr);
void ari_out_s8_peak(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                     uint32_t *dither, uint32_t *pl, uint32_t *pr);
void ari_out_paula14_peak(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi, int8_t *right_lo,
                          const int32_t *acc, uint32_t n, uint32_t *pl, uint32_t *pr);
void ari_out_paula14_cal_peak(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                              int8_t *right_lo, const int32_t *acc, uint32_t n,
                              const uint16_t *cal_left, const uint16_t *cal_right, uint32_t *pl,
                              uint32_t *pr);
void ari_mix_s16_stereo_peak(int32_t *acc, struct ari_mix_src *src, uint32_t n, uint32_t *pl,
                             uint32_t *pr);
void ari_mix_s16_stereo_store_peak(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                                   uint32_t *pl, uint32_t *pr);
void ari_peak_acc(const int32_t *acc, uint32_t frames, uint32_t *pl, uint32_t *pr);
void ari_peak_s16_stereo(const int16_t *p, uint32_t frames, uint32_t *pl, uint32_t *pr);

/* The portable C implementation. */
extern const struct ari_mix_ops ari_mix_ops_c;

#ifdef __m68k__
/* 68020 assembler where it is faster (core/src/mix_m68020.c), the C
 * routines elsewhere; bit-identical to ari_mix_ops_c. */
extern const struct ari_mix_ops ari_mix_ops_m68020;
#define ARI_MIX_OPS_BEST (&ari_mix_ops_m68020)
#else
#define ARI_MIX_OPS_BEST (&ari_mix_ops_c)
#endif

#endif
