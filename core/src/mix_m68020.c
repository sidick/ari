/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The mixer's inner loops in 68020 assembler, behind the ops table
 * (mix.h, ari_mix_ops_m68020). The minimum CPU is the 68020, so these use
 * its instructions freely, but only what the 68060 also has (no 64-bit
 * multiply or divide). Every routine here gives bit-identical results to
 * the C one it replaces (tests/test_mix_m68020.c compares them on random
 * and extreme inputs, and the golden vectors run through both tables); a
 * routine that is not here is the C one.
 *
 * Calling convention: the C ABI of m68k-amigaos-gcc, arguments on the
 * stack, d0-d1 and a0-a1 scratch, d2-d7 and a2-a6 kept.
 */

#ifdef __m68k__

#include <ari/core/mix.h>

/* The assembler stages hard-code the shift (12): ari_out_s16, ari_out_s8 and
 * the Paula stages, and the dither's word compares rely on its range. */
_Static_assert(ARI_MIX_SHIFT == 12, "the output stages in assembler assume a shift of 12");
/* The scans, alone or inside a loop, look at the first frame of every four. */
_Static_assert(ARI_METER_STRIDE == 4, "the meter scans in assembler assume a stride of 4");

/* The 16-bit stage counts its turns in a longword: any n in one call. */
void ari_out_s16_asm(int16_t *dst, const int32_t *acc, uint32_t n);
void ari_out_s16_peak_asm(int16_t *dst, const int32_t *acc, uint32_t n, uint32_t *pl,
                          uint32_t *pr);
/* n frames, 0 to 65535, and a multiple of four in every call but the last
 * (mix_direct_peak's pieces). mm: each channel's greatest and least sample
 * so far (left, then right). */
void ari_mix_s16_stereo_peak_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr,
                                 uint32_t n, int16_t *mm);
void ari_mix_s16_stereo_store_peak_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr,
                                       uint32_t n, int16_t *mm);
/* The stages with the meter's scan count in longwords: any n in one call. */
void ari_out_s8_peak_asm(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                         uint32_t *pl, uint32_t *pr);
void ari_out_paula14_peak_asm(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                              int8_t *right_lo, const int32_t *acc, uint32_t n, uint32_t *pl,
                              uint32_t *pr);
void ari_out_paula14_cal_peak_asm(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                                  int8_t *right_lo, const int32_t *acc, uint32_t n,
                                  const uint16_t *cal_left, const uint16_t *cal_right,
                                  uint32_t *pl, uint32_t *pr);
/* The rest: any n for the plain 8-bit stage and the two 14-bit ones, which
 * count turns in a longword as those above; n frames, 0 to 65535, for the
 * dithered stage and the mix loops (a longer block goes in pieces: see the
 * wrappers). */
void ari_out_s8_asm(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n);
void ari_out_s8_dither_asm(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                           uint32_t *dither);
void ari_out_paula14_asm(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi, int8_t *right_lo,
                         const int32_t *acc, uint32_t n);
void ari_out_paula14_cal_asm(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                             int8_t *right_lo, const int32_t *acc, uint32_t n,
                             const uint16_t *cal_left, const uint16_t *cal_right);
void ari_peak_acc_asm(const int32_t *acc, uint32_t frames, uint32_t *pl, uint32_t *pr);
void ari_peak_s16_stereo_asm(const int16_t *p, uint32_t frames, uint32_t *pl, uint32_t *pr);
void ari_mix_s16_stereo_store_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s16_stereo_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
/* The loops for mono and 8-bit sources (the channel mixer's, mostly): the
 * interfaces of the 16-bit stereo ones of their kind. */
void ari_mix_s16_mono_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s8_stereo_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s8_mono_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_mono_linear_asm(int32_t *acc, const void *base, uint32_t frac,
                                     uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_stereo_linear_asm(int32_t *acc, const void *base, uint32_t frac,
                                      uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_mono_linear_asm(int32_t *acc, const void *base, uint32_t frac,
                                    uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_mono_nearest_asm(int32_t *acc, const void *base, uint32_t frac,
                                      uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_stereo_nearest_asm(int32_t *acc, const void *base, uint32_t frac,
                                       uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_mono_nearest_asm(int32_t *acc, const void *base, uint32_t frac,
                                     uint32_t step, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s16_mono_store_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s8_stereo_store_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s8_mono_store_asm(int32_t *acc, const void *in, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_mono_linear_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                     uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_stereo_linear_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                      uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_mono_linear_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                    uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_mono_nearest_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                      uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_stereo_nearest_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                       uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s8_mono_nearest_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                     uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_linear_asm(int32_t *acc, const void *base, uint32_t frac,
                                       uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_nearest_asm(int32_t *acc, const void *base, uint32_t frac,
                                        uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_nearest_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                              uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_linear_store_asm(int32_t *acc, const void *base, uint32_t frac,
                                             uint32_t step, int32_t gl, int32_t gr, uint32_t n);

/*
 * ari_out_s16: dst[i] = clip16(acc[i] >> 12), four stereo frames a turn,
 * each stored as one longword. A sample is in range if, with 2^27 added, it
 * is below 2^28 as unsigned; the biased values of a turn are ORed together,
 * so one compare a turn finds a sample out of range, and that turn is then
 * done again exactly, a sample at a time (10:), and so are the next
 * OUT_STICKY turns without trying the fast way: a mix that clips at all
 * tends to go on clipping, and would otherwise pay for both ways each turn.
 * In range, the low word of acc >> 12 is the sample.
 *
 * The _peak form also does the meter's scan (ari_peak_acc): the first frame
 * of each four, and the first of the frames over, are compared raw with each
 * channel's greatest and least so far (a2-a5), the new extreme set out of
 * line, and the shift and the absolute value come once at the end.
 */
#define OUT_STICKY "16"

#define PEAK_NONE(reg, most, least, l1, l2, l3)
#define PEAK_NONE_LOAD(src)
#define PEAK_LOAD(src) "       move.l  " src ",d0\n"
#define PEAK_NONE_SET(reg, most, least, l1, l2, l3)
#define PEAK_CMP(reg, most, least, l1, l2, l3) \
    "       cmp.l   " most "," reg "\n" \
    "       jgt     " l1 "f\n" \
    "       cmp.l   " least "," reg "\n" \
    "       jlt     " l2 "f\n" \
    l3 ":\n"
#define PEAK_SET(reg, most, least, l1, l2, l3) \
    l1 ":    move.l  " reg "," most "\n" \
    "       jra     " l3 "b\n" \
    l2 ":    move.l  " reg "," least "\n" \
    "       jra     " l3 "b\n"
/* The same for the scan in the turn, where every cycle is paid a quarter of
 * the frames: the new extreme is set from before the routine's entry, near
 * enough for the two branches not taken to be short ones. */
#define PEAK_CMP_BACK(reg, most, least, l1, l2, l3) \
    "       cmp.l   " most "," reg "\n" \
    "       jgt     " l1 "b\n" \
    "       cmp.l   " least "," reg "\n" \
    "       jlt     " l2 "b\n" \
    l3 ":\n"
#define PEAK_SET_AHEAD(reg, most, least, l1, l2, l3) \
    l1 ":    move.l  " reg "," most "\n" \
    "       jra     " l3 "f\n" \
    l2 ":    move.l  " reg "," least "\n" \
    "       jra     " l3 "f\n"

#define OUT_S16_FRAME(peak_l, peak_r) \
    "       move.l  (a0)+,d0\n" \
    peak_l \
    "       move.l  d0,d2\n" \
    "       add.l   d3,d2\n" \
    "       or.l    d2,d6\n" \
    "       asr.l   d7,d0\n" \
    "       swap    d0\n"                       /* left in the high word */ \
    "       move.l  (a0)+,d2\n" \
    peak_r \
    "       move.l  d2,d1\n" \
    "       add.l   d3,d1\n" \
    "       or.l    d1,d6\n" \
    "       asr.l   d7,d2\n" \
    "       move.w  d2,d0\n"                    /* right in the low word */ \
    "       move.l  d0,(a1)+\n"

#define OUT_S16_ASM(sym, PEAK, PEAKLOAD, PEAKSET, TPEAK, TPEAKSET, finish) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    TPEAKSET("d0", "a2", "a3", "20", "21", "22") \
    TPEAKSET("d2", "a4", "a5", "23", "24", "25") \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a6,-(sp)\n" \
    "       move.l  48(sp),a1\n"                /* dst */ \
    "       move.l  52(sp),a0\n"                /* acc */ \
    "       move.l  56(sp),d5\n"                /* n */ \
    "       move.l  #0x08000000,d3\n"           /* the bias */ \
    "       move.l  #0x10000000,d4\n"           /* the range after it */ \
    "       moveq   #12,d7\n" \
    "       sub.l   a2,a2\n"                    /* left greatest, least */ \
    "       sub.l   a3,a3\n" \
    "       sub.l   a4,a4\n"                    /* right */ \
    "       sub.l   a5,a5\n" \
    "       moveq   #3,d0\n" \
    "       and.l   d5,d0\n" \
    "       move.l  d0,a6\n"                    /* the frames over */ \
    "       lsr.l   #2,d5\n"                    /* turns of four frames */ \
    "       jeq     4f\n" \
    "1:     moveq   #0,d6\n" \
    OUT_S16_FRAME(TPEAK("d0", "a2", "a3", "20", "21", "22"), \
                  TPEAK("d2", "a4", "a5", "23", "24", "25")) \
    OUT_S16_FRAME("", "") \
    OUT_S16_FRAME("", "") \
    OUT_S16_FRAME("", "") \
    "       cmp.l   d4,d6\n" \
    "       jcc     3f\n" \
    "2:     subq.l  #1,d5\n" \
    "       jne     1b\n" \
    "       jra     4f\n" \
    "3:     lea     -32(a0),a0\n"              /* a sample out of range: the turn again, exactly */ \
    "       lea     -16(a1),a1\n" \
    "       moveq   #3,d1\n" \
    "       jbsr    10f\n" \
    "       moveq   #" OUT_STICKY ",d6\n"      /* and the turns after it, while there are any */ \
    "60:    subq.l  #1,d5\n" \
    "       jeq     4f\n" \
    PEAKLOAD("(a0)")                            /* the meter's frame of the turn */ \
    PEAK("d0", "a2", "a3", "50", "51", "52") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "a4", "a5", "53", "54", "55") \
    "       moveq   #3,d1\n" \
    "       jbsr    10f\n" \
    "       subq.l  #1,d6\n" \
    "       jne     60b\n" \
    "       jra     2b\n" \
    "4:     move.l  a6,d1\n" \
    "       subq.l  #1,d1\n" \
    "       jmi     8f\n" \
    PEAKLOAD("(a0)")                            /* the first frame over is one the meter looks at */ \
    PEAK("d0", "a2", "a3", "30", "31", "32") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "a4", "a5", "33", "34", "35") \
    "       jbsr    10f\n" \
    "8:\n" \
    finish \
    "       movem.l (sp)+,d2-d7/a2-a6\n" \
    "       rts\n" \
    "10:    move.l  (a0)+,d0\n"                /* d1 + 1 frames, a sample at a time */ \
    "       asr.l   d7,d0\n" \
    "       move.w  d0,d2\n" \
    "       ext.l   d2\n" \
    "       cmp.l   d2,d0\n" \
    "       jne     15f\n" \
    "11:    move.w  d0,(a1)+\n" \
    "       move.l  (a0)+,d0\n" \
    "       asr.l   d7,d0\n" \
    "       move.w  d0,d2\n" \
    "       ext.l   d2\n" \
    "       cmp.l   d2,d0\n" \
    "       jne     16f\n" \
    "12:    move.w  d0,(a1)+\n" \
    "       dbf     d1,10b\n" \
    "       rts\n" \
    "15:    tst.l   d0\n" \
    "       smi     d0\n"                       /* -1 if negative, else 0 */ \
    "       ext.w   d0\n" \
    "       eor.w   #0x7fff,d0\n"               /* -32768 or 32767 */ \
    "       jra     11b\n" \
    "16:    tst.l   d0\n" \
    "       smi     d0\n" \
    "       ext.w   d0\n" \
    "       eor.w   #0x7fff,d0\n" \
    "       jra     12b\n" \
    PEAKSET("d0", "a2", "a3", "30", "31", "32") \
    PEAKSET("d0", "a4", "a5", "33", "34", "35") \
    PEAKSET("d0", "a2", "a3", "50", "51", "52") \
    PEAKSET("d0", "a4", "a5", "53", "54", "55"));

/* |greatest >> 12| or |least >> 12|, whichever is more, through the two
 * pointers after n. */
#define OUT_S16_PEAK_FINISH \
    "       move.l  a2,d0\n" \
    "       move.l  a3,d1\n" \
    "       asr.l   d7,d0\n" \
    "       asr.l   d7,d1\n" \
    "       neg.l   d1\n" \
    "       cmp.l   d1,d0\n" \
    "       jge     40f\n" \
    "       move.l  d1,d0\n" \
    "40:    move.l  60(sp),a0\n" \
    "       move.l  d0,(a0)\n" \
    "       move.l  a4,d0\n" \
    "       move.l  a5,d1\n" \
    "       asr.l   d7,d0\n" \
    "       asr.l   d7,d1\n" \
    "       neg.l   d1\n" \
    "       cmp.l   d1,d0\n" \
    "       jge     41f\n" \
    "       move.l  d1,d0\n" \
    "41:    move.l  64(sp),a0\n" \
    "       move.l  d0,(a0)\n"

OUT_S16_ASM(ari_out_s16_asm, PEAK_NONE, PEAK_NONE_LOAD, PEAK_NONE_SET, PEAK_NONE, PEAK_NONE_SET, "")
OUT_S16_ASM(ari_out_s16_peak_asm, PEAK_CMP, PEAK_LOAD, PEAK_SET, PEAK_CMP_BACK, PEAK_SET_AHEAD,
            OUT_S16_PEAK_FINISH)

/* The same end of a scan for the other stages: the four extremes in any
 * registers, the two pointers at offl(sp) and offr(sp); d0, d1 and a0 are
 * used. */
#define PEAK_FINISH(most_l, least_l, most_r, least_r, offl, offr) \
    "       move.l  " most_l ",d0\n" \
    "       move.l  " least_l ",d1\n" \
    "       asr.l   #8,d0\n" \
    "       asr.l   #4,d0\n" \
    "       asr.l   #8,d1\n" \
    "       asr.l   #4,d1\n" \
    "       neg.l   d1\n" \
    "       cmp.l   d1,d0\n" \
    "       jge     40f\n" \
    "       move.l  d1,d0\n" \
    "40:    move.l  " offl "(sp),a0\n" \
    "       move.l  d0,(a0)\n" \
    "       move.l  " most_r ",d0\n" \
    "       move.l  " least_r ",d1\n" \
    "       asr.l   #8,d0\n" \
    "       asr.l   #4,d0\n" \
    "       asr.l   #8,d1\n" \
    "       asr.l   #4,d1\n" \
    "       neg.l   d1\n" \
    "       cmp.l   d1,d0\n" \
    "       jge     41f\n" \
    "       move.l  d1,d0\n" \
    "41:    move.l  " offr "(sp),a0\n" \
    "       move.l  d0,(a0)\n"

/*
 * ari_out_s8 without dither: clip16(acc >> 12) >> 8 is acc >> 20 clamped
 * to a byte, so: the high word of the accumulator (swap), shifted by 4
 * (a 12-bit value in the low word), and in range if its low byte, sign
 * extended, is itself. Four frames a turn and the exact loop after a turn
 * that clips, as the 16-bit stage; the _peak form does the meter's scan the
 * same way too, the extremes in a3-a6.
 */
#define OUT_S8_SAMPLE(dst, peak) \
    "       move.l  (a0)+,d0\n" \
    peak \
    "       add.l   d3,d0\n" \
    "       or.l    d0,d6\n" \
    "       swap    d0\n" \
    "       lsr.w   #4,d0\n" \
    "       eor.b   d7,d0\n" \
    "       move.b  d0," dst "\n"

#define OUT_S8_ASM(sym, PEAK, PEAKLOAD, PEAKSET, TPEAK, TPEAKSET, finish) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    TPEAKSET("d0", "a3", "a4", "20", "21", "22") \
    TPEAKSET("d0", "a5", "a6", "23", "24", "25") \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a6,-(sp)\n" \
    "       move.l  48(sp),a1\n"                /* left */ \
    "       move.l  52(sp),a2\n"                /* right */ \
    "       move.l  56(sp),a0\n"                /* acc */ \
    "       move.l  60(sp),d5\n"                /* n */ \
    "       move.l  #0x08000000,d3\n"           /* the bias: in range if x + 2^27 < 2^28 */ \
    "       move.l  #0x10000000,d4\n" \
    "       moveq   #-128,d7\n"                 /* its low byte, 0x80, turns the biased byte signed */ \
    "       sub.l   a3,a3\n"                    /* left greatest, least */ \
    "       sub.l   a4,a4\n" \
    "       sub.l   a5,a5\n"                    /* right */ \
    "       sub.l   a6,a6\n" \
    "       lsr.l   #2,d5\n"                    /* turns of four frames */ \
    "       jeq     4f\n" \
    "1:     moveq   #0,d6\n" \
    OUT_S8_SAMPLE("(a1)+", TPEAK("d0", "a3", "a4", "20", "21", "22")) \
    OUT_S8_SAMPLE("(a2)+", TPEAK("d0", "a5", "a6", "23", "24", "25")) \
    OUT_S8_SAMPLE("(a1)+", "") \
    OUT_S8_SAMPLE("(a2)+", "") \
    OUT_S8_SAMPLE("(a1)+", "") \
    OUT_S8_SAMPLE("(a2)+", "") \
    OUT_S8_SAMPLE("(a1)+", "") \
    OUT_S8_SAMPLE("(a2)+", "") \
    "       cmp.l   d4,d6\n" \
    "       jcc     3f\n" \
    "2:     subq.l  #1,d5\n" \
    "       jne     1b\n" \
    "       jra     4f\n" \
    "3:     lea     -32(a0),a0\n"              /* a turn with a sample out of range: again, exactly */ \
    "       subq.l  #4,a1\n" \
    "       subq.l  #4,a2\n" \
    "       moveq   #3,d1\n" \
    "       jbsr    10f\n" \
    "       moveq   #" OUT_STICKY ",d6\n"      /* and the turns after it, as the 16-bit stage does */ \
    "60:    subq.l  #1,d5\n" \
    "       jeq     4f\n" \
    PEAKLOAD("(a0)") \
    PEAK("d0", "a3", "a4", "50", "51", "52") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "a5", "a6", "53", "54", "55") \
    "       moveq   #3,d1\n" \
    "       jbsr    10f\n" \
    "       subq.l  #1,d6\n" \
    "       jne     60b\n" \
    "       jra     2b\n" \
    "4:     moveq   #3,d1\n"                    /* the frames over */ \
    "       and.l   60(sp),d1\n" \
    "       subq.l  #1,d1\n" \
    "       jmi     8f\n" \
    PEAKLOAD("(a0)") \
    PEAK("d0", "a3", "a4", "30", "31", "32") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "a5", "a6", "33", "34", "35") \
    "       jbsr    10f\n" \
    "8:\n" \
    finish \
    "       movem.l (sp)+,d2-d7/a2-a6\n" \
    "       rts\n" \
    "10:    move.l  (a0)+,d0\n"                /* d1 + 1 frames, one at a time */ \
    "       swap    d0\n" \
    "       asr.w   #4,d0\n" \
    "       move.b  d0,d2\n" \
    "       ext.w   d2\n" \
    "       cmp.w   d2,d0\n" \
    "       jne     15f\n" \
    "11:    move.b  d2,(a1)+\n" \
    "       move.l  (a0)+,d0\n" \
    "       swap    d0\n" \
    "       asr.w   #4,d0\n" \
    "       move.b  d0,d2\n" \
    "       ext.w   d2\n" \
    "       cmp.w   d2,d0\n" \
    "       jne     16f\n" \
    "12:    move.b  d2,(a2)+\n" \
    "       dbf     d1,10b\n" \
    "       rts\n" \
    "15:    tst.w   d0\n" \
    "       jmi     13f\n" \
    "       moveq   #127,d2\n" \
    "       jra     11b\n" \
    "13:    moveq   #-128,d2\n" \
    "       jra     11b\n" \
    "16:    tst.w   d0\n" \
    "       jmi     14f\n" \
    "       moveq   #127,d2\n" \
    "       jra     12b\n" \
    "14:    moveq   #-128,d2\n" \
    "       jra     12b\n" \
    PEAKSET("d0", "a3", "a4", "30", "31", "32") \
    PEAKSET("d0", "a5", "a6", "33", "34", "35") \
    PEAKSET("d0", "a3", "a4", "50", "51", "52") \
    PEAKSET("d0", "a5", "a6", "53", "54", "55"));

OUT_S8_ASM(ari_out_s8_asm, PEAK_NONE, PEAK_NONE_LOAD, PEAK_NONE_SET, PEAK_NONE, PEAK_NONE_SET, "")
OUT_S8_ASM(ari_out_s8_peak_asm, PEAK_CMP, PEAK_LOAD, PEAK_SET, PEAK_CMP_BACK, PEAK_SET_AHEAD,
           PEAK_FINISH("a3", "a4", "a5", "a6", "64", "68"))

/*
 * ari_mix_s16_stereo (direct: the source rate is the output's): for each
 * frame acc[0] += left * gl, acc[1] += right * gr, with 16x16 -> 32
 * multiplies. n frames, 0 to 65535.
 */
#define MIX_S16_FRAME(op, peak_l, peak_r) \
    "       move.w  (a0)+,d0\n" \
    peak_l \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    peak_r \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n"

#define MIX_DIRECT_ASM(sym, frame) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d5,-(sp)\n" \
    "       move.l  20(sp),a1\n"                /* acc */ \
    "       move.l  24(sp),a0\n"                /* in */ \
    "       move.l  28(sp),d3\n"                /* gl */ \
    "       move.l  32(sp),d4\n"                /* gr */ \
    "       move.l  36(sp),d1\n"                /* n */ \
    "       move.l  d1,d5\n" \
    "       lsr.l   #2,d1\n"                    /* groups of four frames */ \
    "       moveq   #3,d2\n" \
    "       and.l   d2,d5\n"                    /* the frames over */ \
    "       subq.l  #1,d1\n" \
    "       jmi     5f\n" \
    "1:\n" \
    frame \
    frame \
    frame \
    frame \
    "       dbf     d1,1b\n" \
    "5:     subq.l  #1,d5\n" \
    "       jmi     9f\n" \
    "6:\n" \
    frame \
    "       dbf     d5,6b\n" \
    "9:     movem.l (sp)+,d2-d5\n" \
    "       rts\n");

#define MIX_S16_STEREO_ASM(sym, op) MIX_DIRECT_ASM(sym, MIX_S16_FRAME(op, "", ""))

/* The frames of the other sources: a mono sample goes to both sides by its
 * two gains, an 8-bit one is taken as 16 bits (times 256). */
#define MIX_S16_MONO_FRAME(op) \
    "       move.w  (a0)+,d0\n" \
    "       move.w  d0,d2\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n"
#define MIX_S8_STEREO_FRAME(op) \
    "       move.b  (a0)+,d0\n" \
    "       lsl.w   #8,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.b  (a0)+,d2\n" \
    "       lsl.w   #8,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n"
#define MIX_S8_MONO_FRAME(op) \
    "       move.b  (a0)+,d0\n" \
    "       lsl.w   #8,d0\n" \
    "       move.w  d0,d2\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n"

MIX_S16_STEREO_ASM(ari_mix_s16_stereo_asm, "add.l")
MIX_S16_STEREO_ASM(ari_mix_s16_stereo_store_asm, "move.l")
MIX_DIRECT_ASM(ari_mix_s16_mono_asm, MIX_S16_MONO_FRAME("add.l"))
MIX_DIRECT_ASM(ari_mix_s16_mono_store_asm, MIX_S16_MONO_FRAME("move.l"))
MIX_DIRECT_ASM(ari_mix_s8_stereo_asm, MIX_S8_STEREO_FRAME("add.l"))
MIX_DIRECT_ASM(ari_mix_s8_stereo_store_asm, MIX_S8_STEREO_FRAME("move.l"))
MIX_DIRECT_ASM(ari_mix_s8_mono_asm, MIX_S8_MONO_FRAME("add.l"))
MIX_DIRECT_ASM(ari_mix_s8_mono_store_asm, MIX_S8_MONO_FRAME("move.l"))

/*
 * The same with the meter's scan of the source (ari_peak_s16_stereo): the
 * first frame of each four, and the first of the frames over, are compared
 * as words with each channel's greatest and least so far (d6, d7, a2, a3;
 * read from and written back to mm[0..3]), the new extreme set out of line.
 * n must be a multiple of four in every call but the last (the wrapper's
 * pieces are).
 */
#define PEAKW_CMP(reg, most, least, l1, l2, l3) \
    "       cmp.w   " most "," reg "\n" \
    "       jgt     " l1 "f\n" \
    "       cmp.w   " least "," reg "\n" \
    "       jlt     " l2 "f\n" \
    l3 ":\n"
#define PEAKW_SET(reg, most, least, l1, l2, l3) \
    l1 ":    move.w  " reg "," most "\n" \
    "       jra     " l3 "b\n" \
    l2 ":    move.w  " reg "," least "\n" \
    "       jra     " l3 "b\n"

#define MIX_S16_STEREO_PEAK_ASM(sym, op) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a4,-(sp)\n" \
    "       move.l  40(sp),a1\n"                /* acc */ \
    "       move.l  44(sp),a0\n"                /* in */ \
    "       move.l  48(sp),d3\n"                /* gl */ \
    "       move.l  52(sp),d4\n"                /* gr */ \
    "       move.l  56(sp),d1\n"                /* n */ \
    "       move.l  60(sp),a4\n"                /* mm */ \
    "       move.w  (a4),d6\n"                  /* left greatest, least */ \
    "       move.w  2(a4),d7\n" \
    "       move.w  4(a4),a2\n"                 /* right */ \
    "       move.w  6(a4),a3\n" \
    "       move.l  d1,d5\n" \
    "       lsr.l   #2,d1\n"                    /* groups of four frames */ \
    "       moveq   #3,d2\n" \
    "       and.l   d2,d5\n"                    /* the frames over */ \
    "       subq.l  #1,d1\n" \
    "       jmi     5f\n" \
    "1:\n" \
    MIX_S16_FRAME(op, PEAKW_CMP("d0", "d6", "d7", "20", "21", "22"), \
                      PEAKW_CMP("d2", "a2", "a3", "23", "24", "25")) \
    MIX_S16_FRAME(op, "", "") \
    MIX_S16_FRAME(op, "", "") \
    MIX_S16_FRAME(op, "", "") \
    "       dbf     d1,1b\n" \
    "5:     subq.l  #1,d5\n" \
    "       jmi     9f\n" \
    "       move.w  (a0),d0\n"                  /* the first frame over is one the meter looks at */ \
    PEAKW_CMP("d0", "d6", "d7", "30", "31", "32") \
    "       move.w  2(a0),d0\n" \
    PEAKW_CMP("d0", "a2", "a3", "33", "34", "35") \
    "6:\n" \
    MIX_S16_FRAME(op, "", "") \
    "       dbf     d5,6b\n" \
    "9:     move.w  d6,(a4)+\n" \
    "       move.w  d7,(a4)+\n" \
    "       move.w  a2,(a4)+\n" \
    "       move.w  a3,(a4)\n" \
    "       movem.l (sp)+,d2-d7/a2-a4\n" \
    "       rts\n" \
    PEAKW_SET("d0", "d6", "d7", "20", "21", "22") \
    PEAKW_SET("d2", "a2", "a3", "23", "24", "25") \
    PEAKW_SET("d0", "d6", "d7", "30", "31", "32") \
    PEAKW_SET("d0", "a2", "a3", "33", "34", "35"));

MIX_S16_STEREO_PEAK_ASM(ari_mix_s16_stereo_peak_asm, "add.l")
MIX_S16_STEREO_PEAK_ASM(ari_mix_s16_stereo_store_peak_asm, "move.l")

/* a2 this sample and d1 the next minus it, both as 32 bits, d0 frac >> 1:
 * the interpolated sample in d1's low word (the product's bits 14 to 29,
 * by two places left and a swap, plus this sample; the high word is not
 * the sample's sign, and nothing reads it). */
#define LINEAR_LERP \
    "       asr.l   #1,d1\n" \
    "       muls.w  d0,d1\n" \
    "       lsl.l   #2,d1\n" \
    "       swap    d1\n" \
    "       add.w   a2,d1\n"

#define LINEAR_S16_STEREO_FRAME(op) \
    "       lea     0(a0,d2.l*4),a5\n"          /* this frame */ \
    "       move.w  (a5),a2\n"                  /* left, this frame */ \
    "       move.w  4(a5),a3\n"                 /* and the next */ \
    "       move.l  a3,d1\n" \
    "       sub.l   a2,d1\n" \
    LINEAR_LERP \
    "       muls.w  d3,d1\n" \
    "       " op "   d1,(a1)+\n" \
    "       move.w  2(a5),a2\n"                 /* right */ \
    "       move.w  6(a5),a3\n" \
    "       move.l  a3,d1\n" \
    "       sub.l   a2,d1\n" \
    LINEAR_LERP \
    "       muls.w  d4,d1\n" \
    "       " op "   d1,(a1)+\n"

/* A mono source: one sample interpolated, then to both sides (d0 is free
 * once the fraction is used). An 8-bit sample is taken as 16 bits by a shift
 * in a data register, and goes to the address register from there. */
#define LINEAR_S16_MONO_FRAME(op) \
    "       move.w  0(a0,d2.l*2),a2\n" \
    "       move.w  2(a0,d2.l*2),a3\n" \
    "       move.l  a3,d1\n" \
    "       sub.l   a2,d1\n" \
    LINEAR_LERP \
    "       move.w  d1,d0\n" \
    "       muls.w  d3,d1\n" \
    "       " op "   d1,(a1)+\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n"
#define LINEAR_S8_PAIR(this, next) \
    "       move.b  " this ",d1\n" \
    "       lsl.w   #8,d1\n" \
    "       move.w  d1,a2\n" \
    "       move.b  " next ",d1\n" \
    "       lsl.w   #8,d1\n" \
    "       ext.l   d1\n" \
    "       sub.l   a2,d1\n"
#define LINEAR_S8_STEREO_FRAME(op) \
    "       lea     0(a0,d2.l*2),a5\n" \
    LINEAR_S8_PAIR("(a5)", "2(a5)") \
    LINEAR_LERP \
    "       muls.w  d3,d1\n" \
    "       " op "   d1,(a1)+\n" \
    LINEAR_S8_PAIR("1(a5)", "3(a5)") \
    LINEAR_LERP \
    "       muls.w  d4,d1\n" \
    "       " op "   d1,(a1)+\n"
#define LINEAR_S8_MONO_FRAME(op) \
    LINEAR_S8_PAIR("0(a0,d2.l)", "1(a0,d2.l)") \
    LINEAR_LERP \
    "       move.w  d1,d0\n" \
    "       muls.w  d3,d1\n" \
    "       " op "   d1,(a1)+\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n"

/*
 * ari_mix_s16_stereo_linear: for each frame, per channel,
 *   a + (((b - a) >> 1) * (frac >> 1) >> 14), then * gain, added to acc,
 * where a and b are this frame's sample and the next, and frac the 16-bit
 * fraction of the position, which advances by step (16.16) a frame. The
 * position is kept as a 16-bit fraction (d7) and a whole-frame index (d2),
 * advanced together by add.w and addx.l, so the carry is exact. The
 * samples are loaded into address registers, which sign-extend a word
 * move. The gains are read from the stack (no register is left). The result
 * is the final whole index and fraction, (whole << 16) | fraction; n frames,
 * and the whole part must stay under 65536 (the wrapper sees to it).
 */
#define MIX_LINEAR_ASM(sym, frame) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a5,-(sp)\n" \
    "       move.l  44(sp),a1\n"                /* acc */ \
    "       move.l  48(sp),a0\n"                /* base */ \
    "       move.l  52(sp),d7\n"                /* the fraction to begin with */ \
    "       move.l  56(sp),d5\n"                /* step; its low word is the fraction's */ \
    "       move.l  60(sp),d3\n"                /* gl (the low word) */ \
    "       move.l  64(sp),d4\n"                /* gr */ \
    "       move.l  68(sp),d1\n"                /* n */ \
    "       move.l  d5,d6\n" \
    "       clr.w   d6\n" \
    "       swap    d6\n"                       /* the whole part of the step */ \
    "       moveq   #0,d2\n" \
    "       lea     0(a1,d1.l*8),a4\n"          /* the end of acc */ \
    "       tst.l   d1\n" \
    "       jeq     9f\n" \
    "1:     move.w  d7,d0\n" \
    "       lsr.w   #1,d0\n"                    /* frac >> 1 */ \
    frame \
    "       add.w   d5,d7\n" \
    "       addx.l  d6,d2\n" \
    "       cmp.l   a4,a1\n" \
    "       jne     1b\n" \
    "9:     move.l  d2,d0\n" \
    "       swap    d0\n" \
    "       move.w  d7,d0\n" \
    "       movem.l (sp)+,d2-d7/a2-a5\n" \
    "       rts\n");

MIX_LINEAR_ASM(ari_mix_s16_stereo_linear_asm, LINEAR_S16_STEREO_FRAME("add.l"))
MIX_LINEAR_ASM(ari_mix_s16_stereo_linear_store_asm, LINEAR_S16_STEREO_FRAME("move.l"))
MIX_LINEAR_ASM(ari_mix_s16_mono_linear_asm, LINEAR_S16_MONO_FRAME("add.l"))
MIX_LINEAR_ASM(ari_mix_s16_mono_linear_store_asm, LINEAR_S16_MONO_FRAME("move.l"))
MIX_LINEAR_ASM(ari_mix_s8_stereo_linear_asm, LINEAR_S8_STEREO_FRAME("add.l"))
MIX_LINEAR_ASM(ari_mix_s8_stereo_linear_store_asm, LINEAR_S8_STEREO_FRAME("move.l"))
MIX_LINEAR_ASM(ari_mix_s8_mono_linear_asm, LINEAR_S8_MONO_FRAME("add.l"))
MIX_LINEAR_ASM(ari_mix_s8_mono_linear_store_asm, LINEAR_S8_MONO_FRAME("move.l"))

/*
 * ari_mix_s16_stereo_nearest: the frame the position is in, times the gains,
 * added to acc; no interpolation. The position as in the linear loop: a
 * 16-bit fraction (d7) and a whole-frame index (d2), advanced by add.w and
 * addx.l. Four frames a turn, then the frames over. The linear loop's
 * interface: the result is (whole << 16) | fraction, and the whole part must
 * stay under 65,536; the turns are counted in a word (dbf), so n is at most
 * 262,144. The wrapper's pieces (LINEAR_CHUNK frames at up to
 * LINEAR_MAX_STEP) keep both.
 */
#define NEAREST_FRAME(op) \
    "       lea     0(a0,d2.l*4),a5\n" \
    "       move.w  (a5)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a5),d0\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n" \
    NEAREST_ADVANCE

/* The other sources: a mono sample is kept in a5 for its second gain. */
#define NEAREST_ADVANCE \
    "       add.w   d5,d7\n" \
    "       addx.l  d6,d2\n"
#define NEAREST_S16_MONO_FRAME(op) \
    "       move.w  0(a0,d2.l*2),a5\n" \
    "       move.w  a5,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  a5,d0\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n" \
    NEAREST_ADVANCE
#define NEAREST_S8_STEREO_FRAME(op) \
    "       lea     0(a0,d2.l*2),a5\n" \
    "       move.b  (a5)+,d0\n" \
    "       lsl.w   #8,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.b  (a5),d0\n" \
    "       lsl.w   #8,d0\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n" \
    NEAREST_ADVANCE
#define NEAREST_S8_MONO_FRAME(op) \
    "       move.b  0(a0,d2.l),d0\n" \
    "       lsl.w   #8,d0\n" \
    "       move.w  d0,a5\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  a5,d0\n" \
    "       muls.w  d4,d0\n" \
    "       " op "   d0,(a1)+\n" \
    NEAREST_ADVANCE

#define MIX_NEAREST_ASM(sym, frame) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a5,-(sp)\n" \
    "       move.l  32(sp),a1\n"                /* acc */ \
    "       move.l  36(sp),a0\n"                /* base */ \
    "       move.l  40(sp),d7\n"                /* the fraction to begin with */ \
    "       move.l  44(sp),d5\n"                /* step; its low word is the fraction's */ \
    "       move.l  48(sp),d3\n"                /* gl (the low word) */ \
    "       move.l  52(sp),d4\n"                /* gr */ \
    "       move.l  56(sp),d1\n"                /* n */ \
    "       move.l  d5,d6\n" \
    "       clr.w   d6\n" \
    "       swap    d6\n"                       /* the whole part of the step */ \
    "       moveq   #0,d2\n" \
    "       move.l  d1,-(sp)\n" \
    "       lsr.l   #2,d1\n"                    /* groups of four frames */ \
    "       subq.l  #1,d1\n" \
    "       jmi     5f\n" \
    "1:\n" \
    frame \
    frame \
    frame \
    frame \
    "       dbf     d1,1b\n" \
    "5:     move.l  (sp)+,d1\n" \
    "       and.l   #3,d1\n"                    /* the frames over */ \
    "       subq.l  #1,d1\n" \
    "       jmi     9f\n" \
    "6:\n" \
    frame \
    "       dbf     d1,6b\n" \
    "9:     move.l  d2,d0\n" \
    "       swap    d0\n" \
    "       move.w  d7,d0\n" \
    "       movem.l (sp)+,d2-d7/a5\n" \
    "       rts\n");

MIX_NEAREST_ASM(ari_mix_s16_stereo_nearest_asm, NEAREST_FRAME("add.l"))
MIX_NEAREST_ASM(ari_mix_s16_stereo_nearest_store_asm, NEAREST_FRAME("move.l"))
MIX_NEAREST_ASM(ari_mix_s16_mono_nearest_asm, NEAREST_S16_MONO_FRAME("add.l"))
MIX_NEAREST_ASM(ari_mix_s16_mono_nearest_store_asm, NEAREST_S16_MONO_FRAME("move.l"))
MIX_NEAREST_ASM(ari_mix_s8_stereo_nearest_asm, NEAREST_S8_STEREO_FRAME("add.l"))
MIX_NEAREST_ASM(ari_mix_s8_stereo_nearest_store_asm, NEAREST_S8_STEREO_FRAME("move.l"))
MIX_NEAREST_ASM(ari_mix_s8_mono_nearest_asm, NEAREST_S8_MONO_FRAME("add.l"))
MIX_NEAREST_ASM(ari_mix_s8_mono_nearest_store_asm, NEAREST_S8_MONO_FRAME("move.l"))

/* The largest source step the assembler takes (24 frames a frame: the
 * server's largest ratio) and frames in one call to it, so that the whole
 * part of the position cannot pass 65535. The linear and the nearest-frame
 * loops both go through mix_linear() and rely on these two. */
#define LINEAR_MAX_STEP   0x180000
#define LINEAR_CHUNK      2048

typedef uint32_t (*linear_asm_fn)(int32_t *, const void *, uint32_t, uint32_t, int32_t,
                                  int32_t, uint32_t);
typedef void (*mix_fn)(int32_t *, struct ari_mix_src *, uint32_t);

/* As the C: the position is 32 bits and wraps the same way, whatever n and
 * step (the C's own limit is that a call's frames stay inside the source).
 * `asmfn` adds or stores; `cfn` is the C of the same kind, for the steps the
 * assembler does not take. */
static inline __attribute__((always_inline)) void mix_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                              uint32_t fsize, linear_asm_fn asmfn, mix_fn cfn)
{
    const uint8_t *base = (const uint8_t *)src->data + (src->pos >> 16) * fsize;
    uint32_t frac = src->pos & 0xffff, step = src->step, left = n;

    if (step > LINEAR_MAX_STEP) {
        cfn(acc, src, n);
        return;
    }
    src->pos = (src->pos & ~(uint32_t)0xffff) + frac + n * step;
    while (left) {
        uint32_t k = left > LINEAR_CHUNK ? LINEAR_CHUNK : left;
        uint32_t end = asmfn(acc, base, frac, step, src->gain_l, src->gain_r, k);

        acc += 2 * k;
        base += (end >> 16) * fsize;
        frac = end & 0xffff;
        left -= k;
    }
}

static void mix_s16_stereo_linear_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, 4, ari_mix_s16_stereo_linear_asm, ari_mix_s16_stereo_linear);
}

static void mix_s16_stereo_linear_store_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, 4, ari_mix_s16_stereo_linear_store_asm,
               ari_mix_s16_stereo_linear_store);
}

/* The nearest-frame loops take the same steps, pieces and position as the
 * linear ones. */
static void mix_s16_stereo_nearest_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, 4, ari_mix_s16_stereo_nearest_asm, ari_mix_s16_stereo_nearest);
}

static void mix_s16_stereo_nearest_store_m68020(int32_t *acc, struct ari_mix_src *src,
                                                uint32_t n)
{
    mix_linear(acc, src, n, 4, ari_mix_s16_stereo_nearest_store_asm,
               ari_mix_s16_stereo_nearest_store);
}

typedef void (*direct_asm_fn)(int32_t *, const void *, int32_t, int32_t, uint32_t);

static inline __attribute__((always_inline)) void mix_direct(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                              uint32_t fsize, direct_asm_fn asmfn)
{
    const uint8_t *in = (const uint8_t *)src->data + (src->pos >> 16) * fsize;
    uint32_t left = n;

    src->pos += n << 16;
    while (left) {
        uint32_t k = left > 0xffff ? 0xffff : left;

        asmfn(acc, in, src->gain_l, src->gain_r, k);
        acc += 2 * k;
        in += fsize * k;
        left -= k;
    }
}

static void mix_s16_stereo_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_direct(acc, src, n, 4, ari_mix_s16_stereo_asm);
}

static void mix_s16_stereo_store_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_direct(acc, src, n, 4, ari_mix_s16_stereo_store_asm);
}

/* The loops for mono and 8-bit sources, by the size of a frame in bytes. */
#define DIRECT_LOOP(name, fsize, asmfn) \
    static void name(int32_t *acc, struct ari_mix_src *src, uint32_t n) \
    { \
        mix_direct(acc, src, n, fsize, asmfn); \
    }
#define STEPPED_LOOP(name, fsize, asmfn, cfn) \
    static void name(int32_t *acc, struct ari_mix_src *src, uint32_t n) \
    { \
        mix_linear(acc, src, n, fsize, asmfn, cfn); \
    }

DIRECT_LOOP(mix_s16_mono_m68020, 2, ari_mix_s16_mono_asm)
DIRECT_LOOP(mix_s16_mono_store_m68020, 2, ari_mix_s16_mono_store_asm)
DIRECT_LOOP(mix_s8_stereo_m68020, 2, ari_mix_s8_stereo_asm)
DIRECT_LOOP(mix_s8_stereo_store_m68020, 2, ari_mix_s8_stereo_store_asm)
DIRECT_LOOP(mix_s8_mono_m68020, 1, ari_mix_s8_mono_asm)
DIRECT_LOOP(mix_s8_mono_store_m68020, 1, ari_mix_s8_mono_store_asm)
STEPPED_LOOP(mix_s16_mono_linear_m68020, 2, ari_mix_s16_mono_linear_asm, ari_mix_s16_mono_linear)
STEPPED_LOOP(mix_s16_mono_linear_store_m68020, 2, ari_mix_s16_mono_linear_store_asm,
             ari_mix_s16_mono_linear_store)
STEPPED_LOOP(mix_s8_stereo_linear_m68020, 2, ari_mix_s8_stereo_linear_asm,
             ari_mix_s8_stereo_linear)
STEPPED_LOOP(mix_s8_stereo_linear_store_m68020, 2, ari_mix_s8_stereo_linear_store_asm,
             ari_mix_s8_stereo_linear_store)
STEPPED_LOOP(mix_s8_mono_linear_m68020, 1, ari_mix_s8_mono_linear_asm, ari_mix_s8_mono_linear)
STEPPED_LOOP(mix_s8_mono_linear_store_m68020, 1, ari_mix_s8_mono_linear_store_asm,
             ari_mix_s8_mono_linear_store)
STEPPED_LOOP(mix_s16_mono_nearest_m68020, 2, ari_mix_s16_mono_nearest_asm,
             ari_mix_s16_mono_nearest)
STEPPED_LOOP(mix_s16_mono_nearest_store_m68020, 2, ari_mix_s16_mono_nearest_store_asm,
             ari_mix_s16_mono_nearest_store)
STEPPED_LOOP(mix_s8_stereo_nearest_m68020, 2, ari_mix_s8_stereo_nearest_asm,
             ari_mix_s8_stereo_nearest)
STEPPED_LOOP(mix_s8_stereo_nearest_store_m68020, 2, ari_mix_s8_stereo_nearest_store_asm,
             ari_mix_s8_stereo_nearest_store)
STEPPED_LOOP(mix_s8_mono_nearest_m68020, 1, ari_mix_s8_mono_nearest_asm, ari_mix_s8_mono_nearest)
STEPPED_LOOP(mix_s8_mono_nearest_store_m68020, 1, ari_mix_s8_mono_nearest_store_asm,
             ari_mix_s8_mono_nearest_store)

typedef void (*direct_peak_asm_fn)(int32_t *, const void *, int32_t, int32_t, uint32_t,
                                   int16_t *);

/* The pieces are a multiple of four frames, so the frames the scan looks
 * at (every fourth from the first) are the same across them. */
static inline __attribute__((always_inline)) void mix_direct_peak(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                                   uint32_t *pl, uint32_t *pr, direct_peak_asm_fn asmfn)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16) * 2;
    int16_t mm[4] = { 0, 0, 0, 0 };
    uint32_t left = n;
    int32_t a, b;

    src->pos += n << 16;
    while (left) {
        uint32_t k = left > 0xfffc ? 0xfffc : left;

        asmfn(acc, in, src->gain_l, src->gain_r, k, mm);
        acc += 2 * k;
        in += 2 * k;
        left -= k;
    }
    a = mm[0];
    b = -(int32_t)mm[1];
    *pl = (uint32_t)(a > b ? a : b);
    a = mm[2];
    b = -(int32_t)mm[3];
    *pr = (uint32_t)(a > b ? a : b);
}

static void mix_s16_stereo_peak_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                                       uint32_t *pl, uint32_t *pr)
{
    mix_direct_peak(acc, src, n, pl, pr, ari_mix_s16_stereo_peak_asm);
}

static void mix_s16_stereo_store_peak_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                                             uint32_t *pl, uint32_t *pr)
{
    mix_direct_peak(acc, src, n, pl, pr, ari_mix_s16_stereo_store_peak_asm);
}

/*
 * ari_out_paula14: the clipped 16-bit sample l = clip16(acc >> 12) as the
 * high byte (l >> 8) and the low byte's top six bits ((l >> 2) & 0x3f), a
 * channel at a time into four planes. asl.l #4 sets the overflow flag if
 * the top five bits of the accumulator are not all the same, which is the
 * accumulator outside -2^27 .. 2^27 - 1, the range in which acc >> 12 needs
 * no clipping; in range the high word after the shift is l. An out-of-range
 * sample (out of line) takes 32767 or -32768 by the sign of the accumulator,
 * read again.
 *
 * Four frames a turn, so that the _peak form can do the meter's scan
 * (ari_peak_acc) on the first of them and on the first of the frames over,
 * the extremes in d3-d6. Turns are counted in a longword: any n.
 */
#define P14_SAMPLE(hi, lo, peak, clip, back) \
    "       move.l  (a0)+,d0\n" \
    peak \
    "       asl.l   #4,d0\n" \
    "       jvs     " clip "f\n" \
    "       swap    d0\n" \
    back ":\n" \
    "       move.w  d0,d2\n" \
    "       lsr.w   #8,d2\n" \
    "       move.b  d2," hi "\n" \
    "       lsr.b   #2,d0\n"                    /* the low byte's top six bits */ \
    "       move.b  d0," lo "\n"
#define P14_CLIP(clip, back) \
    clip ":  tst.b   -4(a0)\n"                  /* the accumulator's top byte */ \
    "       smi     d0\n" \
    "       ext.w   d0\n" \
    "       eor.w   #0x7fff,d0\n"               /* -32768 or 32767 */ \
    "       jra     " back "b\n"
#define P14_FRAME(peak_l, peak_r, c1, b1, c2, b2) \
    P14_SAMPLE("(a1)+", "(a2)+", peak_l, c1, b1) \
    P14_SAMPLE("(a3)+", "(a4)+", peak_r, c2, b2)

#define OUT_P14_ASM(sym, PEAK, PEAKLOAD, PEAKSET, TPEAK, TPEAKSET, finish) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    TPEAKSET("d0", "d3", "d4", "20", "21", "22") \
    TPEAKSET("d0", "d5", "d6", "23", "24", "25") \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a4,-(sp)\n" \
    "       move.l  40(sp),a1\n"                /* left_hi */ \
    "       move.l  44(sp),a2\n"                /* left_lo */ \
    "       move.l  48(sp),a3\n"                /* right_hi */ \
    "       move.l  52(sp),a4\n"                /* right_lo */ \
    "       move.l  56(sp),a0\n"                /* acc */ \
    "       move.l  60(sp),d1\n"                /* n */ \
    "       moveq   #0,d3\n"                    /* left greatest, least */ \
    "       moveq   #0,d4\n" \
    "       moveq   #0,d5\n"                    /* right */ \
    "       moveq   #0,d6\n" \
    "       moveq   #3,d7\n" \
    "       and.l   d1,d7\n"                    /* the frames over */ \
    "       lsr.l   #2,d1\n"                    /* turns of four frames */ \
    "       jeq     4f\n" \
    "1:\n" \
    P14_FRAME(TPEAK("d0", "d3", "d4", "20", "21", "22"), \
              TPEAK("d0", "d5", "d6", "23", "24", "25"), "100", "200", "101", "201") \
    P14_FRAME("", "", "102", "202", "103", "203") \
    P14_FRAME("", "", "104", "204", "105", "205") \
    P14_FRAME("", "", "106", "206", "107", "207") \
    "       subq.l  #1,d1\n" \
    "       jne     1b\n" \
    "4:     subq.l  #1,d7\n" \
    "       jmi     8f\n" \
    PEAKLOAD("(a0)")                            /* the first frame over is one the meter looks at */ \
    PEAK("d0", "d3", "d4", "30", "31", "32") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "d5", "d6", "33", "34", "35") \
    "6:\n" \
    P14_FRAME("", "", "108", "208", "109", "209") \
    "       dbf     d7,6b\n" \
    "8:\n" \
    finish \
    "       movem.l (sp)+,d2-d7/a2-a4\n" \
    "       rts\n" \
    P14_CLIP("100", "200") P14_CLIP("101", "201") P14_CLIP("102", "202") \
    P14_CLIP("103", "203") P14_CLIP("104", "204") P14_CLIP("105", "205") \
    P14_CLIP("106", "206") P14_CLIP("107", "207") P14_CLIP("108", "208") \
    P14_CLIP("109", "209") \
    PEAKSET("d0", "d3", "d4", "30", "31", "32") \
    PEAKSET("d0", "d5", "d6", "33", "34", "35"));

OUT_P14_ASM(ari_out_paula14_asm, PEAK_NONE, PEAK_NONE_LOAD, PEAK_NONE_SET, PEAK_NONE, PEAK_NONE_SET, "")
OUT_P14_ASM(ari_out_paula14_peak_asm, PEAK_CMP, PEAK_LOAD, PEAK_SET, PEAK_CMP_BACK, PEAK_SET_AHEAD,
            PEAK_FINISH("d3", "d4", "d5", "d6", "64", "68"))

/*
 * ari_out_paula14_cal: the calibration tables are indexed by l as 16 bits
 * unsigned and give the two bytes: the entry's high byte for the high
 * plane, its low byte for the low (as the C routine does). The index
 * register is a sign-extended word, so the sample is taken with its top bit
 * flipped (u = l + 32768, by adding 2^31 before the swap) and the table's
 * address 65536 further on: u as a signed word is l + 32768 below zero and
 * l - 32768 from it, and either way the entry is l's. Out of range, u is 0
 * or 65535. The extremes of the scan are in d3, d4, d5 and d7.
 */
#define P14C_SAMPLE(hi, lo, table, peak, clip, back) \
    "       move.l  (a0)+,d0\n" \
    peak \
    "       asl.l   #4,d0\n" \
    "       jvs     " clip "f\n" \
    "       add.l   d6,d0\n" \
    "       swap    d0\n" \
    back ":\n" \
    "       move.w  (" table ",d0.w*2),d2\n" \
    "       move.b  d2," lo "\n" \
    "       lsr.w   #8,d2\n" \
    "       move.b  d2," hi "\n"
#define P14C_CLIP(clip, back) \
    clip ":  tst.b   -4(a0)\n" \
    "       smi     d0\n" \
    "       ext.w   d0\n" \
    "       not.w   d0\n"                       /* 0 or 65535 */ \
    "       jra     " back "b\n"
#define P14C_FRAME(peak_l, peak_r, c1, b1, c2, b2) \
    P14C_SAMPLE("(a1)+", "(a2)+", "a5", peak_l, c1, b1) \
    P14C_SAMPLE("(a3)+", "(a4)+", "a6", peak_r, c2, b2)

#define OUT_P14C_ASM(sym, PEAK, PEAKLOAD, PEAKSET, TPEAK, TPEAKSET, finish) \
__asm__( \
    "       .text\n" \
    "       .even\n" \
    TPEAKSET("d0", "d3", "d4", "20", "21", "22") \
    TPEAKSET("d0", "d5", "d7", "23", "24", "25") \
    "       .globl  _" #sym "\n" \
    "_" #sym ":\n" \
    "       movem.l d2-d7/a2-a6,-(sp)\n" \
    "       move.l  48(sp),a1\n"                /* left_hi */ \
    "       move.l  52(sp),a2\n"                /* left_lo */ \
    "       move.l  56(sp),a3\n"                /* right_hi */ \
    "       move.l  60(sp),a4\n"                /* right_lo */ \
    "       move.l  64(sp),a0\n"                /* acc */ \
    "       move.l  68(sp),d1\n"                /* n */ \
    "       move.l  72(sp),a5\n"                /* cal_left */ \
    "       move.l  76(sp),a6\n"                /* cal_right */ \
    "       add.l   #0x10000,a5\n" \
    "       add.l   #0x10000,a6\n" \
    "       move.l  #0x80000000,d6\n" \
    "       moveq   #0,d3\n"                    /* left greatest, least */ \
    "       moveq   #0,d4\n" \
    "       moveq   #0,d5\n"                    /* right */ \
    "       moveq   #0,d7\n" \
    "       lsr.l   #2,d1\n"                    /* turns of four frames */ \
    "       jeq     4f\n" \
    "1:\n" \
    P14C_FRAME(TPEAK("d0", "d3", "d4", "20", "21", "22"), \
               TPEAK("d0", "d5", "d7", "23", "24", "25"), "100", "200", "101", "201") \
    P14C_FRAME("", "", "102", "202", "103", "203") \
    P14C_FRAME("", "", "104", "204", "105", "205") \
    P14C_FRAME("", "", "106", "206", "107", "207") \
    "       subq.l  #1,d1\n" \
    "       jne     1b\n" \
    "4:     moveq   #3,d1\n"                    /* the frames over */ \
    "       and.l   68(sp),d1\n" \
    "       subq.l  #1,d1\n" \
    "       jmi     8f\n" \
    PEAKLOAD("(a0)") \
    PEAK("d0", "d3", "d4", "30", "31", "32") \
    PEAKLOAD("4(a0)") \
    PEAK("d0", "d5", "d7", "33", "34", "35") \
    "6:\n" \
    P14C_FRAME("", "", "108", "208", "109", "209") \
    "       dbf     d1,6b\n" \
    "8:\n" \
    finish \
    "       movem.l (sp)+,d2-d7/a2-a6\n" \
    "       rts\n" \
    P14C_CLIP("100", "200") P14C_CLIP("101", "201") P14C_CLIP("102", "202") \
    P14C_CLIP("103", "203") P14C_CLIP("104", "204") P14C_CLIP("105", "205") \
    P14C_CLIP("106", "206") P14C_CLIP("107", "207") P14C_CLIP("108", "208") \
    P14C_CLIP("109", "209") \
    PEAKSET("d0", "d3", "d4", "30", "31", "32") \
    PEAKSET("d0", "d5", "d7", "33", "34", "35"));

OUT_P14C_ASM(ari_out_paula14_cal_asm, PEAK_NONE, PEAK_NONE_LOAD, PEAK_NONE_SET, PEAK_NONE, PEAK_NONE_SET, "")
OUT_P14C_ASM(ari_out_paula14_cal_peak_asm, PEAK_CMP, PEAK_LOAD, PEAK_SET, PEAK_CMP_BACK, PEAK_SET_AHEAD,
             PEAK_FINISH("d3", "d4", "d5", "d7", "80", "84"))

/*
 * ari_out_s8 with dither: the xorshift32 step a frame (x ^= x << 13, x ^= x >> 17,
 * x ^= x << 5), the left noise the top byte minus the next, the right the
 * low byte minus the one above it; then clip16(acc >> 12 + noise) >> 8,
 * which is (acc >> 12 + noise) >> 8 clamped to a byte. The state is read
 * from and written back through the pointer, so a block in pieces (see the
 * wrapper) carries on from where the last one stopped.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_out_s8_dither_asm\n"
    "_ari_out_s8_dither_asm:\n"
    "       movem.l d2-d7/a2,-(sp)\n"
    "       move.l  32(sp),a1\n"                /* left */
    "       move.l  36(sp),a2\n"                /* right */
    "       move.l  44(sp),d1\n"                /* n */
    "       move.l  48(sp),a0\n"                /* dither */
    "       move.l  (a0),d4\n"                  /* the state */
    "       move.l  a0,-(sp)\n"                 /* kept to store it back */
    "       move.l  44(sp),a0\n"                /* acc, the stack one longword deeper */
    "       subq.l  #1,d1\n"
    "       bmi.s   9f\n"
    "       moveq   #12,d3\n"
    "       moveq   #13,d5\n"
    "       moveq   #17,d6\n"
    "1:     move.l  d4,d2\n"
    "       lsl.l   d5,d2\n"
    "       eor.l   d2,d4\n"
    "       move.l  d4,d2\n"
    "       lsr.l   d6,d2\n"
    "       eor.l   d2,d4\n"
    "       move.l  d4,d2\n"
    "       lsl.l   #5,d2\n"
    "       eor.l   d2,d4\n"
    "       move.l  d4,d2\n"                    /* the left noise: byte 3 - byte 2 */
    "       swap    d2\n"
    "       moveq   #0,d7\n"
    "       move.b  d2,d7\n"
    "       lsr.w   #8,d2\n"
    "       sub.w   d7,d2\n"
    "       ext.l   d2\n"
    "       move.l  (a0)+,d0\n"
    "       asr.l   d3,d0\n"
    "       add.l   d2,d0\n"
    "       asr.l   #8,d0\n"
    "       cmp.w   #127,d0\n"
    "       bgt.s   5f\n"
    "       cmp.w   #-128,d0\n"
    "       blt.s   6f\n"
    "2:     move.b  d0,(a1)+\n"
    "       move.w  d4,d2\n"                    /* the right noise: byte 1 - byte 0 */
    "       moveq   #0,d7\n"
    "       move.b  d2,d7\n"
    "       lsr.w   #8,d2\n"
    "       sub.w   d7,d2\n"
    "       ext.l   d2\n"
    "       move.l  (a0)+,d0\n"
    "       asr.l   d3,d0\n"
    "       add.l   d2,d0\n"
    "       asr.l   #8,d0\n"
    "       cmp.w   #127,d0\n"
    "       bgt.s   7f\n"
    "       cmp.w   #-128,d0\n"
    "       blt.s   8f\n"
    "3:     move.b  d0,(a2)+\n"
    "       dbf     d1,1b\n"
    "9:     move.l  (sp)+,a0\n"
    "       move.l  d4,(a0)\n"
    "       movem.l (sp)+,d2-d7/a2\n"
    "       rts\n"
    "5:     moveq   #127,d0\n"
    "       bra.s   2b\n"
    "6:     moveq   #-128,d0\n"
    "       bra.s   2b\n"
    "7:     moveq   #127,d0\n"
    "       bra.s   3b\n"
    "8:     moveq   #-128,d0\n"
    "       bra.s   3b\n");

static void out_s8_m68020(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                          uint32_t *dither)
{
    if (dither) {
        while (n) {
            uint32_t k = n > 0xffff ? 0xffff : n;

            ari_out_s8_dither_asm(left, right, acc, k, dither);
            left += k;
            right += k;
            acc += 2 * k;
            n -= k;
        }
        return;
    }
    ari_out_s8_asm(left, right, acc, n);
}

/* The meters' scans. |x >> 12| rises as x rises above 0 and as it falls
 * below it, so the loops keep only each channel's greatest and least raw
 * value (a compare and a not-taken branch each in the usual case, the new
 * extreme set out of line) and shift once at the end. */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_peak_acc_asm\n"
    "_ari_peak_acc_asm:\n"
    "       movem.l d2-d5,-(sp)\n"
    "       move.l  20(sp),a0\n"                /* acc */
    "       move.l  24(sp),d1\n"                /* frames */
    "       moveq   #0,d2\n"                    /* left greatest, least */
    "       moveq   #0,d3\n"
    "       moveq   #0,d4\n"                    /* right */
    "       moveq   #0,d5\n"
    "       addq.l  #3,d1\n"
    "       lsr.l   #2,d1\n"                    /* the frames looked at */
    "       beq.s   9f\n"
    "1:     move.l  (a0),d0\n"
    "       cmp.l   d2,d0\n"
    "       bgt.s   5f\n"
    "       cmp.l   d3,d0\n"
    "       blt.s   6f\n"
    "2:     move.l  4(a0),d0\n"
    "       cmp.l   d4,d0\n"
    "       bgt.s   7f\n"
    "       cmp.l   d5,d0\n"
    "       blt.s   8f\n"
    "3:     lea     32(a0),a0\n"
    "       subq.l  #1,d1\n"
    "       bne.s   1b\n"
    "       bra.s   9f\n"
    "5:     move.l  d0,d2\n"
    "       bra.s   2b\n"
    "6:     move.l  d0,d3\n"
    "       bra.s   2b\n"
    "7:     move.l  d0,d4\n"
    "       bra.s   3b\n"
    "8:     move.l  d0,d5\n"
    "       bra.s   3b\n"
    "9:     moveq   #12,d0\n"
    "       asr.l   d0,d2\n"
    "       asr.l   d0,d3\n"
    "       neg.l   d3\n"
    "       cmp.l   d3,d2\n"
    "       bge.s   10f\n"
    "       move.l  d3,d2\n"
    "10:    asr.l   d0,d4\n"
    "       asr.l   d0,d5\n"
    "       neg.l   d5\n"
    "       cmp.l   d5,d4\n"
    "       bge.s   11f\n"
    "       move.l  d5,d4\n"
    "11:    move.l  28(sp),a0\n"
    "       move.l  d2,(a0)\n"
    "       move.l  32(sp),a0\n"
    "       move.l  d4,(a0)\n"
    "       movem.l (sp)+,d2-d5\n"
    "       rts\n"
    "       .even\n"
    "       .globl  _ari_peak_s16_stereo_asm\n"
    "_ari_peak_s16_stereo_asm:\n"
    "       movem.l d2-d5,-(sp)\n"
    "       move.l  20(sp),a0\n"                /* the frames */
    "       move.l  24(sp),d1\n"
    "       moveq   #0,d2\n"
    "       moveq   #0,d3\n"
    "       moveq   #0,d4\n"
    "       moveq   #0,d5\n"
    "       addq.l  #3,d1\n"
    "       lsr.l   #2,d1\n"
    "       beq.s   9f\n"
    "1:     move.w  (a0),d0\n"
    "       cmp.w   d2,d0\n"
    "       bgt.s   5f\n"
    "       cmp.w   d3,d0\n"
    "       blt.s   6f\n"
    "2:     move.w  2(a0),d0\n"
    "       cmp.w   d4,d0\n"
    "       bgt.s   7f\n"
    "       cmp.w   d5,d0\n"
    "       blt.s   8f\n"
    "3:     lea     16(a0),a0\n"
    "       subq.l  #1,d1\n"
    "       bne.s   1b\n"
    "       bra.s   9f\n"
    "5:     move.w  d0,d2\n"
    "       bra.s   2b\n"
    "6:     move.w  d0,d3\n"
    "       bra.s   2b\n"
    "7:     move.w  d0,d4\n"
    "       bra.s   3b\n"
    "8:     move.w  d0,d5\n"
    "       bra.s   3b\n"
    "9:     ext.l   d2\n"
    "       ext.l   d3\n"
    "       neg.l   d3\n"
    "       cmp.l   d3,d2\n"
    "       bge.s   10f\n"
    "       move.l  d3,d2\n"
    "10:    ext.l   d4\n"
    "       ext.l   d5\n"
    "       neg.l   d5\n"
    "       cmp.l   d5,d4\n"
    "       bge.s   11f\n"
    "       move.l  d5,d4\n"
    "11:    move.l  28(sp),a0\n"
    "       move.l  d2,(a0)\n"
    "       move.l  32(sp),a0\n"
    "       move.l  d4,(a0)\n"
    "       movem.l (sp)+,d2-d5\n"
    "       rts\n");

/* The dithered stage scans separately: four of its frames in a turn are more
 * than the 68020's and 68030's 256-byte instruction cache holds, and the
 * loop then costs more than the scan saves (docs/optimisation.md). */
static void out_s8_peak_m68020(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                               uint32_t *dither, uint32_t *pl, uint32_t *pr)
{
    if (dither) {
        ari_peak_acc_asm(acc, n, pl, pr);
        out_s8_m68020(left, right, acc, n, dither);
    } else
        ari_out_s8_peak_asm(left, right, acc, n, pl, pr);
}

/* By field name, so that a field added to the struct cannot shift the
 * others; tests/test_mix_m68020.c checks every field but those in
 * assembler against the C table. */
const struct ari_mix_ops ari_mix_ops_m68020 = {
    .version = ARI_MIX_OPS_VERSION,
    .mix_s16_stereo = mix_s16_stereo_m68020,
    .mix_s16_mono = mix_s16_mono_m68020,
    .mix_s8_stereo = mix_s8_stereo_m68020,
    .mix_s8_mono = mix_s8_mono_m68020,
    .mix_s16_stereo_linear = mix_s16_stereo_linear_m68020,
    .mix_s16_stereo_store = mix_s16_stereo_store_m68020,
    .mix_s16_stereo_linear_store = mix_s16_stereo_linear_store_m68020,
    .mix_s16_mono_linear = mix_s16_mono_linear_m68020,
    .mix_s8_stereo_linear = mix_s8_stereo_linear_m68020,
    .mix_s8_mono_linear = mix_s8_mono_linear_m68020,
    .out_s16 = ari_out_s16_asm,
    .out_s8 = out_s8_m68020,
    .out_paula14 = ari_out_paula14_asm,
    .mix_s16_stereo_nearest = mix_s16_stereo_nearest_m68020,
    .mix_s16_stereo_nearest_store = mix_s16_stereo_nearest_store_m68020,
    .mix_s16_mono_nearest = mix_s16_mono_nearest_m68020,
    .mix_s8_stereo_nearest = mix_s8_stereo_nearest_m68020,
    .mix_s8_mono_nearest = mix_s8_mono_nearest_m68020,
    .out_paula14_cal = ari_out_paula14_cal_asm,
    .peak_acc = ari_peak_acc_asm,
    .peak_s16_stereo = ari_peak_s16_stereo_asm,
    .out_s16_peak = ari_out_s16_peak_asm,
    .out_s8_peak = out_s8_peak_m68020,
    .out_paula14_peak = ari_out_paula14_peak_asm,
    .out_paula14_cal_peak = ari_out_paula14_cal_peak_asm,
    .mix_s16_mono_store = mix_s16_mono_store_m68020,
    .mix_s8_stereo_store = mix_s8_stereo_store_m68020,
    .mix_s8_mono_store = mix_s8_mono_store_m68020,
    .mix_s16_mono_linear_store = mix_s16_mono_linear_store_m68020,
    .mix_s8_stereo_linear_store = mix_s8_stereo_linear_store_m68020,
    .mix_s8_mono_linear_store = mix_s8_mono_linear_store_m68020,
    .mix_s16_mono_nearest_store = mix_s16_mono_nearest_store_m68020,
    .mix_s8_stereo_nearest_store = mix_s8_stereo_nearest_store_m68020,
    .mix_s8_mono_nearest_store = mix_s8_mono_nearest_store_m68020,
    .mix_s16_stereo_peak = mix_s16_stereo_peak_m68020,
    .mix_s16_stereo_store_peak = mix_s16_stereo_store_peak_m68020,
};

#endif /* __m68k__ */
