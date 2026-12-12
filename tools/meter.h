/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_TOOLS_METER_H
#define ARI_TOOLS_METER_H

/*
 * AriMixer's meter scale: a peak, 0..32767 as the server reports it, as a
 * gauge level 0..METER_STEPS on a dB scale, -48 dB at the bottom and 0 dB
 * (32767) at the top, 1.5 dB a step. Portable, integer only: a table of
 * thresholds (docs/arimixer-design.md, 2.4).
 */

#define METER_STEPS 32
#define METER_DB    48

unsigned meter_level(unsigned peak);

#endif
