/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * enginebench PASSES [RATE]
 *
 * Runs the core engine alone: one 16-bit stereo stream at RATE (default
 * 22050) mixed to a 22,050 Hz output in 441-frame passes, with the ring
 * topped up before each pass. No OS calls in the loop, so volamos
 * --clock-mhz gives the engine's own cycles per pass.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ari/core/engine.h>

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

int main(int argc, char **argv)
{
    long passes = argc > 1 ? atol(argv[1]) : 100;
    uint32_t rate = argc > 2 ? (uint32_t)atol(argv[2]) : 22050;
    struct ari_output_info info;
    struct ari_stream_params p;
    struct ari_out_block blk;
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    int32_t err;
    long i;
    uint32_t w = 0;

    for (i = 0; i < 4096 * 2; i++)
        src[i] = (int16_t)(i * 37);
    ari_engine_init(&e, &ops);
    memset(&info, 0, sizeof(info));
    info.rate = 22050;
    info.quantum = 441;
    info.layout = ARI_OUT_S16_STEREO;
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
    memset(&blk, 0, sizeof(blk));
    blk.plane[0] = out;
    blk.frames = 441;
    for (i = 0; i < passes; i++) {
        w += ari_ring_write(s->ring, (uint8_t *)src + w % sizeof(src),
                            ari_ring_space(s->ring) < sizeof(src) - w % sizeof(src)
                                ? ari_ring_space(s->ring) : sizeof(src) - w % sizeof(src));
        ari_engine_mix(&e, o, &blk);
    }
    printf("enginebench: %ld passes, stream at %lu, underruns %lu\n", passes,
           (unsigned long)s->position, (unsigned long)s->underruns);
    ari_engine_free(&e, 1);
    return 0;
}
