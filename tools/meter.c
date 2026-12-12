/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "meter.h"

/* threshold[i - 1] is the least peak shown as level i: 32767 * 10^(-1.5 (32 - i) / 20). */
static const unsigned short threshold[METER_STEPS] = {
    155, 184, 219, 260, 309, 368, 437, 519, 617, 734, 872, 1036, 1232, 1464, 1740, 2067,
    2457, 2920, 3471, 4125, 4903, 5827, 6925, 8231, 9782, 11626, 13818, 16422, 19518, 23197,
    27570, 32767,
};

unsigned meter_level(unsigned peak)
{
    unsigned lo = 0, hi = METER_STEPS;      /* the level is in lo..hi */

    while (lo < hi) {
        unsigned mid = (lo + hi + 1) / 2;   /* level mid needs peak >= threshold[mid - 1] */

        if (peak >= threshold[mid - 1])
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}
