/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* mixbench: Phase 0 mixer benchmark (throwaway).
 *
 * Mixes N streams in 20 ms quanta for a given length of audio and reports
 * the mix time as a share of the audio time, per configuration. Time comes
 * from ReadEClock, so under volamos --clock-mhz it is emulated time.
 *
 *   mixbench [seconds] [config]
 *
 * seconds defaults to 10 (the stop-condition length); config, if given,
 * runs only that configuration number. Nothing in the timed region calls
 * the OS, so no work is done natively by volamos. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include <ari/core/mix.h>

struct Device *TimerBase;

#define SRC_SECONDS 1     /* each stream loops over this much source audio */
#define MAX_STREAMS 4
#define QUANTUM_MS 20

enum out_kind { OUT_S16, OUT_S8, OUT_S8_DITHER, OUT_PAULA14 };

struct config {
    const char *name;
    int streams;
    int is_s8;
    int stereo;
    uint32_t src_rate, out_rate;
    enum out_kind out;
};

static const struct config configs[] = {
    { "2x s16 stereo 44100 -> 22050 s16 (stop condition)", 2, 0, 1, 44100, 22050, OUT_S16 },
    { "1x s16 stereo 44100 -> 22050 s16", 1, 0, 1, 44100, 22050, OUT_S16 },
    { "4x s16 stereo 44100 -> 22050 s16", 4, 0, 1, 44100, 22050, OUT_S16 },
    { "2x s16 stereo 44100 -> 22050 s8 truncate", 2, 0, 1, 44100, 22050, OUT_S8 },
    { "2x s16 stereo 44100 -> 22050 s8 dither", 2, 0, 1, 44100, 22050, OUT_S8_DITHER },
    { "2x s16 stereo 44100 -> 28867 paula14", 2, 0, 1, 44100, 28867, OUT_PAULA14 },
    { "2x s8 mono 22050 -> 22050 s8 truncate (direct)", 2, 1, 0, 22050, 22050, OUT_S8 },
    { "2x s16 stereo 22050 -> 22050 s16 (direct)", 2, 0, 1, 22050, 22050, OUT_S16 },
};

#define NCONFIGS (sizeof(configs) / sizeof(configs[0]))

static void *src_data[MAX_STREAMS];
static uint32_t src_frames;

static int32_t *acc;
static void *out_a, *out_b, *out_c, *out_d;

static void fill_noise(void *buf, uint32_t bytes, uint32_t seed)
{
    uint8_t *p = buf;
    uint32_t i;

    for (i = 0; i < bytes; i++) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = (uint8_t)(seed >> 24);
    }
}

static uint64_t eclock_now(void)
{
    struct EClockVal ev;

    ReadEClock(&ev);
    return ((uint64_t)ev.ev_hi << 32) | ev.ev_lo;
}

static const struct ari_mix_ops *bench_ops = ARI_MIX_OPS_BEST;

static void run(const struct config *c, uint32_t seconds)
{
    const struct ari_mix_ops *ops = bench_ops;
    void (*mix)(int32_t *, struct ari_mix_src *, uint32_t);
    struct ari_mix_src src[MAX_STREAMS];
    uint32_t quantum = c->out_rate * QUANTUM_MS / 1000;
    uint32_t quanta = seconds * 1000 / QUANTUM_MS;
    uint32_t dither = 0x12345678u;
    int linear = c->src_rate != c->out_rate;
    uint64_t total = 0, worst = 0;
    uint32_t efreq, q, pct10;
    struct EClockVal ev;
    int s;

    if (c->is_s8)
        mix = c->stereo ? (linear ? ops->mix_s8_stereo_linear : ops->mix_s8_stereo)
                        : (linear ? ops->mix_s8_mono_linear : ops->mix_s8_mono);
    else
        mix = c->stereo ? (linear ? ops->mix_s16_stereo_linear : ops->mix_s16_stereo)
                        : (linear ? ops->mix_s16_mono_linear : ops->mix_s16_mono);

    for (s = 0; s < c->streams; s++) {
        src[s].data = src_data[s];
        src[s].pos = 0;
        src[s].step = (uint32_t)(((uint64_t)c->src_rate << 16) / c->out_rate);
        src[s].gain_l = (int16_t)(3000 + s * 100);  /* not unity, per targets.md */
        src[s].gain_r = (int16_t)(2800 - s * 100);
    }

    efreq = ReadEClock(&ev);

    for (q = 0; q < quanta; q++) {
        uint64_t t0 = eclock_now(), dt;

        memset(acc, 0, quantum * 2 * sizeof(int32_t));
        for (s = 0; s < c->streams; s++) {
            /* Wrap to the start of the looping source buffer. */
            if ((src[s].pos >> 16) + ari_mix_frames_needed(&src[s], quantum) + 1 > src_frames)
                src[s].pos &= 0xffff;
            mix(acc, &src[s], quantum);
        }
        switch (c->out) {
        case OUT_S16:
            ops->out_s16(out_a, acc, quantum);
            break;
        case OUT_S8:
            ops->out_s8(out_a, out_b, acc, quantum, NULL);
            break;
        case OUT_S8_DITHER:
            ops->out_s8(out_a, out_b, acc, quantum, &dither);
            break;
        case OUT_PAULA14:
            ops->out_paula14(out_a, out_b, out_c, out_d, acc, quantum);
            break;
        }

        dt = eclock_now() - t0;
        total += dt;
        if (dt > worst)
            worst = dt;
    }

    /* CPU share = mix time / audio time, in tenths of a percent. */
    pct10 = (uint32_t)(total * 1000 / ((uint64_t)efreq * seconds));
    printf("%-52s %3lu.%lu%%  worst quantum %lu us of %lu us\n", c->name,
           (unsigned long)(pct10 / 10), (unsigned long)(pct10 % 10),
           (unsigned long)(worst * 1000000 / efreq),
           (unsigned long)(QUANTUM_MS * 1000));
}

/* The loops measured: the best table for the CPU, or the C with a third
 * argument "c". */
int main(int argc, char **argv)
{
    struct timerequest tr;
    uint32_t seconds = argc > 1 ? (uint32_t)atoi(argv[1]) : 10;
    int only = argc > 2 ? atoi(argv[2]) : -1;

    if (argc > 3 && !strcmp(argv[3], "c"))
        bench_ops = &ari_mix_ops_c;
    uint32_t max_quantum = 48000 * QUANTUM_MS / 1000;
    unsigned i;
    int s;

    if (seconds == 0)
        seconds = 1;

    memset(&tr, 0, sizeof(tr));
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_ECLOCK, &tr.tr_node, 0) != 0) {
        printf("mixbench: cannot open timer.device\n");
        return 20;
    }
    TimerBase = tr.tr_node.io_Device;

    /* Largest source: 16-bit stereo at 44.1 kHz. */
    src_frames = 44100 * SRC_SECONDS;
    for (s = 0; s < MAX_STREAMS; s++) {
        src_data[s] = malloc(src_frames * 4);
        if (!src_data[s]) {
            printf("mixbench: out of memory\n");
            return 20;
        }
        fill_noise(src_data[s], src_frames * 4, 100 + s);
    }
    acc = malloc(max_quantum * 2 * sizeof(int32_t));
    out_a = malloc(max_quantum * 4);
    out_b = malloc(max_quantum);
    out_c = malloc(max_quantum);
    out_d = malloc(max_quantum);
    if (!acc || !out_a || !out_b || !out_c || !out_d) {
        printf("mixbench: out of memory\n");
        return 20;
    }

    printf("mixbench: %lu s of audio per configuration, %d ms quanta\n",
           (unsigned long)seconds, QUANTUM_MS);
    for (i = 0; i < NCONFIGS; i++)
        if (only < 0 || (unsigned)only == i)
            run(&configs[i], seconds);

    CloseDevice(&tr.tr_node);
    return 0;
}
