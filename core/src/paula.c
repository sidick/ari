/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/paula.h>

uint32_t ari_paula_period(uint32_t clock, uint32_t rate, uint32_t min_period,
                          uint32_t *true_rate)
{
    uint32_t period = rate ? (clock + rate / 2) / rate : 65535;

    if (period < min_period)
        period = min_period;
    if (period > 65535)
        period = 65535;
    *true_rate = (clock + period / 2) / period;
    return period;
}

int ari_paula_cal_decode(const uint8_t *file, uint32_t size, uint8_t left[256],
                         uint8_t right[256])
{
    uint32_t i;

    if (size != 256 && size != 512)
        return 0;
    for (i = 0; i < 256; i++) {
        int32_t l = (int8_t)file[i], r = l;

        if (size == 512) {
            int32_t d = (int8_t)file[256 + i];
            int32_t sum = 2 * l + (d & 1), diff = d >> 1;   /* d >> 1: floor, as encoded */

            l = (sum + diff) / 2;
            r = (sum - diff) / 2;
        }
        left[i] = (uint8_t)(l >= 1 && l <= 127 ? l : 64);
        right[i] = (uint8_t)(r >= 1 && r <= 127 ? r : 64);
    }
    return 1;
}

void ari_paula_cal_table(const uint8_t steps[256], uint16_t table[65536])
{
    uint32_t pos_sum = 0, neg_sum = 0, i;
    int32_t h, base, x;

    /* Entry 255 is a sentinel: the top step repeats entry 254. */
    for (i = 0; i < 128; i++) {
        neg_sum += steps[i];
        pos_sum += steps[i < 127 ? 128 + i : 254];
    }
    /* Upwards: base is the position of coarse value h, at or below t. */
    h = 0;
    base = 0;
    for (x = 0; x < 32768; x++) {
        int32_t t = (int32_t)((uint32_t)x * pos_sum >> 15);

        while (h < 127 && base + steps[128 + h] <= t)
            base += steps[128 + h++];
        table[x] = (uint16_t)((uint8_t)h << 8 | (uint8_t)(t - base));
    }
    /* Downwards: base is the position of coarse value h, at or above t. */
    h = 0;
    base = 0;
    for (x = -1; x >= -32768; x--) {
        int32_t t = -(int32_t)((uint32_t)-x * neg_sum >> 15);

        while (h > -128 && base - steps[127 + h] >= t)
            base -= steps[127 + h--];
        table[(uint16_t)x] = (uint16_t)((uint8_t)h << 8 | (uint8_t)(t - base));
    }
}
