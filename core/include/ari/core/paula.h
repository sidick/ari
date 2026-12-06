/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_PAULA_H
#define ARI_CORE_PAULA_H

/* Paula arithmetic for the native driver, kept here so it is host-tested. */

#include <stdint.h>

/* Colour clocks: Paula's period counts these. The E-clock is a tenth of
 * the CPU clock of a 7 MHz machine, the colour clock five times it. */
#define ARI_PAULA_CLOCK_PAL  3546895u
#define ARI_PAULA_CLOCK_NTSC 3579545u

/* Shortest period Paula's DMA serves in a 15 kHz display mode. */
#define ARI_PAULA_PERIOD_MIN 124u

/* The period nearest to `rate`, within min_period..65535, and the rate it
 * really plays at (also rounded to the nearest Hz). */
uint32_t ari_paula_period(uint32_t clock, uint32_t rate, uint32_t min_period,
                          uint32_t *true_rate);

/* ---- 14-bit calibration --------------------------------------------------
 *
 * In 14-bit mode each side is a coarse channel at volume 64 plus a fine
 * channel at volume 1. On a real Paula a coarse step is not exactly 64 fine
 * steps; a calibration table measures each one. Its file is the one
 * CyberSound's and AHI's calibration tools write,
 * ENV:CyberSound/SoundDrivers/14Bit_Calibration:
 *
 * - 256 bytes, both sides alike: entry i is the step from coarse value
 *   i - 128 to i - 127 in fine units (nominally 64). The last entry would
 *   be the step above 127; it is a sentinel (conventionally 127) and is
 *   not used: the step from 127 to full scale is taken to be entry 254's;
 * - 512 bytes, per side: bytes 0-255 hold (L + R) >> 1 and bytes 256-511
 *   ((L - R) << 1) | ((L + R) & 1), as signed bytes.
 */

#define ARI_PAULA_CAL_FILE "ENV:CyberSound/SoundDrivers/14Bit_Calibration"

/* Decode a calibration file of `size` bytes into per-side step tables.
 * Steps outside 1..127 become 64. Returns 0 for a file of the wrong size. */
int ari_paula_cal_decode(const uint8_t *file, uint32_t size, uint8_t left[256],
                         uint8_t right[256]);

/* Build the 65536-entry lookup for one side: indexed by the sample as
 * uint16_t, each entry holds the coarse byte in bits 15-8 and the fine byte
 * in bits 7-0. A sample x maps to the fine-unit position x * S / 32768,
 * where S is the sum of the 128 steps on its side of zero (so the two
 * halves have the same slope when the steps are nominal); the coarse value is
 * the step at or below that position for x >= 0 and at or above it for
 * x < 0, so near zero only the fine channel moves, and the fine byte is
 * the remainder (positive above zero, negative below). */
void ari_paula_cal_table(const uint8_t steps[256], uint16_t table[65536]);

#endif
