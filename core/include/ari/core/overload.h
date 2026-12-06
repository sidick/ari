/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_OVERLOAD_H
#define ARI_CORE_OVERLOAD_H

/*
 * The overload policy's level (docs/api.md, "Overload"). Each mix pass's
 * time is compared with the time the quantum plays for. Level 0 is normal;
 * level 1 switches linear resampling to nearest-sample; each level above
 * drops one more of the lowest-priority streams. Raising needs UP_PASSES
 * consecutive passes over the budget; lowering needs DOWN_PASSES consecutive
 * passes under the recovery threshold.
 */

#include <stdint.h>

#define ARI_OVERLOAD_BUDGET_PCT     75
#define ARI_OVERLOAD_RECOVER_PCT    40
#define ARI_OVERLOAD_UP_PASSES      3
#define ARI_OVERLOAD_DOWN_PASSES    100

struct ari_overload {
    uint8_t level;
    uint8_t over;               /* consecutive passes over budget */
    uint16_t under;             /* consecutive passes under the recovery line */
};

/* Feed one pass. Returns the new level (at most max_level). */
uint8_t ari_overload_pass(struct ari_overload *ov, uint32_t pass_us,
                          uint32_t quantum_us, uint8_t max_level);

#endif
