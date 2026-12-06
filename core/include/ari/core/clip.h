/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_CLIP_H
#define ARI_CORE_CLIP_H

#include <stdint.h>

/* Clip a 32-bit mix accumulator to the signed 16-bit sample range. */
int16_t ari_clip16(int32_t sample);

#endif
