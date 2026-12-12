/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/swap.h>

#ifdef __m68k__

/*
 * Two words a longword: ror.w #8 on each half (with a swap between), where
 * C does byte loads, shifts and an OR a sample. Scratch registers only
 * (d0, d1, a0, a1); the arguments are on the stack.
 */
__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _ari_le16_decode\n"
    "_ari_le16_decode:\n"
    "       move.l  4(sp),a0\n"                 /* words */
    "       move.l  8(sp),d0\n"                 /* n */
    "       move.l  d0,d1\n"
    "       and.l   #1,d1\n"                    /* an odd word at the end */
    "       lsr.l   #1,d0\n"                    /* longwords */
    "       beq.s   2f\n"
    "       lea     0(a0,d0.l*4),a1\n"
    "1:     move.l  (a0),d0\n"
    "       ror.w   #8,d0\n"
    "       swap    d0\n"
    "       ror.w   #8,d0\n"
    "       swap    d0\n"
    "       move.l  d0,(a0)+\n"
    "       cmp.l   a1,a0\n"
    "       bne.s   1b\n"
    "2:     tst.l   d1\n"
    "       beq.s   3f\n"
    "       move.w  (a0),d0\n"
    "       ror.w   #8,d0\n"
    "       move.w  d0,(a0)\n"
    "3:     rts\n");

void ari_be16_decode(void *words, uint32_t n)
{
    (void)words;
    (void)n;
}

#else

void ari_le16_decode(void *words, uint32_t n)
{
    uint8_t *p = words;
    int16_t *s = words;
    uint32_t i;

    for (i = 0; i < n; i++)
        s[i] = (int16_t)(p[2 * i] | p[2 * i + 1] << 8);
}

void ari_be16_decode(void *words, uint32_t n)
{
    uint8_t *p = words;
    int16_t *s = words;
    uint32_t i;

    for (i = 0; i < n; i++)
        s[i] = (int16_t)(p[2 * i] << 8 | p[2 * i + 1]);
}

#endif
