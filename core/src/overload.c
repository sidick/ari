/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/overload.h>

uint8_t ari_overload_pass(struct ari_overload *ov, uint32_t pass_us,
                          uint32_t quantum_us, uint8_t max_level)
{
    /* 32-bit only: called every pass on m68k. Passes over 40 s saturate. */
    uint32_t pct = !quantum_us ? 0
                 : pass_us > 0xffffffffu / 100 ? 101 : pass_us * 100 / quantum_us;

    if (pct > ARI_OVERLOAD_BUDGET_PCT) {
        ov->under = 0;
        if (++ov->over >= ARI_OVERLOAD_UP_PASSES) {
            ov->over = 0;
            if (ov->level < max_level)
                ov->level++;
        }
    } else if (pct < ARI_OVERLOAD_RECOVER_PCT) {
        ov->over = 0;
        if (ov->level > 0 && ++ov->under >= ARI_OVERLOAD_DOWN_PASSES) {
            ov->under = 0;
            ov->level--;
        }
    } else {
        ov->over = 0;
        ov->under = 0;
    }
    if (ov->level > max_level)
        ov->level = max_level;
    return ov->level;
}
