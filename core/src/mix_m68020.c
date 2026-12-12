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

/* n frames, 0 to 65535 (a longer block goes in pieces: see the wrappers). */
void ari_out_s16_asm(int16_t *dst, const int32_t *acc, uint32_t n);
void ari_out_s8_asm(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n);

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
    "       movem.l d2/a2,-(sp)\n"
    "       move.l  12(sp),a1\n"                /* left */
    "       move.l  16(sp),a2\n"                /* right */
    "       move.l  20(sp),a0\n"                /* acc */
    "       move.l  24(sp),d1\n"                /* n */
    "       subq.l  #1,d1\n"
    "       bmi.s   8f\n"                      /* no frames */
    "1:     move.l  (a0)+,d0\n"
    "       swap    d0\n"
    "       asr.w   #4,d0\n"
    "       move.b  d0,d2\n"
    "       ext.w   d2\n"
    "       cmp.w   d2,d0\n"
    "       bne.s   5f\n"
    "2:     move.b  d2,(a1)+\n"
    "       move.l  (a0)+,d0\n"
    "       swap    d0\n"
    "       asr.w   #4,d0\n"
    "       move.b  d0,d2\n"
    "       ext.w   d2\n"
    "       cmp.w   d2,d0\n"
    "       bne.s   6f\n"
    "3:     move.b  d2,(a2)+\n"
    "       dbf     d1,1b\n"
    "8:     movem.l (sp)+,d2/a2\n"
    "       rts\n"
    "5:     tst.w   d0\n"
    "       bmi.s   4f\n"
    "       moveq   #127,d2\n"
    "       bra.s   2b\n"
    "4:     moveq   #-128,d2\n"
    "       bra.s   2b\n"
    "6:     tst.w   d0\n"
    "       bmi.s   7f\n"
    "       moveq   #127,d2\n"
    "       bra.s   3b\n"
    "7:     moveq   #-128,d2\n"
    "       bra.s   3b\n");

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

/* With dither the C routine runs: it is not yet in assembler. */
static void out_s8_m68020(int8_t *left, int8_t *right, const int32_t *acc, uint32_t n,
                          uint32_t *dither)
{
    if (dither) {
        ari_out_s8(left, right, acc, n, dither);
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

/* By field name, so that a field added to the struct cannot shift the
 * others; tests/test_mix_m68020.c checks every field but the two that
 * differ against the C table. */
const struct ari_mix_ops ari_mix_ops_m68020 = {
    .version = ARI_MIX_OPS_VERSION,
    .mix_s16_stereo = ari_mix_s16_stereo,
    .mix_s16_mono = ari_mix_s16_mono,
    .mix_s8_stereo = ari_mix_s8_stereo,
    .mix_s8_mono = ari_mix_s8_mono,
    .mix_s16_stereo_linear = ari_mix_s16_stereo_linear,
    .mix_s16_mono_linear = ari_mix_s16_mono_linear,
    .mix_s8_stereo_linear = ari_mix_s8_stereo_linear,
    .mix_s8_mono_linear = ari_mix_s8_mono_linear,
    .out_s16 = out_s16_m68020,
    .out_s8 = out_s8_m68020,
    .out_paula14 = ari_out_paula14,
    .mix_s16_stereo_nearest = ari_mix_s16_stereo_nearest,
    .mix_s16_mono_nearest = ari_mix_s16_mono_nearest,
    .mix_s8_stereo_nearest = ari_mix_s8_stereo_nearest,
    .mix_s8_mono_nearest = ari_mix_s8_mono_nearest,
    .out_paula14_cal = ari_out_paula14_cal,
};

#endif /* __m68k__ */
