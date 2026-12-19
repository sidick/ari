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

/* n frames, 0 to 65535 (a longer block goes in pieces: see the wrappers). */
void ari_out_s16_asm(int16_t *dst, const int32_t *acc, uint32_t n);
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
void ari_mix_s16_stereo_store_asm(int32_t *acc, const int16_t *in, int32_t gl, int32_t gr, uint32_t n);
void ari_mix_s16_stereo_asm(int32_t *acc, const int16_t *in, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_linear_asm(int32_t *acc, const int16_t *base, uint32_t frac,
                                       uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_nearest_asm(int32_t *acc, const int16_t *base, uint32_t frac,
                                        uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_nearest_store_asm(int32_t *acc, const int16_t *base, uint32_t frac,
                                              uint32_t step, int32_t gl, int32_t gr, uint32_t n);
uint32_t ari_mix_s16_stereo_linear_store_asm(int32_t *acc, const int16_t *base, uint32_t frac,
                                             uint32_t step, int32_t gl, int32_t gr, uint32_t n);

/*
 * ari_out_s16: dst[i] = clip16(acc[i] >> 12), a stereo frame at a time
 * and stored as one longword. The shift is by a register (12 is more than
 * an immediate holds); a sample is in range if its low word, sign
 * extended, is itself.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_out_s16_asm\n"
    "_ari_out_s16_asm:\n"
    "       movem.l d2-d4,-(sp)\n"
    "       move.l  16(sp),a1\n"                /* dst */
    "       move.l  20(sp),a0\n"                /* acc */
    "       move.l  24(sp),d1\n"                /* n */
    "       subq.l  #1,d1\n"
    "       bmi.s   8f\n"                      /* no frames */
    "       moveq   #12,d3\n"
    "1:     move.l  (a0)+,d0\n"
    "       asr.l   d3,d0\n"
    "       move.w  d0,d2\n"
    "       ext.l   d2\n"
    "       cmp.l   d2,d0\n"
    "       bne.s   5f\n"
    "2:     swap    d0\n"                       /* left in the high word */
    "       move.l  (a0)+,d2\n"
    "       asr.l   d3,d2\n"
    "       move.w  d2,d4\n"
    "       ext.l   d4\n"
    "       cmp.l   d4,d2\n"
    "       bne.s   6f\n"
    "3:     move.w  d2,d0\n"                    /* right in the low word */
    "       move.l  d0,(a1)+\n"
    "       dbf     d1,1b\n"
    "8:     movem.l (sp)+,d2-d4\n"
    "       rts\n"
    "5:     tst.l   d0\n"                       /* left out of range */
    "       bmi.s   4f\n"
    "       move.w  #32767,d0\n"
    "       bra.s   2b\n"
    "4:     move.w  #-32768,d0\n"
    "       bra.s   2b\n"
    "6:     tst.l   d2\n"                       /* right out of range */
    "       bmi.s   7f\n"
    "       move.w  #32767,d2\n"
    "       bra.s   3b\n"
    "7:     move.w  #-32768,d2\n"
    "       bra.s   3b\n");

/*
 * ari_out_s8 without dither: clip16(acc >> 12) >> 8 is acc >> 20 clamped
 * to a byte, so: the high word of the accumulator (swap), shifted by 4
 * (a 12-bit value in the low word), and in range if its low byte, sign
 * extended, is itself.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_out_s8_asm\n"
    "_ari_out_s8_asm:\n"
    "       movem.l d2-d7/a2-a3,-(sp)\n"
    "       move.l  36(sp),a1\n"                /* left */
    "       move.l  40(sp),a2\n"                /* right */
    "       move.l  44(sp),a0\n"                /* acc */
    "       move.l  48(sp),d1\n"                /* n */
    "       move.l  #0x08000000,d3\n"           /* the bias: in range if x + 2^27 < 2^28 */
    "       move.l  #0x10000000,d4\n"
    "       moveq   #-128,d7\n"                 /* its low byte, 0x80, turns the biased byte signed */
    "       move.l  d1,d5\n"
    "       lsr.l   #2,d5\n"                    /* groups of four frames */
    "       moveq   #3,d0\n"
    "       and.l   d0,d1\n"
    "       move.l  d1,a3\n"                    /* the frames over */
    "       tst.l   d5\n"
    "       beq.w   4f\n"
    "1:     moveq   #0,d6\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a2)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a2)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a2)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       or.l    d0,d6\n"
    "       swap    d0\n"
    "       lsr.w   #4,d0\n"
    "       eor.b   d7,d0\n"
    "       move.b  d0,(a2)+\n"
    "       cmp.l   d4,d6\n"
    "       bhs.s   3f\n"
    "2:     subq.l  #1,d5\n"
    "       bne.w   1b\n"
    "       bra.s   4f\n"
    "3:     lea     -32(a0),a0\n"              /* a block with a sample out of range: again, exactly */
    "       subq.l  #4,a1\n"
    "       subq.l  #4,a2\n"
    "       moveq   #3,d1\n"
    "       bsr.s   10f\n"
    "       bra.s   2b\n"
    "4:     move.l  a3,d1\n"
    "       subq.l  #1,d1\n"
    "       bmi.s   8f\n"
    "       bsr.s   10f\n"
    "8:     movem.l (sp)+,d2-d7/a2-a3\n"
    "       rts\n"
    "10:    move.l  (a0)+,d0\n"                /* d1 + 1 frames, one at a time */
    "       swap    d0\n"
    "       asr.w   #4,d0\n"
    "       move.b  d0,d2\n"
    "       ext.w   d2\n"
    "       cmp.w   d2,d0\n"
    "       bne.s   15f\n"
    "11:    move.b  d2,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       swap    d0\n"
    "       asr.w   #4,d0\n"
    "       move.b  d0,d2\n"
    "       ext.w   d2\n"
    "       cmp.w   d2,d0\n"
    "       bne.s   16f\n"
    "12:    move.b  d2,(a2)+\n"
    "       dbf     d1,10b\n"
    "       rts\n"
    "15:    tst.w   d0\n"
    "       bmi.s   13f\n"
    "       moveq   #127,d2\n"
    "       bra.s   11b\n"
    "13:    moveq   #-128,d2\n"
    "       bra.s   11b\n"
    "16:    tst.w   d0\n"
    "       bmi.s   14f\n"
    "       moveq   #127,d2\n"
    "       bra.s   12b\n"
    "14:    moveq   #-128,d2\n"
    "       bra.s   12b\n");

/*
 * ari_mix_s16_stereo (direct: the source rate is the output's): for each
 * frame acc[0] += left * gl, acc[1] += right * gr, with 16x16 -> 32
 * multiplies. n frames, 0 to 65535.
 */
#define MIX_S16_STEREO_ASM(sym, op) \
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
    "       bmi.s   5f\n" \
    "1:\n" \
    "       move.w  (a0)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n" \
    "       move.w  (a0)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n" \
    "       move.w  (a0)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n" \
    "       move.w  (a0)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n" \
    "       dbf     d1,1b\n" \
    "5:     subq.l  #1,d5\n" \
    "       bmi.s   9f\n" \
    "6:\n" \
    "       move.w  (a0)+,d0\n" \
    "       muls.w  d3,d0\n" \
    "       " op "   d0,(a1)+\n" \
    "       move.w  (a0)+,d2\n" \
    "       muls.w  d4,d2\n" \
    "       " op "   d2,(a1)+\n" \
    "       dbf     d5,6b\n" \
    "9:     movem.l (sp)+,d2-d5\n" \
    "       rts\n");

MIX_S16_STEREO_ASM(ari_mix_s16_stereo_asm, "add.l")
MIX_S16_STEREO_ASM(ari_mix_s16_stereo_store_asm, "move.l")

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
#define MIX_S16_STEREO_LINEAR_ASM(sym, op) \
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
    "       beq.s   9f\n" \
    "1:     move.w  d7,d0\n" \
    "       lsr.w   #1,d0\n"                    /* frac >> 1 */ \
    "       lea     0(a0,d2.l*4),a5\n"          /* this frame */ \
    "       move.w  (a5),a2\n"                  /* left, this frame */ \
    "       move.w  4(a5),a3\n"                 /* and the next */ \
    "       move.l  a3,d1\n" \
    "       sub.l   a2,d1\n" \
    "       asr.l   #1,d1\n" \
    "       muls.w  d0,d1\n" \
    "       asr.l   #7,d1\n" \
    "       asr.l   #7,d1\n" \
    "       add.l   a2,d1\n" \
    "       muls.w  d3,d1\n" \
    "       " op "   d1,(a1)+\n" \
    "       move.w  2(a5),a2\n"                 /* right */ \
    "       move.w  6(a5),a3\n" \
    "       move.l  a3,d1\n" \
    "       sub.l   a2,d1\n" \
    "       asr.l   #1,d1\n" \
    "       muls.w  d0,d1\n" \
    "       asr.l   #7,d1\n" \
    "       asr.l   #7,d1\n" \
    "       add.l   a2,d1\n" \
    "       muls.w  d4,d1\n" \
    "       " op "   d1,(a1)+\n" \
    "       add.w   d5,d7\n" \
    "       addx.l  d6,d2\n" \
    "       cmp.l   a4,a1\n" \
    "       bne.s   1b\n" \
    "9:     move.l  d2,d0\n" \
    "       swap    d0\n" \
    "       move.w  d7,d0\n" \
    "       movem.l (sp)+,d2-d7/a2-a5\n" \
    "       rts\n");

MIX_S16_STEREO_LINEAR_ASM(ari_mix_s16_stereo_linear_asm, "add.l")
MIX_S16_STEREO_LINEAR_ASM(ari_mix_s16_stereo_linear_store_asm, "move.l")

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
    "       add.w   d5,d7\n" \
    "       addx.l  d6,d2\n"

#define MIX_S16_STEREO_NEAREST_ASM(sym, op) \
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
    "       bmi.s   5f\n" \
    "1:\n" \
    NEAREST_FRAME(op) \
    NEAREST_FRAME(op) \
    NEAREST_FRAME(op) \
    NEAREST_FRAME(op) \
    "       dbf     d1,1b\n" \
    "5:     move.l  (sp)+,d1\n" \
    "       and.l   #3,d1\n"                    /* the frames over */ \
    "       subq.l  #1,d1\n" \
    "       bmi.s   9f\n" \
    "6:\n" \
    NEAREST_FRAME(op) \
    "       dbf     d1,6b\n" \
    "9:     move.l  d2,d0\n" \
    "       swap    d0\n" \
    "       move.w  d7,d0\n" \
    "       movem.l (sp)+,d2-d7/a5\n" \
    "       rts\n");

MIX_S16_STEREO_NEAREST_ASM(ari_mix_s16_stereo_nearest_asm, "add.l")
MIX_S16_STEREO_NEAREST_ASM(ari_mix_s16_stereo_nearest_store_asm, "move.l")

/* The largest source step the assembler takes (24 frames a frame: the
 * server's largest ratio) and frames in one call to it, so that the whole
 * part of the position cannot pass 65535. The linear and the nearest-frame
 * loops both go through mix_linear() and rely on these two. */
#define LINEAR_MAX_STEP   0x180000
#define LINEAR_CHUNK      2048

typedef uint32_t (*linear_asm_fn)(int32_t *, const int16_t *, uint32_t, uint32_t, int32_t,
                                  int32_t, uint32_t);
typedef void (*mix_fn)(int32_t *, struct ari_mix_src *, uint32_t);

/* As the C: the position is 32 bits and wraps the same way, whatever n and
 * step (the C's own limit is that a call's frames stay inside the source).
 * `asmfn` adds or stores; `cfn` is the C of the same kind, for the steps the
 * assembler does not take. */
static inline __attribute__((always_inline)) void mix_linear(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                              linear_asm_fn asmfn, mix_fn cfn)
{
    const int16_t *base = (const int16_t *)src->data + (src->pos >> 16) * 2;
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
        base += (end >> 16) * 2;
        frac = end & 0xffff;
        left -= k;
    }
}

static void mix_s16_stereo_linear_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, ari_mix_s16_stereo_linear_asm, ari_mix_s16_stereo_linear);
}

static void mix_s16_stereo_linear_store_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, ari_mix_s16_stereo_linear_store_asm,
               ari_mix_s16_stereo_linear_store);
}

/* The nearest-frame loops take the same steps, pieces and position as the
 * linear ones. */
static void mix_s16_stereo_nearest_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_linear(acc, src, n, ari_mix_s16_stereo_nearest_asm, ari_mix_s16_stereo_nearest);
}

static void mix_s16_stereo_nearest_store_m68020(int32_t *acc, struct ari_mix_src *src,
                                                uint32_t n)
{
    mix_linear(acc, src, n, ari_mix_s16_stereo_nearest_store_asm,
               ari_mix_s16_stereo_nearest_store);
}

typedef void (*direct_asm_fn)(int32_t *, const int16_t *, int32_t, int32_t, uint32_t);

static inline __attribute__((always_inline)) void mix_direct(int32_t *acc, struct ari_mix_src *src, uint32_t n,
                              direct_asm_fn asmfn)
{
    const int16_t *in = (const int16_t *)src->data + (src->pos >> 16) * 2;
    uint32_t left = n;

    src->pos += n << 16;
    while (left) {
        uint32_t k = left > 0xffff ? 0xffff : left;

        asmfn(acc, in, src->gain_l, src->gain_r, k);
        acc += 2 * k;
        in += 2 * k;
        left -= k;
    }
}

static void mix_s16_stereo_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_direct(acc, src, n, ari_mix_s16_stereo_asm);
}

static void mix_s16_stereo_store_m68020(int32_t *acc, struct ari_mix_src *src, uint32_t n)
{
    mix_direct(acc, src, n, ari_mix_s16_stereo_store_asm);
}

/*
 * ari_out_paula14: the clipped 16-bit sample l = clip16(acc >> 12) as the
 * high byte (l >> 8) and the low byte's top six bits ((l >> 2) & 0x3f), a
 * channel at a time into four planes. With the bias 2^27 added, the
 * accumulator is in range if it is below 2^28 as unsigned, and then
 * u = (acc + 2^27) >> 12 is l + 32768: the high byte is (u >> 8) with its
 * top bit flipped (subtracting 128 from a byte) and the low is (u >> 2) & 0x3f
 * (32768 >> 2 is a multiple of 64). An out-of-range sample (out of line)
 * takes u = 0 or 65535; the bias is taken off again to tell which, as
 * adding it can wrap a very large accumulator.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_out_paula14_asm\n"
    "_ari_out_paula14_asm:\n"
    "       movem.l d2-d7/a2-a4,-(sp)\n"
    "       move.l  40(sp),a1\n"                /* left_hi */
    "       move.l  44(sp),a2\n"                /* left_lo */
    "       move.l  48(sp),a3\n"                /* right_hi */
    "       move.l  52(sp),a4\n"                /* right_lo */
    "       move.l  56(sp),a0\n"                /* acc */
    "       move.l  60(sp),d1\n"                /* n */
    "       subq.l  #1,d1\n"
    "       bmi.s   9f\n"
    "       move.l  #0x08000000,d3\n"           /* the bias */
    "       move.l  #0x10000000,d4\n"           /* the range after it */
    "       moveq   #12,d5\n"
    "       moveq   #0x3f,d6\n"
    "       moveq   #-128,d7\n"                 /* 0x80 as a byte */
    "1:     move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       cmp.l   d4,d0\n"
    "       bcc.s   5f\n"
    "2:     lsr.l   d5,d0\n"
    "       move.w  d0,d2\n"
    "       lsr.w   #8,d2\n"
    "       eor.b   d7,d2\n"
    "       move.b  d2,(a1)+\n"
    "       lsr.w   #2,d0\n"
    "       and.b   d6,d0\n"
    "       move.b  d0,(a2)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       cmp.l   d4,d0\n"
    "       bcc.s   6f\n"
    "3:     lsr.l   d5,d0\n"
    "       move.w  d0,d2\n"
    "       lsr.w   #8,d2\n"
    "       eor.b   d7,d2\n"
    "       move.b  d2,(a3)+\n"
    "       lsr.w   #2,d0\n"
    "       and.b   d6,d0\n"
    "       move.b  d0,(a4)+\n"
    "       dbf     d1,1b\n"
    "9:     movem.l (sp)+,d2-d7/a2-a4\n"
    "       rts\n"
    "5:     sub.l   d3,d0\n"                    /* left out of range */
    "       bmi.s   4f\n"
    "       move.l  #0x0ffff000,d0\n"           /* u = 65535 (bits 12 and up) */
    "       bra.s   2b\n"
    "4:     moveq   #0,d0\n"
    "       bra.s   2b\n"
    "6:     sub.l   d3,d0\n"                    /* right out of range */
    "       bmi.s   7f\n"
    "       move.l  #0x0ffff000,d0\n"
    "       bra.s   3b\n"
    "7:     moveq   #0,d0\n"
    "       bra.s   3b\n");

/*
 * ari_out_paula14_cal: the calibration tables are indexed by l as 16 bits
 * (l = u - 32768, so u with the top bit flipped) and give the two bytes:
 * the entry's high byte for the high plane, its low byte for the low (as
 * the C routine does). u is at most 65535, so d0's upper word is clear
 * for the scaled index.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_out_paula14_cal_asm\n"
    "_ari_out_paula14_cal_asm:\n"
    "       movem.l d2-d6/a2-a6,-(sp)\n"
    "       move.l  44(sp),a1\n"                /* left_hi */
    "       move.l  48(sp),a2\n"                /* left_lo */
    "       move.l  52(sp),a3\n"                /* right_hi */
    "       move.l  56(sp),a4\n"                /* right_lo */
    "       move.l  60(sp),a0\n"                /* acc */
    "       move.l  64(sp),d1\n"                /* n */
    "       move.l  68(sp),a5\n"                /* cal_left */
    "       move.l  72(sp),a6\n"                /* cal_right */
    "       subq.l  #1,d1\n"
    "       bmi.s   9f\n"
    "       move.l  #0x08000000,d3\n"
    "       move.l  #0x10000000,d4\n"
    "       moveq   #12,d5\n"
    "       move.w  #0x8000,d6\n"
    "1:     move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       cmp.l   d4,d0\n"
    "       bcc.s   5f\n"
    "2:     lsr.l   d5,d0\n"
    "       eor.w   d6,d0\n"
    "       move.w  (a5,d0.l*2),d2\n"
    "       move.b  d2,(a2)+\n"
    "       lsr.w   #8,d2\n"
    "       move.b  d2,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       add.l   d3,d0\n"
    "       cmp.l   d4,d0\n"
    "       bcc.s   6f\n"
    "3:     lsr.l   d5,d0\n"
    "       eor.w   d6,d0\n"
    "       move.w  (a6,d0.l*2),d2\n"
    "       move.b  d2,(a4)+\n"
    "       lsr.w   #8,d2\n"
    "       move.b  d2,(a3)+\n"
    "       dbf     d1,1b\n"
    "9:     movem.l (sp)+,d2-d6/a2-a6\n"
    "       rts\n"
    "5:     sub.l   d3,d0\n"
    "       bmi.s   4f\n"
    "       move.l  #0x0ffff000,d0\n"
    "       bra.s   2b\n"
    "4:     moveq   #0,d0\n"
    "       bra.s   2b\n"
    "6:     sub.l   d3,d0\n"
    "       bmi.s   7f\n"
    "       move.l  #0x0ffff000,d0\n"
    "       bra.s   3b\n"
    "7:     moveq   #0,d0\n"
    "       bra.s   3b\n");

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

static void out_paula14_m68020(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                               int8_t *right_lo, const int32_t *acc, uint32_t n)
{
    while (n) {
        uint32_t k = n > 0xffff ? 0xffff : n;

        ari_out_paula14_asm(left_hi, left_lo, right_hi, right_lo, acc, k);
        left_hi += k;
        left_lo += k;
        right_hi += k;
        right_lo += k;
        acc += 2 * k;
        n -= k;
    }
}

static void out_paula14_cal_m68020(int8_t *left_hi, int8_t *left_lo, int8_t *right_hi,
                                   int8_t *right_lo, const int32_t *acc, uint32_t n,
                                   const uint16_t *cal_left, const uint16_t *cal_right)
{
    while (n) {
        uint32_t k = n > 0xffff ? 0xffff : n;

        ari_out_paula14_cal_asm(left_hi, left_lo, right_hi, right_lo, acc, k, cal_left,
                                cal_right);
        left_hi += k;
        left_lo += k;
        right_hi += k;
        right_lo += k;
        acc += 2 * k;
        n -= k;
    }
}

static void out_s16_m68020(int16_t *dst, const int32_t *acc, uint32_t n)
{
    while (n) {
        uint32_t k = n > 0xffff ? 0xffff : n;

        ari_out_s16_asm(dst, acc, k);
        dst += 2 * k;
        acc += 2 * k;
        n -= k;
    }
}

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
    while (n) {
        uint32_t k = n > 0xffff ? 0xffff : n;

        ari_out_s8_asm(left, right, acc, k);
        left += k;
        right += k;
        acc += 2 * k;
        n -= k;
    }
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

/* By field name, so that a field added to the struct cannot shift the
 * others; tests/test_mix_m68020.c checks every field but those in
 * assembler against the C table. */
const struct ari_mix_ops ari_mix_ops_m68020 = {
    .version = ARI_MIX_OPS_VERSION,
    .mix_s16_stereo = mix_s16_stereo_m68020,
    .mix_s16_mono = ari_mix_s16_mono,
    .mix_s8_stereo = ari_mix_s8_stereo,
    .mix_s8_mono = ari_mix_s8_mono,
    .mix_s16_stereo_linear = mix_s16_stereo_linear_m68020,
    .mix_s16_stereo_store = mix_s16_stereo_store_m68020,
    .mix_s16_stereo_linear_store = mix_s16_stereo_linear_store_m68020,
    .mix_s16_mono_linear = ari_mix_s16_mono_linear,
    .mix_s8_stereo_linear = ari_mix_s8_stereo_linear,
    .mix_s8_mono_linear = ari_mix_s8_mono_linear,
    .out_s16 = out_s16_m68020,
    .out_s8 = out_s8_m68020,
    .out_paula14 = out_paula14_m68020,
    .mix_s16_stereo_nearest = mix_s16_stereo_nearest_m68020,
    .mix_s16_stereo_nearest_store = mix_s16_stereo_nearest_store_m68020,
    .mix_s16_mono_nearest = ari_mix_s16_mono_nearest,
    .mix_s8_stereo_nearest = ari_mix_s8_stereo_nearest,
    .mix_s8_mono_nearest = ari_mix_s8_mono_nearest,
    .out_paula14_cal = out_paula14_cal_m68020,
    .peak_acc = ari_peak_acc_asm,
    .peak_s16_stereo = ari_peak_s16_stereo_asm,
};

#endif /* __m68k__ */
