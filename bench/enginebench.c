/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * enginebench PASSES [RATE [OUT [c]]]
 *
 * Runs the core engine alone: one 16-bit stereo stream at RATE (default
 * 22050) mixed to a 22,050 Hz output in 441-frame passes, with the ring
 * topped up before each pass. No OS calls in the loop, so volamos
 * --clock-mhz gives the engine's own cycles per pass. OUT is the output
 * stage: s16 (default), s8, s8d (dithered), p14 (Paula 14-bit) or p14c
 * (14-bit through a calibration table).
 *
 * On the Amiga it also prints the microseconds a pass of ari_engine_mix took
 * (not the ring's top-up before it), from ReadEClock:
 * emulated time under Copperline (cycle-exact, with the machine's chip RAM)
 * and under volamos --clock-mhz.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ari/core/engine.h>
#include <ari/core/paula.h>

#ifdef __m68k__
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

struct Device *TimerBase;

/* The low word of the E-clock: a pass is a few thousand ticks, so a
 * difference of two reads is right across a wrap and needs no 64-bit
 * arithmetic. */
static uint32_t eclock_lo(uint32_t *freq)
{
    struct EClockVal ev;

    *freq = ReadEClock(&ev);
    return ev.ev_lo;
}
#endif

static void *b_alloc(void *ctx, uint32_t n) { (void)ctx; return calloc(1, n); }
static void b_free(void *ctx, void *p) { (void)ctx; free(p); }
static uint32_t b_now(void *ctx) { (void)ctx; return 0; }
static void b_signal(void *ctx, void *o, uint32_t m) { (void)ctx; (void)o; (void)m; }
static void b_notify(void *ctx, struct ari_notify *n) { (void)ctx; (void)n; }

static const struct ari_core_ops ops = {
    ARI_CORE_OPS_VERSION, NULL, b_alloc, b_free, b_now, b_signal, b_notify
};

static int16_t src[4096 * 2];
static int16_t out[441 * 2];
static uint16_t cal[65536];
static uint8_t steps[256];

int main(int argc, char **argv)
{
    long passes = argc > 1 ? atol(argv[1]) : 100;
    uint32_t rate = argc > 2 ? (uint32_t)atol(argv[2]) : 22050;
    const char *stage = argc > 3 ? argv[3] : "s16";
    uint32_t layout = !strncmp(stage, "p14", 3) ? ARI_OUT_PAULA14
                    : !strncmp(stage, "s8", 2) ? ARI_OUT_S8_SPLIT : ARI_OUT_S16_STEREO;
    struct ari_output_info info;
    struct ari_stream_params p;
    struct ari_out_block blk;
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    int32_t err;
    long i;
    uint32_t w = 0;
#ifdef __m68k__
    struct timerequest tr;
    uint32_t efreq = 0, ticks = 0, t0 = 0;
    int c_loops = 0;
#endif

    for (i = 0; i < 4096 * 2; i++)
        src[i] = (int16_t)(i * 37);
    ari_engine_init(&e, &ops);
    e.no_copy_pass = 1;                   /* time the mix loop and the output stage */
    if (argc > 4 && !strcmp(argv[4], "c")) {
        e.mix = &ari_mix_ops_c;           /* the C loops, for comparison */
#ifdef __m68k__
        c_loops = 1;
#endif
    }
    memset(&info, 0, sizeof(info));
    info.rate = 22050;
    info.quantum = 441;
    info.layout = layout;
    o = ari_engine_add_output(&e, "bench", ARI_ST_ACTIVE, &info);
    memset(&p, 0, sizeof(p));
    p.format = ARI_FMT_S16_STEREO;
    p.rate = rate;
    p.gain = 4096;
    s = ari_engine_open_stream(&e, &p, &err);
    if (!o || !s) {
        printf("enginebench: setup failed\n");
        return 20;
    }
    if (!strcmp(stage, "p14c")) {
        memset(steps, 60, sizeof(steps));
        ari_paula_cal_table(steps, cal);
        o->cal[0] = o->cal[1] = cal;
    }
    o->dither = !strcmp(stage, "s8d");
    memset(&blk, 0, sizeof(blk));
    blk.plane[0] = out;
    blk.plane[1] = (int8_t *)out + 441;
    blk.plane[2] = (int8_t *)out + 882;
    blk.plane[3] = (int8_t *)out + 1323;
    blk.frames = 441;
#ifdef __m68k__
    memset(&tr, 0, sizeof(tr));
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_ECLOCK, &tr.tr_node, 0) == 0)
        TimerBase = tr.tr_node.io_Device;
    else
        printf("enginebench: no timer.device, so no timing\n");
#endif
    for (i = 0; i < passes; i++) {
        w += ari_ring_write(s->ring, (uint8_t *)src + w % sizeof(src),
                            ari_ring_space(s->ring) < sizeof(src) - w % sizeof(src)
                                ? ari_ring_space(s->ring) : sizeof(src) - w % sizeof(src));
#ifdef __m68k__
        if (TimerBase)
            t0 = eclock_lo(&efreq);
#endif
        ari_engine_mix(&e, o, &blk);
#ifdef __m68k__
        if (TimerBase)
            ticks += eclock_lo(&efreq) - t0;    /* the mix alone, not the ring's top-up */
#endif
    }
#ifdef __m68k__
    if (TimerBase) {
        /* us a pass = ticks * 1,000,000 / efreq / passes, in 32 bits: a pass
         * is some thousand ticks, so ticks / passes * 1000 fits. */
        printf("enginebench: %lu us a pass (%s, %lu Hz, %s)\n",
               (unsigned long)(ticks / (uint32_t)passes * 1000 / (efreq / 1000)), stage,
               (unsigned long)rate, c_loops ? "C loops" : "best loops");
        CloseDevice(&tr.tr_node);
    }
#endif
    printf("enginebench: %ld passes, stream at %lu, underruns %lu\n", passes,
           (unsigned long)s->position, (unsigned long)s->underruns);
    ari_engine_free(&e, 1);
    return 0;
}
