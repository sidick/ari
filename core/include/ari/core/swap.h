/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_SWAP_H
#define ARI_CORE_SWAP_H

#include <stdint.h>

/* Turn n little-endian 16-bit words, in place and as bytes in memory, into
 * native int16_t values. Portable C everywhere; 68020 assembler on m68k
 * (core/src/swap.c), which is where it matters: a WAV's samples go through
 * it on their way to a stream. The words may start at any even address. */
void ari_le16_decode(void *words, uint32_t n);

/* The same for big-endian words (AIFF): nothing to do on m68k, where they
 * are native. */
void ari_be16_decode(void *words, uint32_t n);

#endif
