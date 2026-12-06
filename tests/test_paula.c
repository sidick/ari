/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <stdlib.h>
#include <string.h>

#include <ari/core/mix.h>
#include <ari/core/paula.h>

#include "test.h"

static void test_period(void)
{
    uint32_t r;

    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 22050, ARI_PAULA_PERIOD_MIN, &r) == 161 &&
          r == 22030);
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_NTSC, 22050, ARI_PAULA_PERIOD_MIN, &r) == 162 &&
          r == 22096);
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 28604, ARI_PAULA_PERIOD_MIN, &r) == 124 &&
          r == 28604);
    /* Too fast for a 15 kHz display: the fastest Paula can do. */
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 44100, ARI_PAULA_PERIOD_MIN, &r) == 124 &&
          r == 28604);
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 44100, 80, &r) == 80 && r == 44336);
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 50, ARI_PAULA_PERIOD_MIN, &r) == 65535 &&
          r == 54);
    CHECK(ari_paula_period(ARI_PAULA_CLOCK_PAL, 0, ARI_PAULA_PERIOD_MIN, &r) == 65535);
}

static uint16_t table[65536];

/* Position of coarse value h in fine units: the sum of the steps from 0. */
static int32_t coarse_pos(const uint8_t *steps, int32_t h)
{
    int32_t p = 0, i;

    for (i = 0; i < h; i++)
        p += steps[i < 127 ? 128 + i : 254];
    for (i = 0; i > h; i--)
        p -= steps[127 + i];
    return p;
}

/* Every entry against the definition: the exact fine-unit position, the
 * coarse value on the near side of it, the fine byte within one step. */
static void check_table(const uint8_t *steps)
{
    int32_t pos_sum = coarse_pos(steps, 128), neg_sum = -coarse_pos(steps, -128);
    int32_t x, last = -0x7fffffff, bad = 0;

    ari_paula_cal_table(steps, table);
    for (x = -32768; x < 32768; x++) {
        uint16_t w = table[(uint16_t)x];
        int32_t h = (int8_t)(w >> 8), lo = (int8_t)(w & 0xff);
        int32_t t = x >= 0 ? (int32_t)((int64_t)x * pos_sum >> 15)
                           : -(int32_t)((int64_t)-x * neg_sum >> 15);
        int32_t v = coarse_pos(steps, h) + lo;

        if (v != t || v < last)
            bad++;
        if (x >= 0 ? lo < 0 || lo >= steps[h < 127 ? 128 + h : 254]
                   : lo > 0 || (h > -128 ? -lo >= steps[127 + h] : lo != 0))
            bad++;

        last = v;
    }
    CHECK(bad == 0);
    CHECK(table[0] == 0 && table[0x8000] == (uint16_t)(0x80 << 8));
    CHECK(table[0x7fff] >> 8 == 127);
}

static void test_cal_table(void)
{
    uint8_t steps[256];
    int8_t hi[4][8], lo[4][8];
    int32_t acc[16];
    uint32_t i;
    int32_t x, bad = 0;

    /* Nominal steps (with the usual sentinel): above zero, the plain split
     * exactly, and full scale is 8192 fine units on both sides. */
    memset(steps, 64, sizeof(steps));
    steps[255] = 127;
    check_table(steps);
    for (x = 0; x < 32768; x++)
        if (table[x] != (uint16_t)((x >> 8) << 8 | ((x >> 2) & 0x3f)))
            bad++;
    CHECK(bad == 0);
    /* Below zero only the fine channel moves at first. */
    CHECK(table[(uint16_t)-1] == 0 && table[(uint16_t)-4] == 0x00ff &&
          table[(uint16_t)-256] == 0xff00);

    /* A measured-looking table: steps 40..110, the usual sentinel. */
    srand(7);
    for (i = 0; i < 255; i++)
        steps[i] = (uint8_t)(40 + rand() % 71);
    steps[255] = 127;
    check_table(steps);
    /* The sentinel is not a step. */
    {
        static uint16_t first[65536];

        memcpy(first, table, sizeof(first));
        steps[255] = 64;
        ari_paula_cal_table(steps, table);
        CHECK(memcmp(first, table, sizeof(first)) == 0);
        steps[255] = 127;
        ari_paula_cal_table(steps, table);
    }

    /* The output stage reads the tables through the clip. */
    for (i = 0; i < 8; i++) {
        acc[2 * i] = (int32_t)(i * 9000 - 30000) << ARI_MIX_SHIFT;
        acc[2 * i + 1] = -acc[2 * i];
    }
    ari_out_paula14_cal(hi[0], lo[0], hi[1], lo[1], acc, 8, table, table);
    for (i = 0; i < 8; i++) {
        int32_t l = (int32_t)(i * 9000 - 30000), r = -l;
        uint16_t wl = table[(uint16_t)(l > 32767 ? 32767 : l)];
        uint16_t wr = table[(uint16_t)(r < -32768 ? -32768 : r > 32767 ? 32767 : r)];

        CHECK(hi[0][i] == (int8_t)(wl >> 8) && lo[0][i] == (int8_t)wl);
        CHECK(hi[1][i] == (int8_t)(wr >> 8) && lo[1][i] == (int8_t)wr);
    }
}

static void test_cal_decode(void)
{
    uint8_t file[512] = { 0 }, l[256], r[256];
    int i, bad = 0;

    CHECK(!ari_paula_cal_decode(file, 300, l, r));
    for (i = 0; i < 256; i++)
        file[i] = (uint8_t)(i == 3 ? 0 : i == 4 ? 0x90 : 50 + i % 40);
    CHECK(ari_paula_cal_decode(file, 256, l, r));
    for (i = 0; i < 256; i++)
        bad += l[i] != r[i] || l[i] != (i == 3 || i == 4 ? 64 : 50 + i % 40);
    CHECK(bad == 0);

    /* Per side, encoded as the 512-byte file encodes it. */
    for (i = 0; i < 256; i++) {
        int L = 40 + i % 70, R = 45 + (i * 7) % 60;

        file[i] = (uint8_t)((L + R) >> 1);
        file[256 + i] = (uint8_t)(((L - R) * 2) | ((L + R) & 1));
    }
    CHECK(ari_paula_cal_decode(file, 512, l, r));
    for (i = 0; i < 256; i++)
        bad += l[i] != 40 + i % 70 || r[i] != 45 + (i * 7) % 60;
    CHECK(bad == 0);
}

int main(void)
{
    test_period();
    test_cal_table();
    test_cal_decode();
    return TEST_RESULT();
}
