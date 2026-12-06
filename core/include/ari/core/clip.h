/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_CLIP_H
#define ARI_CORE_CLIP_H

#include <stdint.h>

/* Clip a 32-bit mix accumulator to the signed 16-bit sample range. Inline:
 * the output stages call it for every sample. */
static inline int16_t ari_clip16(int32_t sample)
{
    return sample > INT16_MAX ? INT16_MAX
         : sample < INT16_MIN ? INT16_MIN : (int16_t)sample;
}

#endif
