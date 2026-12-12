/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* AriMixer's meter mapping (tools/meter.c): peaks to a dB gauge level. */

#include <math.h>

#include "../tools/meter.h"
#include "test.h"

int main(void)
{
    unsigned p, prev = 0;

    CHECK(meter_level(0) == 0);
    CHECK(meter_level(154) == 0);
    CHECK(meter_level(155) == 1);           /* -46.5 dB */
    CHECK(meter_level(32767) == METER_STEPS);
    CHECK(meter_level(65535) == METER_STEPS);
    CHECK(meter_level(8231) == 24);         /* -12 dB fills three quarters */
    CHECK(meter_level(8230) == 23);
    CHECK(meter_level(16422) == 28);        /* -6 dB */
    CHECK(meter_level(4096) == 19);         /* an eighth of full scale, -18.1 dB: just under
                                             * the 20th threshold (4125, -18 dB) */
#ifndef __m68k__
    /* Every threshold is where the formula puts it: level i needs
     * round(32767 * 10^(-1.5 (32 - i) / 20)), one less is level i - 1. */
    {
        unsigned i;

        for (i = 1; i <= METER_STEPS; i++) {
            unsigned thr = (unsigned)floor(32767.0 * pow(10.0, -1.5 * (METER_STEPS - i) / 20.0) + 0.5);

            CHECK(meter_level(thr) == i);
            CHECK(meter_level(thr - 1) == i - 1);
        }
    }
#endif
    /* Monotonic, and (on the host, where there is floating point) never
     * more than one step from the real figure. */
    for (p = 1; p <= 32767; p += 7) {
        unsigned l = meter_level(p);

        CHECK(l >= prev);
        CHECK(l <= METER_STEPS);
#ifndef __m68k__
        {
            double db = 20.0 * log10(p / 32767.0);
            double exact = METER_STEPS + db * METER_STEPS / METER_DB;

            if (exact < 0)
                exact = 0;      /* below the floor the gauge is empty */
            CHECK(fabs((double)l - exact) < 1.0001);
        }
#endif
        prev = l;
    }
    return TEST_RESULT();
}
