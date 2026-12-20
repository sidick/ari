/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <stdlib.h>
#include <string.h>

#include <ari/core/chmix.h>

#include "test.h"

#define RATE    1000
#define UNITY   4096        /* the gain of a full-volume, far-left channel */
#define FULL    0x10000
#define LEFT    0
#define NCH     4
#define NSND    4
#define BLOCK   4096

static struct ari_channel chs[NCH];
static struct ari_ch_sound snds[NSND];
static struct ari_chmix cm;
static int32_t acc[2 * BLOCK];

static unsigned starts[NCH];
static unsigned start_log;
static void (*on_start)(unsigned channel, unsigned count);

static void started(void *ctx, uint16_t channel)
{
    (void)ctx;
    starts[channel]++;
    start_log++;
    if (on_start)
        on_start(channel, starts[channel]);
}

static void setup(int32_t master)
{
    CHECK(ari_chmix_init(&cm, &ari_mix_ops_c, RATE, master, chs, NCH, snds, NSND) == 0);
    cm.started = started;
    memset(starts, 0, sizeof(starts));
    start_log = 0;
    on_start = NULL;
}

/* A sound's data with poison after it, so a read past the end shows. */
static int16_t *poisoned16(const int16_t *src, unsigned n)
{
    int16_t *p = malloc((n + 8) * sizeof(int16_t));
    unsigned i;

    memcpy(p, src, n * sizeof(int16_t));
    for (i = 0; i < 8; i++)
        p[n + i] = 30000;
    return p;
}

/* Start `sound` whole on `channel` at freq Hz, full volume, far left. */
static void play(uint16_t channel, uint16_t sound, uint32_t freq)
{
    ari_chmix_set_vol(&cm, channel, FULL, LEFT, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, channel, freq, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, channel, sound, 0, cm.snd[sound].length, ARI_CH_IMM);
}

/* Every block is mixed three ways from the same state: added to a cleared
 * accumulator, and filled over junk with the table's store loops and with a
 * table that has none. The frames, what is past them, the channels and the
 * callbacks must come out the same. */
static int32_t acc_fill[2 * BLOCK];

static void fill_and_compare(const struct ari_mix_ops *ops, const struct ari_channel *before,
                             const unsigned *starts_before, unsigned log_before,
                             unsigned frames)
{
    static struct ari_channel after[NCH];
    const struct ari_mix_ops *was = cm.ops;
    unsigned starts_after[NCH], log_after = start_log, i;
    int ok = 1;

    memcpy(after, chs, sizeof(chs));
    memcpy(starts_after, starts, sizeof(starts));
    memcpy(chs, before, sizeof(chs));
    memcpy(starts, starts_before, sizeof(starts));
    start_log = log_before;
    for (i = 0; i < 2 * BLOCK; i++)
        acc_fill[i] = 0x5a5a5a5a + (int32_t)i;
    cm.ops = ops;
    ari_chmix_fill(&cm, acc_fill, frames);
    cm.ops = was;
    for (i = 0; i < 2 * frames; i++)
        if (acc_fill[i] != acc[i])
            ok = 0;
    for (i = 2 * frames; i < 2 * BLOCK; i++)
        if (acc_fill[i] != 0x5a5a5a5a + (int32_t)i)
            ok = 0;
    CHECK(ok);
    CHECK(memcmp(after, chs, sizeof(chs)) == 0);
    CHECK(memcmp(starts_after, starts, sizeof(starts)) == 0 && log_after == start_log);
}

static void mix(unsigned frames)
{
    static struct ari_channel before[NCH];
    static struct ari_mix_ops plain;
    unsigned starts_before[NCH], log_before = start_log;

    memcpy(before, chs, sizeof(chs));
    memcpy(starts_before, starts, sizeof(starts));
    memset(acc, 0, sizeof(acc));
    ari_chmix_mix(&cm, acc, frames);

    fill_and_compare(cm.ops, before, starts_before, log_before, frames);
    plain = *cm.ops;                    /* a table from before the store loops */
    plain.version = 8;
    fill_and_compare(&plain, before, starts_before, log_before, frames);
    plain = *cm.ops;                    /* and one that leaves them out */
    plain.mix_s16_stereo_store = plain.mix_s16_stereo_linear_store = NULL;
    plain.mix_s16_stereo_nearest_store = NULL;
    plain.mix_s16_mono_store = plain.mix_s16_mono_linear_store = NULL;
    plain.mix_s16_mono_nearest_store = NULL;
    plain.mix_s8_stereo_store = plain.mix_s8_stereo_linear_store = NULL;
    plain.mix_s8_stereo_nearest_store = NULL;
    plain.mix_s8_mono_store = plain.mix_s8_mono_linear_store = NULL;
    plain.mix_s8_mono_nearest_store = NULL;
    fill_and_compare(&plain, before, starts_before, log_before, frames);
}

static void test_step(void)
{
    CHECK(ari_ch_step(1000, 1000) == 65536);
    CHECK(ari_ch_step(500, 1000) == 32768);
    CHECK(ari_ch_step(2000, 1000) == 131072);
    CHECK(ari_ch_step(1, 3) == 21845);
    CHECK(ari_ch_step(22050, 44100) == 32768);
    CHECK(ari_ch_step(0, 1000) == 0);
    CHECK(ari_ch_step(1000000, 1000) == (uint32_t)ARI_CH_MAX_RATIO << 16);
    CHECK(ari_ch_step(1, 100000) == 1);             /* never rounds to a stop */
    CHECK(ari_ch_step(8363, 44100) == 12428);       /* a tracker's C-2 */
}

static void test_gains(void)
{
    int16_t l, r;

    ari_ch_gains(FULL, 0, 4096, &l, &r);
    CHECK(l == 4096 && r == 0);
    ari_ch_gains(FULL, 0x8000, 4096, &l, &r);
    CHECK(l == 2048 && r == 2048);
    ari_ch_gains(FULL, FULL, 4096, &l, &r);
    CHECK(l == 0 && r == 4096);
    ari_ch_gains(-FULL, 0, 4096, &l, &r);        /* inverted */
    CHECK(l == -4096 && r == 0);
    ari_ch_gains(FULL, 0, 2048, &l, &r);         /* master */
    CHECK(l == 2048);
    ari_ch_gains(2 * FULL, 0, 4096, &l, &r);
    CHECK(l == 8192);
    ari_ch_gains(0x7fffffff, 0, 32767, &l, &r);  /* clamps, no overflow */
    CHECK(l > 0);
    ari_ch_gains(FULL, -0x8000, 4096, &l, &r);   /* surround plays as its mirror */
    CHECK(l == 2048 && r == 2048);
    ari_ch_gains(FULL, INT32_MIN, 4096, &l, &r);
    CHECK(r == 4096);
}

static void test_init_load(void)
{
    static const int16_t d[4] = { 1, 2, 3, 4 };

    CHECK(ari_chmix_init(&cm, NULL, RATE, 4096, chs, NCH, snds, NSND) != 0);
    CHECK(ari_chmix_init(&cm, &ari_mix_ops_c, 0, 4096, chs, NCH, snds, NSND) != 0);
    CHECK(ari_chmix_init(&cm, &ari_mix_ops_c, RATE, 4096, NULL, NCH, snds, NSND) != 0);
    setup(4096);
    CHECK(ari_chmix_load(&cm, NSND, ARI_CHS_M16, d, 4) == ARI_CH_E_RANGE);
    CHECK(ari_chmix_load(&cm, 0, 9, d, 4) == ARI_CH_E_TYPE);
    CHECK(ari_chmix_load(&cm, 0, ARI_CHS_M16, NULL, 4) == ARI_CH_E_TYPE);
    CHECK(ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 0) == ARI_CH_E_TYPE);
    CHECK(ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 4) == ARI_CH_OK);
    /* Idle channels and calls on channels that do not exist do nothing. */
    mix(8);
    CHECK(acc[0] == 0 && acc[15] == 0 && start_log == 0);
    ari_chmix_set_sound(&cm, NCH, 0, 0, 4, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, NCH, 1000, ARI_CH_IMM);
    ari_chmix_set_vol(&cm, NCH, FULL, 0, ARI_CH_IMM);
}

/* A sound with nothing queued repeats; one with silence queued stops. */
static void test_loop_and_oneshot(void)
{
    int16_t d[10];
    int16_t *p;
    unsigned i;
    int ok = 1;

    for (i = 0; i < 10; i++)
        d[i] = (int16_t)(100 * (i + 1));
    p = poisoned16(d, 10);

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 10);
    play(0, 0, RATE);
    mix(25);
    for (i = 0; i < 25; i++)
        if (acc[2 * i] != d[i % 10] * UNITY || acc[2 * i + 1] != 0)
            ok = 0;
    CHECK(ok);
    CHECK(starts[0] == 3);              /* the start, and two repeats */

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 10);
    play(0, 0, RATE);
    ari_chmix_set_sound(&cm, 0, ARI_CH_NOSOUND, 0, 0, 0);
    mix(16);
    ok = 1;
    for (i = 0; i < 16; i++)
        if (acc[2 * i] != (i < 10 ? d[i] * UNITY : 0))
            ok = 0;
    CHECK(ok);
    mix(16);
    CHECK(acc[0] == 0 && acc[2 * 15] == 0);
    CHECK(starts[0] == 2);              /* the start, and silence taking over */
    free(p);
}

static void queue_b(unsigned channel, unsigned count)
{
    if (count == 1)
        ari_chmix_set_sound(&cm, (uint16_t)channel, 1, 2, 3, 0);
}

/* A segment queued from the callback takes over at the end of the first,
 * and then repeats itself. */
static void test_queued_segment(void)
{
    int16_t a[4] = { 10, 20, 30, 40 }, b[6] = { 1, 2, 3, 4, 5, 6 };
    int16_t *pa = poisoned16(a, 4), *pb = poisoned16(b, 6);
    static const int16_t want[] = { 10, 20, 30, 40, 3, 4, 5, 3, 4, 5, 3 };
    unsigned i;
    int ok = 1;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, pa, 4);
    ari_chmix_load(&cm, 1, ARI_CHS_M16, pb, 6);
    on_start = queue_b;
    play(0, 0, RATE);
    mix(11);
    for (i = 0; i < 11; i++)
        if (acc[2 * i] != want[i] * UNITY)
            ok = 0;
    CHECK(ok);
    CHECK(starts[0] == 4);              /* A, B, then B again twice (frames 7, 10) */
    free(pa);
    free(pb);
}

/* A sound longer than the inner loops' 16-bit position, played across
 * many mix calls and wrapping. */
static void test_long_sound(void)
{
    enum { N = 70000 };
    int16_t *d = malloc((N + 8) * sizeof(int16_t));
    unsigned g, i, block;
    int ok = 1;

    for (i = 0; i < N; i++)
        d[i] = (int16_t)((i * 7) % 20011 - 10000);
    for (i = 0; i < 8; i++)
        d[N + i] = 30000;
    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, N);
    play(0, 0, RATE);
    for (g = 0; g < 160000; g += block) {
        block = g % 3 ? BLOCK : 1777;
        mix(block);
        for (i = 0; i < block; i++)
            if (acc[2 * i] != d[(g + i) % N] * UNITY)
                ok = 0;
    }
    CHECK(ok);
    CHECK(starts[0] == 3);
    free(d);
}

/* Half speed interpolates between frames. */
static void test_resample(void)
{
    int16_t d[8], *p;
    unsigned k;
    int ok = 1;

    for (k = 0; k < 8; k++)
        d[k] = (int16_t)(k * 1000);
    p = poisoned16(d, 8);
    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 8);
    play(0, 0, RATE / 2);
    mix(16);
    for (k = 0; k < 12; k++)
        if (acc[2 * k] != (int32_t)(k / 2 * 1000 + (k & 1) * 500) * UNITY)
            ok = 0;
    CHECK(ok);
    /* Near the end nothing past the sound is read (the poison would show),
     * and it wraps and goes on. */
    ok = 1;
    for (k = 0; k < 16; k++)
        if (acc[2 * k] > 8 * 1000 * UNITY || acc[2 * k] < 0)
            ok = 0;
    CHECK(ok);

    /* Twice speed, with the poison right after the last frame. */
    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 8);
    play(0, 0, RATE * 2);
    mix(16);
    ok = 1;
    for (k = 0; k < 16; k++)
        if (acc[2 * k] > 7 * 1000 * UNITY)
            ok = 0;
    CHECK(ok);
    free(p);
}

/* Without hifi the nearest frame plays: no interpolation, same pitch. */
static void test_nearest(void)
{
    int16_t d[8], *p;
    unsigned k;
    int ok = 1;

    for (k = 0; k < 8; k++)
        d[k] = (int16_t)(k * 1000);
    p = poisoned16(d, 8);
    setup(4096);
    cm.hifi = 0;
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 8);
    play(0, 0, RATE / 2);
    mix(16);
    for (k = 0; k < 16; k++)
        if (acc[2 * k] != (int32_t)(k / 2 * 1000) * UNITY)
            ok = 0;
    CHECK(ok);
    free(p);
}

/* Loops at a fractional step keep their pitch: the overshoot at each end
 * carries into the next pass. */
static void test_loop_pitch(void)
{
    int16_t d[4] = { 100, 200, 300, 400 };
    int16_t *p = poisoned16(d, 4);

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 4);
    play(0, 0, RATE * 3 / 2);           /* 1.5 source frames per output frame */
    mix(60);
    CHECK(starts[0] == 23);             /* 90 source frames: 22 repeats */
    free(p);
}

static void test_pause(void)
{
    int16_t d[20], *p;
    unsigned i;
    int ok = 1;

    for (i = 0; i < 20; i++)
        d[i] = (int16_t)(50 * (i + 1));
    p = poisoned16(d, 20);
    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 20);
    play(0, 0, RATE);
    mix(5);
    ari_chmix_set_freq(&cm, 0, 0, ARI_CH_IMM);
    mix(5);
    for (i = 0; i < 5; i++)
        if (acc[2 * i] != 0)
            ok = 0;
    ari_chmix_set_freq(&cm, 0, RATE, ARI_CH_IMM);
    mix(5);
    for (i = 0; i < 5; i++)
        if (acc[2 * i] != d[5 + i] * UNITY)
            ok = 0;
    CHECK(ok);
    CHECK(starts[0] == 1);              /* pausing does not restart it */
    free(p);
}

static void test_bad_calls(void)
{
    int16_t d[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    int16_t *p = poisoned16(d, 10);
    int ok = 1;
    unsigned i;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 10);

    /* Backwards, empty, past the end, unknown, not loaded: silence. */
    ari_chmix_set_freq(&cm, 0, RATE, ARI_CH_IMM);
    ari_chmix_set_vol(&cm, 0, FULL, LEFT, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, 0, 0, 9, -4, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0);
    ari_chmix_set_sound(&cm, 0, 0, 10, 4, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0);
    ari_chmix_set_sound(&cm, 0, 2, 0, 4, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0);
    ari_chmix_set_sound(&cm, 0, 99, 0, 4, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0 && start_log == 0);

    /* A length of 0 is the rest of the sound, from the offset. */
    ari_chmix_set_sound(&cm, 0, 0, 7, 0, ARI_CH_IMM);
    mix(5);
    for (i = 0; i < 5; i++)
        if (acc[2 * i] != d[7 + i % 3] * UNITY)
            ok = 0;
    CHECK(ok);
    ok = 1;

    /* Length 0 past the end, on a sound not loaded, and queued. */
    ari_chmix_set_sound(&cm, 0, 0, 10, 0, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0);
    ari_chmix_set_sound(&cm, 0, 1, 0, 0, ARI_CH_IMM);
    mix(4);
    CHECK(acc[0] == 0);
    ari_chmix_set_sound(&cm, 0, 0, 0, 2, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, 0, 0, 5, 0, 0);    /* then frames 5 to 9 */
    mix(8);
    CHECK(acc[2 * 1] == d[1] * UNITY && acc[2 * 2] == d[5] * UNITY &&
          acc[2 * 6] == d[9] * UNITY && acc[2 * 7] == d[5] * UNITY);
    ari_chmix_set_sound(&cm, 0, 0, 0, 10, ARI_CH_IMM);

    /* A length past the end is cut: frames 8 and 9 repeat. */
    ari_chmix_set_sound(&cm, 0, 0, 8, 1000, ARI_CH_IMM);
    mix(5);
    for (i = 0; i < 5; i++)
        if (acc[2 * i] != d[8 + i % 2] * UNITY)
            ok = 0;
    CHECK(ok);

    /* Unloading silences the channel, and a queued segment with it. */
    ari_chmix_set_sound(&cm, 0, 0, 0, 10, 0);
    ari_chmix_unload(&cm, 0);
    mix(4);
    CHECK(acc[0] == 0 && acc[6] == 0);
    mix(30);
    CHECK(acc[0] == 0);
    free(p);
}

/* Queued calls on a channel with nothing to wait for apply at once. */
static void test_queue_on_idle(void)
{
    int16_t d[6] = { 10, 20, 30, 40, 50, 60 };
    unsigned i;
    int ok = 1;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 6);
    ari_chmix_set_vol(&cm, 0, FULL, LEFT, 0);
    ari_chmix_set_freq(&cm, 0, RATE, 0);
    ari_chmix_set_sound(&cm, 0, 0, 0, 6, 0);
    mix(6);
    for (i = 0; i < 6; i++)
        if (acc[2 * i] != d[i] * UNITY)
            ok = 0;
    CHECK(ok);

    /* Paused, then a queued frequency starts it again. */
    ari_chmix_set_freq(&cm, 0, 0, ARI_CH_IMM);
    mix(3);
    ari_chmix_set_vol(&cm, 0, FULL / 2, LEFT, 0);   /* still paused: now */
    ari_chmix_set_freq(&cm, 0, RATE, 0);
    mix(3);
    CHECK(acc[0] == d[0] * (UNITY / 2));
}

/* A queued segment carries the phase of the one before it, as stock AHI
 * does: the overshoot (here half a frame) and the one-LSB move at every
 * segment end. At 1.75 frames a step a ends at 3.5: b starts at 0.5, then
 * 2.25, 4.0, and wraps at 5.75 to 0.75 (the frame read is the one
 * reached, truncating). */
static void test_queued_carries_phase(void)
{
    int16_t a[3] = { 1, 2, 3 }, b[5] = { 50, 60, 70, 80, 90 };
    static const int16_t want[] = { 1, 2, 50, 70, 90, 50 };
    unsigned i;
    int ok = 1;

    setup(4096);
    cm.hifi = 0;
    ari_chmix_load(&cm, 0, ARI_CHS_M16, a, 3);
    ari_chmix_load(&cm, 1, ARI_CHS_M16, b, 5);
    play(0, 0, RATE * 7 / 4);           /* 1.75 source frames per output frame */
    ari_chmix_set_sound(&cm, 0, 1, 0, 5, 0);
    mix(6);
    for (i = 0; i < 6; i++)
        if (acc[2 * i] != want[i] * UNITY)
            ok = 0;
    CHECK(ok);
    CHECK(chs[0].pos == 2 && chs[0].frac == 0x8000 + 2);  /* 0.75 + 1.75, and one LSB per segment end */
}

/* Stock AHI moves the position on by one 16.16 LSB at every segment end
 * (measured, docs/phase6.md): a short loop drifts a whole frame ahead of
 * a plain accumulator after 65536 wraps. Checked here on the position. */
static void test_segment_end_lsb(void)
{
    int16_t d[64];
    unsigned i, wraps;

    for (i = 0; i < 64; i++)
        d[i] = (int16_t)i;
    setup(4096);
    cm.hifi = 0;
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 64);
    ari_chmix_set_vol(&cm, 0, FULL, LEFT, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, 0, 379, ARI_CH_IMM);          /* step 24838/65536 */
    CHECK(chs[0].step == 24838);
    ari_chmix_set_sound(&cm, 0, 0, 0, 64, ARI_CH_IMM);
    for (i = 0; i < 2000; i += 100)
        mix(100);
    wraps = starts[0] - 1;
    CHECK(wraps == 11);         /* 2000 frames are 758.0 source frames */
    CHECK(((uint64_t)chs[0].pos << 16 | chs[0].frac) ==
          ((uint64_t)2000 * 24838 + wraps) % ((uint64_t)64 << 16));
}

static void test_init_checks(void)
{
    struct ari_mix_ops bad = ari_mix_ops_c;

    CHECK(ari_chmix_init(&cm, &ari_mix_ops_c, ARI_CH_MAX_RATE + 1, 4096, chs, NCH, snds, NSND) != 0);
    bad.mix_s16_mono_nearest = NULL;
    CHECK(ari_chmix_init(&cm, &bad, RATE, 4096, chs, NCH, snds, NSND) != 0);
    bad = ari_mix_ops_c;
    bad.version = 1;
    CHECK(ari_chmix_init(&cm, &bad, RATE, 4096, chs, NCH, snds, NSND) != 0);
}

static void restart(unsigned channel, unsigned count)
{
    (void)count;
    ari_chmix_set_sound(&cm, (uint16_t)channel, 0, 0, 4, ARI_CH_IMM);
}

/* A callback that restarts its own channel (which AHI forbids) cannot
 * hang the mixer. */
static void test_runaway_callback(void)
{
    int16_t d[4] = { 1, 2, 3, 4 };

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 4);
    on_start = restart;
    play(0, 0, RATE);
    mix(100);
    CHECK(starts[0] > 0 && starts[0] <= 70);
}

static void test_formats(void)
{
    static const int8_t m8[4] = { 10, -20, 30, -40 };
    static const int16_t s16[8] = { 1000, -500, 2000, -1000, 3000, -1500, 4000, -2000 };
    static const int8_t s8[8] = { 1, -1, 2, -2, 3, -3, 4, -4 };
    int ok = 1;
    unsigned i;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M8, m8, 4);
    ari_chmix_load(&cm, 1, ARI_CHS_S16, s16, 4);
    ari_chmix_load(&cm, 2, ARI_CHS_S8, s8, 4);

    play(0, 0, RATE);
    mix(4);
    for (i = 0; i < 4; i++)
        if (acc[2 * i] != m8[i] * 256 * UNITY)
            ok = 0;
    CHECK(ok);

    /* Stereo keeps its sides, each at the pan's gain for its side. */
    ari_chmix_set_sound(&cm, 0, ARI_CH_NOSOUND, 0, 0, ARI_CH_IMM);
    ari_chmix_set_vol(&cm, 1, FULL, 0x8000, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, 1, RATE, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, 1, 1, 0, 4, ARI_CH_IMM);
    mix(4);
    for (i = 0; i < 4; i++)
        if (acc[2 * i] != s16[2 * i] * (UNITY / 2) || acc[2 * i + 1] != s16[2 * i + 1] * (UNITY / 2))
            ok = 0;
    CHECK(ok);

    ari_chmix_set_sound(&cm, 1, ARI_CH_NOSOUND, 0, 0, ARI_CH_IMM);
    ari_chmix_set_vol(&cm, 2, FULL, 0x8000, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, 2, RATE, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, 2, 2, 0, 4, ARI_CH_IMM);
    mix(4);
    for (i = 0; i < 4; i++)
        if (acc[2 * i] != s8[2 * i] * 256 * (UNITY / 2) ||
            acc[2 * i + 1] != s8[2 * i + 1] * 256 * (UNITY / 2))
            ok = 0;
    CHECK(ok);
}

/* Channels add; each has its own volume and pan. */
static void test_two_channels(void)
{
    int16_t d[6] = { 100, 200, 300, 400, 500, 600 };
    unsigned i;
    int ok = 1;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 6);
    play(0, 0, RATE);
    play(1, 0, RATE);
    ari_chmix_set_vol(&cm, 1, FULL / 2, FULL, ARI_CH_IMM);
    mix(6);
    for (i = 0; i < 6; i++)
        if (acc[2 * i] != d[i] * UNITY || acc[2 * i + 1] != d[i] * (UNITY / 2))
            ok = 0;
    CHECK(ok);
    CHECK(starts[0] == 1 && starts[1] == 1);
}

/* ari_chmix_fill() where the first channels do not fill the block: none
 * playing, one that is idle ahead of one that ends part way, and others of
 * other kinds behind it (mix() compares each block with the cleared one). */
static void test_fill(void)
{
    int16_t d[6] = { 100, -200, 300, -400, 500, -600 };
    int8_t e[10] = { 1, -2, 3, -4, 5, -6, 7, -8, 9, -10 };
    unsigned i, hifi;
    int ok = 1;

    for (hifi = 0; hifi < 2; hifi++) {
        setup(4096);
        cm.hifi = (uint8_t)hifi;
        ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 6);
        ari_chmix_load(&cm, 1, ARI_CHS_M8, e, 10);
        mix(16);                        /* nothing plays: all of it cleared */
        for (i = 0; i < 32; i++)
            if (acc_fill[i])
                ok = 0;
        play(1, 0, RATE);               /* a one-shot behind an idle channel */
        ari_chmix_set_sound(&cm, 1, ARI_CH_NOSOUND, 0, 0, 0);
        mix(16);
        for (i = 6; i < 16; i++)
            if (acc_fill[2 * i] || acc_fill[2 * i + 1])
                ok = 0;
        if (acc_fill[0] != d[0] * UNITY || acc_fill[10] != d[5] * UNITY)
            ok = 0;
        play(1, 0, RATE / 2);           /* the same resampled, and others behind it */
        ari_chmix_set_sound(&cm, 1, ARI_CH_NOSOUND, 0, 0, 0);
        play(2, 1, RATE * 2);
        play(3, 0, RATE);
        ari_chmix_set_vol(&cm, 3, FULL / 2, FULL, ARI_CH_IMM);
        mix(16);
        mix(7);
        play(0, 1, RATE / 3);           /* the first channel fills the block */
        mix(16);
    }
    CHECK(ok);
}

/* A channel at no volume is not run through a loop: it must still move as
 * it would have (place, repeats, callbacks) and leave the others' frames
 * alone, first in the block or behind another, in every kind of loop. */
static void test_silent_channel(void)
{
    static const uint32_t freqs[] = { RATE, RATE * 3 / 2, RATE / 3, RATE * 5 };
    static struct ari_channel loud[8][NCH];
    static int32_t alone[8][2 * 40];
    int16_t d[7] = { 100, -200, 300, -400, 500, -600, 700 };
    int8_t e[10] = { 1, -2, 3, -4, 5, -6, 7, -8, 9, -10 };
    static const uint8_t types[4] = { ARI_CHS_M16, ARI_CHS_M8, ARI_CHS_S16, ARI_CHS_S8 };
    static const uint8_t lens[4] = { 7, 10, 3, 5 };
    unsigned hifi, f, type, who, pass, b, i, loud_starts[8];
    int ok = 1;

    for (hifi = 0; hifi < 2; hifi++)
    for (f = 0; f < 4; f++)
    for (type = 0; type < 4; type++)
    for (who = 0; who < 2; who++) {     /* the silent channel first, or second */
        unsigned other = 1 - who;

        /* 0: it plays at full volume (where it gets to); 1: the other
         * channel alone (the frames); 2: it plays at no volume. */
        for (pass = 0; pass < 3; pass++) {
            setup(4096);
            cm.hifi = (uint8_t)hifi;
            ari_chmix_load(&cm, 0, types[type], type & 1 ? (void *)e : (void *)d, lens[type]);
            ari_chmix_load(&cm, 1, ARI_CHS_M16, d, 7);
            if (pass != 1) {
                play((uint16_t)who, 0, freqs[f]);
                if (pass == 2)              /* none, or too little to leave any gain */
                    ari_chmix_set_vol(&cm, (uint16_t)who, f & 1 ? 8 : 0, FULL / 2, ARI_CH_IMM);
            }
            if (pass != 0)
                play((uint16_t)other, 1, RATE / 2);
            for (b = 0; b < 8; b++) {
                mix(b == 3 ? 1 : 40);
                if (pass == 0) {
                    memcpy(loud[b], chs, sizeof(chs));
                    loud_starts[b] = starts[who];
                } else if (pass == 1) {
                    memcpy(alone[b], acc, sizeof(alone[b]));
                } else {
                    const struct ari_channel *c = &chs[who], *l = &loud[b][who];

                    if (c->sound != l->sound || c->pos != l->pos || c->frac != l->frac ||
                        c->fresh != l->fresh || starts[who] != loud_starts[b])
                        ok = 0;
                    for (i = 0; i < 2 * (b == 3 ? 1u : 40u); i++)
                        if (acc[i] != alone[b][i])
                            ok = 0;
                }
            }
        }
    }
    CHECK(ok);
}

/* A queued volume and frequency wait for the end of the segment. */
static void test_queued_vol_freq(void)
{
    int16_t d[10] = { 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
    unsigned i;
    int ok = 1;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 10);
    play(0, 0, RATE);
    ari_chmix_set_vol(&cm, 0, 0, LEFT, 0);
    mix(20);
    for (i = 0; i < 20; i++)
        if (acc[2 * i] != (i < 10 ? d[i] * UNITY : 0))
            ok = 0;
    CHECK(ok);

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 10);
    play(0, 0, RATE);
    ari_chmix_set_freq(&cm, 0, 0, 0);       /* stop at the end of this pass */
    mix(20);
    for (i = 0; i < 20; i++)
        if (acc[2 * i] != (i < 10 ? d[i] * UNITY : 0))
            ok = 0;
    CHECK(ok);
}

/* The sound is shortened under a playing channel: no read past the new end. */
static void test_reload_shorter(void)
{
    int16_t d[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    int16_t *p = poisoned16(d, 10);
    unsigned i;
    int ok = 1;

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 10);
    play(0, 0, RATE);
    mix(6);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, p, 4);
    mix(10);
    for (i = 0; i < 10; i++)
        if (acc[2 * i] > 10 * UNITY)
            ok = 0;
    CHECK(ok);
    free(p);
}

/* A one-shot is idle once it has played, and says how far it got. */
static void test_idle_position(void)
{
    int16_t d[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };

    setup(4096);
    ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 10);
    CHECK(ari_chmix_idle(&cm, 0) && ari_chmix_position(&cm, 0) == 0);
    CHECK(ari_chmix_idle(&cm, NCH + 1));
    play(0, 0, RATE);
    ari_chmix_set_sound(&cm, 0, ARI_CH_NOSOUND, 0, 0, 0);
    CHECK(!ari_chmix_idle(&cm, 0));
    mix(4);
    CHECK(!ari_chmix_idle(&cm, 0) && ari_chmix_position(&cm, 0) == 4);
    mix(5);
    CHECK(ari_chmix_position(&cm, 0) == 9);
    mix(1);
    CHECK(ari_chmix_idle(&cm, 0) && ari_chmix_position(&cm, 0) == 0);
}

/* A dynamic sound has no data of its own: every channel plays the address
 * and length its set call gives, through the one sound number, as
 * DeliTracker's AHI-NotePlayer plays every note. */
static void test_dynamic(void)
{
    static const int16_t a[4] = { 100, 200, 300, 400 };
    static const int16_t b[2] = { -500, -600 };
    static const int16_t d[4] = { 1, 2, 3, 4 };

    setup(4096);
    CHECK(ari_chmix_load_dynamic(&cm, NSND, ARI_CHS_M16) == ARI_CH_E_RANGE);
    CHECK(ari_chmix_load_dynamic(&cm, 0, 9) == ARI_CH_E_TYPE);
    CHECK(ari_chmix_load_dynamic(&cm, 0, ARI_CHS_M16) == ARI_CH_OK);
    CHECK(snds[0].dynamic && snds[0].data == NULL);
    /* The plain set call on it is silence; the addressed one plays. */
    ari_chmix_set_vol(&cm, 0, FULL, LEFT, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, 0, RATE, ARI_CH_IMM);
    ari_chmix_set_sound(&cm, 0, 0, 0, 4, ARI_CH_IMM);
    CHECK(ari_chmix_idle(&cm, 0));
    ari_chmix_set_sound_at(&cm, 0, 0, a, 4, ARI_CH_IMM);
    ari_chmix_set_vol(&cm, 1, FULL, LEFT, ARI_CH_IMM);
    ari_chmix_set_freq(&cm, 1, RATE, ARI_CH_IMM);
    ari_chmix_set_sound_at(&cm, 1, 0, b, 2, ARI_CH_IMM);
    mix(4);
    /* Channel 0 plays a, channel 1 loops b, both at unity, left. */
    CHECK(acc[0] == (100 - 500) * UNITY && acc[2] == (200 - 600) * UNITY &&
          acc[4] == (300 - 500) * UNITY && acc[6] == (400 - 600) * UNITY);
    CHECK(starts[0] == 1 && starts[1] == 2);
    CHECK(ari_chmix_position(&cm, 0) == 0);  /* a repeated: back at its start */
    /* Queued behind the current segment: b takes over when a ends. */
    ari_chmix_set_sound_at(&cm, 0, 0, b, 2, 0);
    mix(6);
    CHECK(acc[0] == (100 - 500) * UNITY && acc[6] == (400 - 600) * UNITY &&
          acc[8] == 2 * -500 * UNITY && acc[10] == 2 * -600 * UNITY);
    /* No data or no frames is silence, as is a sound that is not dynamic. */
    ari_chmix_set_sound_at(&cm, 1, 0, NULL, 2, ARI_CH_IMM);
    CHECK(ari_chmix_idle(&cm, 1));
    ari_chmix_set_sound_at(&cm, 1, 0, b, 0, ARI_CH_IMM);
    CHECK(ari_chmix_idle(&cm, 1));
    CHECK(ari_chmix_load(&cm, 1, ARI_CHS_M16, d, 4) == ARI_CH_OK);
    ari_chmix_set_sound_at(&cm, 1, 1, b, 2, ARI_CH_IMM);
    CHECK(ari_chmix_idle(&cm, 1));
    ari_chmix_set_sound_at(&cm, 1, NSND, b, 2, ARI_CH_IMM);
    CHECK(ari_chmix_idle(&cm, 1));
    /* Reloading the sound as a plain one silences a channel still on it. */
    CHECK(ari_chmix_load(&cm, 0, ARI_CHS_M16, d, 4) == ARI_CH_OK);
    mix(2);
    CHECK(acc[0] == 0 && ari_chmix_idle(&cm, 0));
    /* Unloading a dynamic sound silences its channels too. */
    CHECK(ari_chmix_load_dynamic(&cm, 2, ARI_CHS_M16) == ARI_CH_OK);
    ari_chmix_set_sound_at(&cm, 0, 2, a, 4, ARI_CH_IMM);
    mix(1);
    CHECK(acc[0] == 100 * UNITY);
    ari_chmix_unload(&cm, 2);
    CHECK(ari_chmix_idle(&cm, 0) && !snds[2].dynamic);
}

/* Unloading a dynamic sound forgets the data a channel had queued for it:
 * loading the number again does not play from the old address. */
static void test_unload_dynamic(void)
{
    int16_t a[4] = { 1, 2, 3, 4 }, b[4] = { 50, 60, 70, 80 };
    uint16_t i;

    setup(4096);
    ari_chmix_load_dynamic(&cm, 0, ARI_CHS_M16);
    ari_chmix_load(&cm, 1, ARI_CHS_M16, a, 4);
    play(0, 1, RATE);                           /* a plays */
    ari_chmix_set_sound_at(&cm, 0, 0, b, 4, 0); /* b queued behind it */
    ari_chmix_unload(&cm, 0);
    ari_chmix_load_dynamic(&cm, 0, ARI_CHS_M16);
    mix(10);
    for (i = 0; i < 4; i++)
        CHECK(acc[2 * i] == a[i] * UNITY);
    for (i = 4; i < 10; i++)                    /* b is gone: silence follows a */
        CHECK(acc[2 * i] == 0);
}

int main(void)
{
    test_step();
    test_gains();
    test_init_load();
    test_loop_and_oneshot();
    test_queued_segment();
    test_long_sound();
    test_resample();
    test_nearest();
    test_loop_pitch();
    test_pause();
    test_bad_calls();
    test_runaway_callback();
    test_queue_on_idle();
    test_queued_carries_phase();
    test_segment_end_lsb();
    test_init_checks();
    test_formats();
    test_two_channels();
    test_fill();
    test_silent_channel();
    test_queued_vol_freq();
    test_reload_shorter();
    test_idle_position();
    test_unload_dynamic();
    test_dynamic();
    return TEST_RESULT();
}
