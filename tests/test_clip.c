/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/clip.h>

#include "test.h"

int main(void)
{
    CHECK(ari_clip16(0) == 0);
    CHECK(ari_clip16(1234) == 1234);
    CHECK(ari_clip16(-1234) == -1234);
    CHECK(ari_clip16(INT16_MAX) == INT16_MAX);
    CHECK(ari_clip16(INT16_MIN) == INT16_MIN);
    CHECK(ari_clip16(INT16_MAX + 1) == INT16_MAX);
    CHECK(ari_clip16(INT16_MIN - 1) == INT16_MIN);
    CHECK(ari_clip16(INT32_MAX) == INT16_MAX);
    CHECK(ari_clip16(INT32_MIN) == INT16_MIN);

    return TEST_RESULT();
}
