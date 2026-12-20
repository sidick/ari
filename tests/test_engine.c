/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <stdlib.h>
#include <string.h>

#include <ari/core/engine.h>

#include "test.h"
#include "mix_vectors.h"

/* ---- fake OS ------------------------------------------------------------ */

static uint32_t clock_us, pass_cost_us, allocs, signals, notifies;
static struct ari_notify last_notify;

static void *t_alloc(void *ctx, uint32_t bytes)
{
    (void)ctx;
    allocs++;
    return calloc(1, bytes);
}

static void t_free(void *ctx, void *p)
{
    (void)ctx;
    if (p)
        allocs--;
    free(p);
}

/* Each pass reads the clock twice; the second read is pass_cost_us later. */
static uint32_t t_now(void *ctx)
{
    static int odd;

    (void)ctx;
    odd = !odd;
    if (!odd)
        clock_us += pass_cost_us;
    return clock_us;
}

static void t_signal(void *ctx, void *owner, uint32_t mask)
{
    (void)ctx;
    (void)owner;
    (void)mask;
    signals++;
}

static void t_notify(void *ctx, struct ari_notify *n)
{
    (void)ctx;
    notifies++;
    last_notify = *n;
}

static const struct ari_core_ops ops = {
    ARI_CORE_OPS_VERSION, NULL, t_alloc, t_free, t_now, t_signal, t_notify
};

static struct ari_output *add_out(struct ari_engine *e, uint32_t rate, uint32_t quantum)
{
    struct ari_output_info info;

    memset(&info, 0, sizeof(info));
    info.rate = rate;
    info.quantum = quantum;
    info.layout = ARI_OUT_S16_STEREO;
    return ari_engine_add_output(e, "test", ARI_ST_ACTIVE, &info);
}

static struct ari_stream_params params(uint32_t format, uint32_t rate)
{
    struct ari_stream_params p;

    memset(&p, 0, sizeof(p));
    p.format = format;
    p.rate = rate;
    p.gain = 4096;
    p.sigmask = 1;
    return p;
}

static void mix_into(struct ari_engine *e, struct ari_output *o, int16_t *dst)
{
    struct ari_out_block blk;

    memset(&blk, 0, sizeof(blk));
    blk.plane[0] = dst;
    blk.frames = o->quantum;
    ari_engine_mix(e, o, &blk);
}

/* ---- tests ------------------------------------------------------------- */

/* Two streams at different formats and rates, gains and pans, through the
 * master gain, compared with the Python model over several passes. The
 * client side keeps the rings topped up between passes. */
static void test_engine_model(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *a, *b;
    struct ari_stream_params p;
    static int16_t out[ENG_QUANTUM * ENG_PASSES * 2];
    uint32_t wa = 0, wb = 0, pass;
    int32_t err;

    ari_engine_init(&e, &ops);
    o = add_out(&e, ENG_RATE, ENG_QUANTUM);
    CHECK(o != NULL);
    p = params(ARI_FMT_S16_STEREO, 22050);
    p.gain = 3000;
    p.pan = -1024;
    a = ari_engine_open_stream(&e, &p, &err);
    p = params(ARI_FMT_S8_MONO, 11025);
    p.gain = 5000;
    p.pan = 2048;
    b = ari_engine_open_stream(&e, &p, &err);
    CHECK(a && b && err == ARI_E_OK);
    CHECK(ari_engine_set(&e, o->id, ARI_A_GAIN, ENG_MASTER) == ARI_E_OK);

    for (pass = 0; pass < ENG_PASSES; pass++) {
        wa += ari_ring_write(a->ring, (const uint8_t *)eng_in_s16 + wa,
                             sizeof(eng_in_s16) - wa);
        wb += ari_ring_write(b->ring, (const uint8_t *)eng_in_s8 + wb,
                             sizeof(eng_in_s8) - wb);
        mix_into(&e, o, out + pass * ENG_QUANTUM * 2);
    }
    CHECK(memcmp(out, eng_out, sizeof(out)) == 0);
    CHECK(a->state == ARI_ST_PLAYING && b->state == ARI_ST_PLAYING);
    CHECK(a->position == ENG_QUANTUM * ENG_PASSES);
    CHECK(b->position == ENG_QUANTUM * ENG_PASSES / 2);

    ari_engine_free(&e, 1);
    CHECK(allocs == 0);
}

/* A stream's data wraps round the end of its ring: the output is the same. */
static void test_engine_wrap(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    int16_t src[4096], out[64 * 2];
    uint32_t w = 0, frames = 0, pass, i;
    int32_t err;
    int ok = 1;

    for (i = 0; i < 4096; i++)
        src[i] = (int16_t)(i * 7 - 9000);
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    CHECK(s != NULL);
    /* Odd top-up sizes walk the write position through every alignment. */
    for (pass = 0; pass < 100 && ok; pass++) {
        uint32_t want = ari_ring_space(s->ring);

        if (want > 2 * 37 * (pass % 5 + 1))
            want = 2 * 37 * (pass % 5 + 1);
        if (want < 128 - ari_ring_fill(s->ring))
            want = 128 - ari_ring_fill(s->ring);
        w += ari_ring_write(s->ring, (const uint8_t *)src + w % 8192, want);
        mix_into(&e, o, out);
        for (i = 0; i < 64; i++, frames++)
            if (out[2 * i] != src[frames % 4096] || out[2 * i + 1] != src[frames % 4096])
                ok = 0;
    }
    CHECK(ok);
    CHECK(s->underruns == 0);
    ari_engine_free(&e, 1);
}

/* Draining: a partial last quantum is mixed, then the stream reports drained. */
static void test_engine_drain(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    int16_t src[100], out[64 * 2];
    uint32_t i;
    int32_t err;

    for (i = 0; i < 100; i++)
        src[i] = 1000;
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    CHECK(ari_ring_write(s->ring, src, sizeof(src)) == sizeof(src));
    s->ring->client_flags |= ARI_RING_C_DRAIN;
    mix_into(&e, o, out);
    CHECK(s->state == ARI_ST_PLAYING);
    mix_into(&e, o, out);
    CHECK(out[2 * 35] == 1000 && out[2 * 36] == 0);   /* 100 - 64 = 36 left */
    CHECK(s->state == ARI_ST_DRAINED);
    CHECK(s->ring->server_flags & ARI_RING_DRAINED);
    CHECK(s->position == 100);
    CHECK(ari_ring_fill(s->ring) == 0);
    ari_engine_free(&e, 1);
}

/* A drain ends when the output has played the last frame, not when it
 * is mixed: an output with 100 frames of latency holds the stream in
 * PLAYING for two more 64-frame passes. The position trails the frames
 * mixed by that latency. */
static void test_engine_drain_latency(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_output_info info;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 8000);
    int16_t src[100 * 2], out[64 * 2];
    uint32_t pos;
    int32_t err;

    memset(src, 0, sizeof(src));
    memset(&info, 0, sizeof(info));
    info.rate = 8000;
    info.quantum = 64;
    info.latency_us = 12500;            /* 100 frames */
    info.layout = ARI_OUT_S16_STEREO;
    ari_engine_init(&e, &ops);
    o = ari_engine_add_output(&e, "test", ARI_ST_ACTIVE, &info);
    s = ari_engine_open_stream(&e, &p, &err);
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);               /* 64 mixed, none heard yet */
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 0);
    s->ring->client_flags |= ARI_RING_C_DRAIN;
    mix_into(&e, o, out);               /* the last 36 mixed */
    CHECK(s->position == 100 && s->state == ARI_ST_PLAYING);
    CHECK(!(s->ring->server_flags & ARI_RING_DRAINED));
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 0);
    mix_into(&e, o, out);               /* 64 of the 100 behind it played */
    CHECK(s->state == ARI_ST_PLAYING);
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 64);
    mix_into(&e, o, out);
    CHECK(s->state == ARI_ST_DRAINED && (s->ring->server_flags & ARI_RING_DRAINED));
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 100);
    ari_engine_free(&e, 1);
}

/* A stream that underruns without draining: what it mixed is heard over
 * the output's latency, so the position catches up with it. */
static void test_engine_underrun_position(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_output_info info;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 8000);
    int16_t src[64 * 2], out[64 * 2];
    uint32_t pos;
    int32_t err;

    memset(src, 0, sizeof(src));
    memset(&info, 0, sizeof(info));
    info.rate = 8000;
    info.quantum = 64;
    info.latency_us = 12500;            /* 100 frames */
    info.layout = ARI_OUT_S16_STEREO;
    ari_engine_init(&e, &ops);
    o = ari_engine_add_output(&e, "test", ARI_ST_ACTIVE, &info);
    s = ari_engine_open_stream(&e, &p, &err);
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 0);
    mix_into(&e, o, out);               /* starved: 64 of 100 frames on */
    CHECK(s->state == ARI_ST_UNDERRUN);
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 28);
    mix_into(&e, o, out);
    CHECK(ari_engine_get(&e, s->id, ARI_A_POSITION, &pos) == 0 && pos == 64);
    ari_engine_free(&e, 1);
}

/* Linear resampling through the end of a drain repeats the last frame. */
static void test_engine_drain_linear(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 4000);
    int16_t src[10], out[64 * 2];
    uint32_t i;
    int32_t err;

    for (i = 0; i < 10; i++)
        src[i] = 2000;
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    ari_ring_write(s->ring, src, sizeof(src));
    s->ring->client_flags |= ARI_RING_C_DRAIN;
    mix_into(&e, o, out);
    for (i = 0; i < 20; i++)
        CHECK(out[2 * i] == 2000);
    CHECK(out[2 * 20] == 0);
    CHECK(s->state == ARI_ST_DRAINED && s->position == 10);
    ari_engine_free(&e, 1);
}

static void test_engine_underrun(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 8000);
    int16_t src[64 * 2], out[64 * 2];
    int32_t err;

    memset(src, 0, sizeof(src));
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    mix_into(&e, o, out);
    CHECK(s->state == ARI_ST_WAITING && s->underruns == 0);
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);
    CHECK(s->state == ARI_ST_PLAYING);
    signals = 0;
    mix_into(&e, o, out);
    CHECK(s->state == ARI_ST_UNDERRUN && s->underruns == 1);
    CHECK(signals == 1);
    ari_engine_free(&e, 1);
}

static void test_engine_attrs(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S8_STEREO, 11025);
    uint32_t v;
    int32_t err;

    ari_engine_init(&e, &ops);
    CHECK(ari_engine_open_stream(&e, &p, &err) == NULL && err == ARI_E_NOOUTPUT);
    o = add_out(&e, 22050, 441);
    p.name = "a name longer than thirty-one characters";
    s = ari_engine_open_stream(&e, &p, &err);
    CHECK(s != NULL);
    CHECK(strlen(ari_engine_get_string(&e, s->id, ARI_A_NAME)) == ARI_NAME_LEN - 1);
    CHECK(ari_engine_get(&e, s->id, ARI_A_TYPE, &v) == 0 && v == ARI_OBJ_STREAM);
    CHECK(ari_engine_get(&e, s->id, ARI_A_OUTPUT, &v) == 0 && v == o->id);
    CHECK(ari_engine_get(&e, o->id, ARI_A_DEFAULT, &v) == 0 && v == 1);
    CHECK(ari_engine_get(&e, s->id, ARI_A_BUFFER_MS, &v) == 0 && v >= 40);
    CHECK(ari_engine_set(&e, s->id, ARI_A_PAN, (uint32_t)-4096) == 0);
    CHECK(ari_engine_get(&e, s->id, ARI_A_PAN, &v) == 0 && (int32_t)v == -4096);
    CHECK(ari_engine_set(&e, s->id, ARI_A_PAN, 4097) == ARI_E_BADTAG);
    CHECK(ari_engine_set(&e, s->id, ARI_A_GAIN, 40000) == ARI_E_BADTAG);
    CHECK(ari_engine_set(&e, s->id, ARI_A_RATE, 8000) == ARI_E_READONLY);
    CHECK(ari_engine_set(&e, s->id, ARI_TAG(999), 0) == ARI_E_BADTAG);
    CHECK(ari_engine_set(&e, 12345, ARI_A_GAIN, 0) == ARI_E_NOOBJECT);
    CHECK(ari_engine_remove_output(&e, o) == ARI_E_BUSY);

    p = params(ARI_FMT_S16_STEREO, 3999);
    CHECK(ari_engine_open_stream(&e, &p, &err) == NULL && err == ARI_E_FORMAT);
    p = params(7, 22050);
    CHECK(ari_engine_open_stream(&e, &p, &err) == NULL && err == ARI_E_FORMAT);

    CHECK(ari_engine_next(&e, ARI_OBJ_STREAM, 0) == s->id);
    CHECK(ari_engine_next(&e, ARI_OBJ_STREAM, s->id) == 0);
    CHECK(ari_engine_next(&e, ARI_OBJ_OUTPUT, 0) == o->id);
    ari_engine_close_stream(&e, s, 1);
    CHECK(ari_engine_remove_output(&e, o) == ARI_E_OK);
    ari_engine_free(&e, 1);
    CHECK(allocs == 0);
}

/* A message handle gets one message; events while it is out are merged. */
static void test_engine_notify(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s, *t;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 22050);
    struct ari_notify *n;
    int32_t err;

    ari_engine_init(&e, &ops);
    o = add_out(&e, 22050, 441);
    n = ari_engine_add_notify(&e, NULL, NULL, ARI_EV_ADDED | ARI_EV_CHANGED,
                              1u << ARI_OBJ_STREAM, 0);
    notifies = 0;
    s = ari_engine_open_stream(&e, &p, &err);
    ari_engine_flush(&e);
    CHECK(notifies == 1);
    CHECK(last_notify.sent_events == ARI_EV_ADDED && last_notify.sent_id == s->id &&
          last_notify.sent_count == 1);

    /* Outstanding: two changes to one stream merge, keeping its ID. */
    ari_engine_set(&e, s->id, ARI_A_GAIN, 100);
    ari_engine_set(&e, s->id, ARI_A_MUTE, 1);
    ari_engine_set(&e, o->id, ARI_A_GAIN, 100);     /* an output: not wanted */
    ari_engine_flush(&e);
    CHECK(notifies == 1);
    ari_engine_notify_replied(&e, n);
    ari_engine_flush(&e);
    CHECK(notifies == 2);
    CHECK(last_notify.sent_events == ARI_EV_CHANGED && last_notify.sent_id == s->id &&
          last_notify.sent_count == 2);

    /* Two objects merge to ID 0: re-enumerate. */
    t = ari_engine_open_stream(&e, &p, &err);
    ari_engine_set(&e, s->id, ARI_A_GAIN, 200);
    ari_engine_notify_replied(&e, n);
    ari_engine_flush(&e);
    CHECK(notifies == 3);
    CHECK(last_notify.sent_events == (ARI_EV_ADDED | ARI_EV_CHANGED) &&
          last_notify.sent_id == 0 && last_notify.sent_count == 2);
    (void)t;
    ari_engine_free(&e, 1);
    CHECK(allocs == 0);
}

/* The event hook sees every event as it is posted, whether or not a
 * notify handle wants it, with the engine already changed. */
static uint32_t hook_calls, hook_type, hook_id, hook_event, hook_state;
static struct ari_engine *hook_engine;

static void hook(void *ctx, uint32_t type, uint32_t id, uint32_t event)
{
    CHECK(ctx == (void *)&hook_calls);
    hook_calls++;
    hook_type = type;
    hook_id = id;
    hook_event = event;
    ari_engine_get(hook_engine, id, ARI_A_STATE, &hook_state);
}

static void test_engine_event_hook(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 22050);
    int32_t err;

    ari_engine_init(&e, &ops);
    CHECK(e.on_event == NULL);
    hook_engine = &e;
    e.on_event = hook;
    e.on_event_ctx = &hook_calls;
    hook_calls = 0;
    o = add_out(&e, 22050, 441);
    CHECK(hook_calls == 1 && hook_type == ARI_OBJ_OUTPUT && hook_id == o->id &&
          hook_event == ARI_EV_ADDED && hook_state == ARI_ST_ACTIVE);
    s = ari_engine_open_stream(&e, &p, &err);
    CHECK(hook_calls == 2 && hook_type == ARI_OBJ_STREAM && hook_id == s->id &&
          hook_event == ARI_EV_ADDED);
    ari_engine_set_output_state(&e, o, ARI_ST_TAKEN, "gone");
    CHECK(hook_calls == 3 && hook_event == ARI_EV_STATE && hook_id == o->id &&
          hook_state == ARI_ST_TAKEN);
    ari_engine_set(&e, s->id, ARI_A_GAIN, 100);
    CHECK(hook_calls == 4 && hook_event == ARI_EV_CHANGED && hook_id == s->id);
    ari_engine_close_stream(&e, s, 1);
    CHECK(hook_calls == 5 && hook_event == ARI_EV_REMOVED && hook_type == ARI_OBJ_STREAM);
    /* Without a hook nothing is called; the notifies still work. */
    e.on_event = NULL;
    ari_engine_set(&e, o->id, ARI_A_GAIN, 100);
    CHECK(hook_calls == 5);
    ari_engine_free(&e, 1);
    CHECK(allocs == 0);
}

/* Slow passes switch to nearest-sample, then drop the lowest priority;
 * fast passes recover, step by step. */
static void test_engine_overload(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *hi, *lo;
    struct ari_stream_params p = params(ARI_FMT_S16_STEREO, 11025);
    static int16_t src[8192], out[64 * 2];
    uint32_t i, v;
    int32_t err;

    ari_engine_init(&e, &ops);
    o = add_out(&e, 22050, 64);            /* a quantum is 2902 us */
    p.priority = 5;
    hi = ari_engine_open_stream(&e, &p, &err);
    p.priority = -5;
    lo = ari_engine_open_stream(&e, &p, &err);

    pass_cost_us = 2500;
    for (i = 0; i < ARI_OVERLOAD_UP_PASSES; i++) {
        ari_ring_write(hi->ring, src, ari_ring_space(hi->ring));
        ari_ring_write(lo->ring, src, ari_ring_space(lo->ring));
        mix_into(&e, o, out);
    }
    CHECK(o->overload.level == 1 && !lo->dropped);
    for (i = 0; i < ARI_OVERLOAD_UP_PASSES; i++) {
        ari_ring_write(hi->ring, src, ari_ring_space(hi->ring));
        ari_ring_write(lo->ring, src, ari_ring_space(lo->ring));
        mix_into(&e, o, out);
    }
    CHECK(o->overload.level == 2 && lo->dropped && !hi->dropped);
    CHECK(ari_engine_get(&e, lo->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_DROPPED);
    /* The top level: one stream always plays. */
    for (i = 0; i < 3 * ARI_OVERLOAD_UP_PASSES; i++) {
        ari_ring_write(hi->ring, src, ari_ring_space(hi->ring));
        ari_ring_write(lo->ring, src, ari_ring_space(lo->ring));
        mix_into(&e, o, out);
    }
    CHECK(o->overload.level == 2 && !hi->dropped);
    /* Raise lo above hi: they change places on the next pass. */
    CHECK(ari_engine_set(&e, lo->id, ARI_A_PRIORITY, 10) == 0);
    ari_ring_write(hi->ring, src, ari_ring_space(hi->ring));
    ari_ring_write(lo->ring, src, ari_ring_space(lo->ring));
    mix_into(&e, o, out);
    CHECK(hi->dropped && !lo->dropped);
    CHECK(ari_engine_set(&e, lo->id, ARI_A_PRIORITY, -5) == 0);

    pass_cost_us = 100;
    for (i = 0; i < ARI_OVERLOAD_DOWN_PASSES; i++) {
        ari_ring_write(hi->ring, src, ari_ring_space(hi->ring));
        ari_ring_write(lo->ring, src, ari_ring_space(lo->ring));
        mix_into(&e, o, out);
    }
    CHECK(o->overload.level == 1 && !lo->dropped && !hi->dropped);
    CHECK(ari_engine_get(&e, lo->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_PLAYING);
    pass_cost_us = 0;
    ari_engine_free(&e, 1);
}

/* A step of 2.0 in nearest mode moves past one more frame than it reads:
 * with only the frames read in the ring, the pass must wait, not consume
 * frames that were never written. */
static void test_engine_fast_step(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 44100);
    static int16_t src[256], out[64 * 2];
    uint32_t i;
    int32_t err;

    for (i = 0; i < 256; i++)
        src[i] = (int16_t)i;
    ari_engine_init(&e, &ops);
    o = add_out(&e, 22050, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    o->overload.level = 1;
    ari_ring_write(s->ring, src, 127 * 2);
    mix_into(&e, o, out);
    CHECK(ari_ring_fill(s->ring) == 127 * 2 && s->state == ARI_ST_WAITING);
    ari_ring_write(s->ring, src + 127, 2);
    mix_into(&e, o, out);
    CHECK(ari_ring_fill(s->ring) == 0 && s->state == ARI_ST_PLAYING);
    CHECK(out[0] == 0 && out[2 * 63] == 126);
    ari_engine_free(&e, 1);
}

/* An output that loses its hardware keeps mixing; its playing streams
 * report SILENCED, with one state event when silenced and one when heard
 * again, and a waiting stream is unaffected. */
static void test_engine_silenced(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s, *w;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    struct ari_notify *n;
    int16_t src[64] = { 0 }, out[64 * 2];
    uint32_t v, pos;
    int32_t err;

    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 32);
    s = ari_engine_open_stream(&e, &p, &err);
    w = ari_engine_open_stream(&e, &p, &err);
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);
    n = ari_engine_add_notify(&e, NULL, NULL, ARI_EV_STATE, 1u << ARI_OBJ_STREAM, 0);
    ari_engine_flush(&e);
    notifies = 0;

    ari_engine_set_output_state(&e, o, ARI_ST_TAKEN, "taken by another program");
    ari_engine_flush(&e);
    CHECK(notifies == 1 && last_notify.sent_id == s->id &&
          last_notify.sent_events == ARI_EV_STATE);
    CHECK(ari_engine_get(&e, s->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_SILENCED);
    CHECK(ari_engine_get(&e, w->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_WAITING);
    CHECK(ari_engine_get(&e, o->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_TAKEN);
    CHECK(strcmp(ari_engine_get_string(&e, o->id, ARI_A_REASON),
                 "taken by another program") == 0);
    pos = s->position;
    mix_into(&e, o, out);
    CHECK(s->position == pos + 32);         /* still consuming */

    /* TAKEN to RELEASED: still silent, no stream event. */
    ari_engine_notify_replied(&e, n);
    ari_engine_set_output_state(&e, o, ARI_ST_RELEASED, NULL);
    ari_engine_flush(&e);
    CHECK(notifies == 1);
    CHECK(ari_engine_get(&e, o->id, ARI_A_RELEASE, &v) == 0 && v == 1);
    CHECK(ari_engine_set(&e, o->id, ARI_A_RELEASE, 0) == ARI_E_BADTAG);

    /* Back: heard again. Streams can still open on it meanwhile. */
    ari_engine_set_output_state(&e, o, ARI_ST_ACTIVE, NULL);
    ari_engine_flush(&e);
    CHECK(notifies == 2 && last_notify.sent_id == s->id);
    CHECK(ari_engine_get(&e, s->id, ARI_A_STATE, &v) == 0 && v == ARI_ST_PLAYING);
    ari_engine_set_output_state(&e, o, ARI_ST_STANDBY, NULL);
    CHECK(ari_engine_open_stream(&e, &p, &err) != NULL);
    ari_engine_free(&e, 1);
    CHECK(allocs == 0);
}

/* Meters: a sustained level reads as itself, after the stream's gain for
 * the stream and after the master for the output, then falls when the
 * sound stops. They sample every fourth frame, so a level held for less
 * than four frames can be missed. */
static void test_engine_meters(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    int16_t src[64], out[64 * 2];
    uint32_t i, v;
    int32_t err;

    for (i = 0; i < 64; i++)
        src[i] = (int16_t)(i & 1 ? -10000 : 10000);
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    p.gain = 2048;
    s = ari_engine_open_stream(&e, &p, &err);
    ari_engine_set(&e, o->id, ARI_A_GAIN, 2048);
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);
    CHECK(ari_engine_get(&e, s->id, ARI_A_PEAK_LEFT, &v) == 0 && v == 5000);
    CHECK(ari_engine_get(&e, s->id, ARI_A_PEAK_RIGHT, &v) == 0 && v == 5000);
    CHECK(ari_engine_get(&e, o->id, ARI_A_PEAK_LEFT, &v) == 0 && v == 2500);
    memset(src, 0, sizeof(src));
    ari_ring_write(s->ring, src, sizeof(src));
    mix_into(&e, o, out);
    CHECK(ari_engine_get(&e, s->id, ARI_A_PEAK_LEFT, &v) == 0 && v < 5000 && v > 4000);
    CHECK(ari_engine_get(&e, o->id, ARI_A_PEAK_LEFT, &v) == 0 && v < 2500 && v > 2000);
    ari_engine_free(&e, 1);
}

/* Freeing with the rings kept leaves them untouched: a client may already
 * have freed a ring the shell marked closed. */
static void test_engine_keep_rings(void)
{
    struct ari_engine e;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    struct ari_stream *s;
    struct ari_ring *r, copy;
    int32_t err;

    ari_engine_init(&e, &ops);
    add_out(&e, 8000, 64);
    s = ari_engine_open_stream(&e, &p, &err);
    r = s->ring;
    r->server_flags = ARI_RING_CLOSED;
    copy = *r;
    ari_engine_free(&e, 0);
    CHECK(memcmp(&copy, r, sizeof(copy)) == 0);
    CHECK(allocs == 1);
    t_free(NULL, r);
}

/* An output with no streams writes silence. */
static void test_engine_silence(void)
{
    struct ari_engine e;
    struct ari_output *o;
    int16_t out[64 * 2];
    uint32_t i;
    int ok = 1;

    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    memset(out, 0x55, sizeof(out));
    mix_into(&e, o, out);
    for (i = 0; i < 64 * 2; i++)
        ok &= out[i] == 0;
    CHECK(ok);
    ari_engine_free(&e, 1);
}

/* Master gain splits its multiply: check it against 64-bit arithmetic. */
static void test_engine_master(void)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *s;
    struct ari_stream_params p = params(ARI_FMT_S16_MONO, 8000);
    int16_t src[64], out[64 * 2];
    static const uint16_t gains[] = { 0, 1, 4095, 4097, 12345, 32767 };
    uint32_t g, i;
    int32_t err;
    int ok = 1;

    for (i = 0; i < 64; i++)
        src[i] = (int16_t)((i * 1031) - 32768);
    ari_engine_init(&e, &ops);
    o = add_out(&e, 8000, 64);
    p.gain = 32767;
    s = ari_engine_open_stream(&e, &p, &err);
    for (g = 0; g < sizeof(gains) / sizeof(gains[0]); g++) {
        ari_engine_set(&e, o->id, ARI_A_GAIN, gains[g]);
        ari_ring_write(s->ring, src, sizeof(src));
        mix_into(&e, o, out);
        for (i = 0; i < 64; i++) {
            int64_t a = (int64_t)src[i] * 32767;

            if (a > (1 << 27))
                a = 1 << 27;
            if (a < -(1 << 27))
                a = -(1 << 27);
            a = (a * gains[g]) >> 24;
            if (a > 32767)
                a = 32767;
            if (a < -32768)
                a = -32768;
            if (out[2 * i] != a)
                ok = 0;
        }
    }
    CHECK(ok);
    ari_engine_free(&e, 1);
}

/* Rate snap: a 22,050 Hz stream on Paula's 22,030 Hz output is resampled
 * by default and plays at the output's rate, through the direct loop, with
 * the output's snap on. */
static void test_ratesnap(void)
{
    struct ari_engine e;
    struct ari_output *o, *o2;
    struct ari_stream *s;
    struct ari_stream_params p;
    static int16_t src[500 * 2], out[440 * 2];
    uint32_t i;
    int ok = 1;
    int32_t err;

    for (i = 0; i < 500; i++) {
        src[2 * i] = (int16_t)i;
        src[2 * i + 1] = (int16_t)-(int32_t)i;
    }
    ari_engine_init(&e, &ops);
    o = add_out(&e, 22030, 440);
    o2 = add_out(&e, 22050, 440);
    p = params(ARI_FMT_S16_STEREO, 22050);
    s = ari_engine_open_stream(&e, &p, &err);
    CHECK(o && o2 && s && s->out == o);
    CHECK(s->step != 0x10000);                      /* resampled by default */

    ari_output_set_ratesnap(&e, o, 1);
    CHECK(s->step == 0x10000);                      /* within 0.2%: direct */
    ari_output_set_ratesnap(&e, o, 0);
    CHECK(s->step != 0x10000);
    ari_output_set_ratesnap(&e, o, 1);

    /* One pass: the source frames come out as they are. */
    CHECK(ari_ring_write(s->ring, (const uint8_t *)src, sizeof(src)) == sizeof(src));
    mix_into(&e, o, out);
    for (i = 0; i < 440; i++)
        if (out[2 * i] != (int16_t)i || out[2 * i + 1] != (int16_t)-(int32_t)i)
            ok = 0;
    CHECK(ok);
    CHECK(s->position == 440);

    /* Moving it to an output with snap off resamples again, and one at
     * exactly its rate is direct either way. */
    CHECK(ari_engine_set(&e, s->id, ARI_A_OUTPUT, o2->id) == ARI_E_OK);
    CHECK(s->out == o2 && s->step == 0x10000);
    ari_output_set_ratesnap(&e, o2, 1);
    CHECK(s->step == 0x10000);
    CHECK(ari_engine_set(&e, s->id, ARI_A_OUTPUT, o->id) == ARI_E_OK);
    CHECK(s->step == 0x10000);                      /* o has snap on */
    ari_output_set_ratesnap(&e, o, 0);
    CHECK(s->step != 0x10000);

    /* Opened with snap on, then snap off: the ring fits the exact step too. */
    ari_output_set_ratesnap(&e, o, 1);
    p = params(ARI_FMT_S16_STEREO, 22050);
    {
        struct ari_stream *t = ari_engine_open_stream(&e, &p, &err);

        CHECK(t && t->step == 0x10000);
        ari_output_set_ratesnap(&e, o, 0);
        CHECK(t->step != 0x10000);
        CHECK(ari_engine_set(&e, t->id, ARI_A_OUTPUT, o2->id) == ARI_E_OK);
    }

    /* A stream well away from the output's rate (2%) is never snapped. */
    p = params(ARI_FMT_S16_STEREO, 22500);
    ari_output_set_ratesnap(&e, o, 1);
    {
        struct ari_stream *far = ari_engine_open_stream(&e, &p, &err);

        CHECK(far && far->rate == 22500 && far->step != 0x10000);
    }
    ari_engine_free(&e, 1);
}

/* The first stream of a pass stores into the accumulator, not clear-then-add:
 * every output is the same as with the add loops only, over a mix of first
 * streams (direct, resampled, mono, a stream that underruns, a second
 * stream that adds, silence, and from 8 on at overload level 1, where the
 * nearest-frame loop runs: one stream, a 44.1 kHz one, two resampled
 * streams (store then add), and a ring that runs dry (a short tail)). */
/* Where run_store_case() notes the meters after every pass (the output's two
 * and the first stream's two), if set. */
static uint32_t *store_meters;

static void run_store_case(const struct ari_mix_ops *table, int which, int16_t *out)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *a, *b = NULL;
    struct ari_stream_params p;
    static int16_t in[3000 * 2];
    uint32_t i, pass;
    int32_t err;

    for (i = 0; i < 3000 * 2; i++)
        in[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
    ari_engine_init(&e, &ops);
    e.mix = table;
    o = add_out(&e, 22030, 100);
    p = params(which == 2 ? ARI_FMT_S16_MONO : ARI_FMT_S16_STEREO,
               which == 1 || which == 8 || which == 10 || which == 11 ? 22050
               : which == 4 || which == 9 ? 44100 : 22030);
    p.gain = 3000;
    a = ari_engine_open_stream(&e, &p, &err);
    if (which >= 8)
        o->overload.level = 1;                  /* resampled streams play the nearest frame */
    if (which == 6)
        a->dropped = 1;                         /* the first is dropped: time passes, no sound */
    if (which == 3 || which == 6 || which == 7 || which == 10) {    /* a second stream that adds */
        p = params(ARI_FMT_S16_STEREO, which == 10 ? 22050 : 22030);    /* 10: nearest too */
        p.gain = 2000;
        b = ari_engine_open_stream(&e, &p, &err);
    }
    for (pass = 0; pass < 8; pass++) {
        if (which == 7)                         /* case 7: the first never has any */
            ;
        else if (which == 12) {                 /* 12: a direct stream drains, the last pass short */
            if (pass < 3)
                ari_ring_write(a->ring, (const uint8_t *)in + pass * 400, 800);
            else if (pass == 3) {
                ari_ring_write(a->ring, (const uint8_t *)in + pass * 400, 120);
                a->ring->client_flags |= ARI_RING_C_DRAIN;
            }
        } else if ((which != 5 && which != 11) || pass != 3)  /* 5, 11: the ring runs dry once */
            ari_ring_write(a->ring, (const uint8_t *)in + pass * 400,
                           (which == 5 || which == 11) && pass > 3 ? 1200 : 800);
        if (b)
            ari_ring_write(b->ring, (const uint8_t *)in + 1000 + pass * 400, 800);
        mix_into(&e, o, out + pass * 200);
        if (store_meters) {
            store_meters[pass * 4] = o->peak_l;
            store_meters[pass * 4 + 1] = o->peak_r;
            store_meters[pass * 4 + 2] = a->peak_l;
            store_meters[pass * 4 + 3] = a->peak_r;
        }
    }
    ari_engine_free(&e, 1);
}

/* The Paula output stages that do the meter's scan as they go: the same
 * planes, dither state and meters, pass by pass, as with those entries
 * removed, for the 8-bit stage plain and dithered and the 14-bit plain and
 * calibrated, through both tables. `kind`: 0 to 3 in that order. */
static void run_paula_case(const struct ari_mix_ops *table, int kind, int8_t *planes,
                           uint32_t *meters)
{
    static uint16_t cal[65536];
    static int16_t in[6 * 100 * 2];
    struct ari_engine e;
    struct ari_output *o;
    struct ari_output_info info;
    struct ari_stream *a;
    struct ari_stream_params p;
    struct ari_out_block blk;
    uint32_t i, pass;
    int32_t err;

    for (i = 0; i < 65536; i++)
        cal[i] = (uint16_t)(i * 40503u + 11);
    for (i = 0; i < sizeof(in) / sizeof(in[0]); i++)
        in[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
    ari_engine_init(&e, &ops);
    e.mix = table;
    memset(&info, 0, sizeof(info));
    info.rate = 22050;
    info.quantum = 99;                          /* three frames over a turn of four */
    info.layout = kind < 2 ? ARI_OUT_S8_SPLIT : ARI_OUT_PAULA14;
    o = ari_engine_add_output(&e, "test", ARI_ST_ACTIVE, &info);
    o->dither = kind == 1;
    o->dither_state = 0x2545f491;
    if (kind == 3)
        o->cal[0] = o->cal[1] = cal;
    p = params(ARI_FMT_S16_STEREO, 22050);
    p.gain = 9000;                              /* loud enough to clip now and then */
    a = ari_engine_open_stream(&e, &p, &err);
    for (pass = 0; pass < 6; pass++) {
        ari_ring_write(a->ring, (const uint8_t *)in + pass * 396, 396);
        memset(&blk, 0, sizeof(blk));
        for (i = 0; i < 4; i++)
            blk.plane[i] = planes + (pass * 4 + i) * 100;
        blk.frames = o->quantum;
        ari_engine_mix(&e, o, &blk);
        meters[pass * 3] = o->peak_l;
        meters[pass * 3 + 1] = o->peak_r;
        meters[pass * 3 + 2] = o->dither_state;
    }
    ari_engine_free(&e, 1);
}

static void test_paula_peak_equivalence(void)
{
    const struct ari_mix_ops *tables[2] = { &ari_mix_ops_c, ARI_MIX_OPS_BEST };
    static int8_t x[6 * 4 * 100], y[6 * 4 * 100];
    uint32_t mx[6 * 3], my[6 * 3];
    int kind, t, i, clipped;

    for (t = 0; t < 2; t++) {
        struct ari_mix_ops without = *tables[t];

        without.out_s8_peak = NULL;
        without.out_paula14_peak = NULL;
        without.out_paula14_cal_peak = NULL;
        for (kind = 0; kind < 4; kind++) {
            memset(x, 0x5a, sizeof(x));
            memset(y, 0x5a, sizeof(y));
            run_paula_case(tables[t], kind, x, mx);
            run_paula_case(&without, kind, y, my);
            CHECK(memcmp(x, y, sizeof(x)) == 0);
            CHECK(memcmp(mx, my, sizeof(mx)) == 0);
            clipped = 0;                        /* a meter at its ceiling: the sum, at 2.2 times
                                                 * the samples, is past full scale */
            for (i = 0; i < 6; i++) {
                CHECK(mx[i * 3] != 0 && mx[i * 3 + 1] != 0);
                clipped |= mx[i * 3] == 32767 || mx[i * 3 + 1] == 32767;
            }
            CHECK(clipped);
        }
    }
}

/* The loops that do the meter's scan as they go (the output stage, and the
 * direct loops): the same output and the same meters, pass by pass, as with
 * those entries removed (the scans then run on their own), in every case
 * above and through both tables. In the first case (one direct stream that
 * stores) every meter is non-zero in every pass, so they are read. */
static void test_peak_equivalence(void)
{
    const struct ari_mix_ops *tables[2] = { &ari_mix_ops_c, ARI_MIX_OPS_BEST };
    static int16_t x[8 * 200], y[8 * 200];
    static uint32_t mx[8 * 4], my[8 * 4];
    int which, t, i;

    for (t = 0; t < 2; t++) {
        struct ari_mix_ops without = *tables[t];

        without.out_s16_peak = NULL;
        without.mix_s16_stereo_peak = NULL;
        without.mix_s16_stereo_store_peak = NULL;
        for (which = 0; which <= 12; which++) {
            store_meters = mx;
            run_store_case(tables[t], which, x);
            store_meters = my;
            run_store_case(&without, which, y);
            store_meters = NULL;
            CHECK(memcmp(x, y, sizeof(x)) == 0);
            CHECK(memcmp(mx, my, sizeof(mx)) == 0);
            if (which == 0)
                for (i = 0; i < 8 * 4; i++)
                    CHECK(mx[i] != 0);
        }
    }
}

/* Through the C table and the best one for the CPU (the assembler on
 * m68k): each with the store loops and with them removed. */
static void test_store_equivalence(void)
{
    const struct ari_mix_ops *tables[2] = { &ari_mix_ops_c, ARI_MIX_OPS_BEST };
    static int16_t x[8 * 200], y[8 * 200];
    int which, t;

    for (t = 0; t < 2; t++) {
        struct ari_mix_ops without = *tables[t];

        without.mix_s16_stereo_store = NULL;
        without.mix_s16_stereo_linear_store = NULL;
        without.mix_s16_stereo_nearest_store = NULL;
        for (which = 0; which <= 12; which++) {
            run_store_case(tables[t], which, x);
            run_store_case(&without, which, y);
            CHECK(memcmp(x, y, sizeof(x)) == 0);
        }
    }
}

/* The copy pass against the accumulator: one full-gain 16-bit stereo stream
 * at the output's rate, and the cases that must not take it or take it in
 * some passes only. `which`: 0 plain; 1 the ring runs dry once; 2 a drain
 * with a short last pass; 3 a second stream; 4 the stream's gain changes
 * part way and comes back; 5 panned (10: the other way); 11 dropped for
 * two passes; 6 the output's gain; 7 the output muted
 * for two passes; 8 the stream muted for two; 9 samples at both extremes. */
static void run_copy_case(int which, int no_copy, int16_t *out, uint32_t *notes)
{
    struct ari_engine e;
    struct ari_output *o;
    struct ari_stream *a, *b = NULL;
    struct ari_stream_params p;
    static int16_t in[3000 * 2];
    uint32_t i, pass;
    int32_t err;

    for (i = 0; i < 3000 * 2; i++)
        in[i] = which == 9 ? (int16_t)(i % 5 < 2 ? -32768 : 32767)
                           : (int16_t)(i * 7919 + (i >> 3) * 104729);
    ari_engine_init(&e, &ops);
    e.no_copy_pass = (uint8_t)no_copy;
    o = add_out(&e, 22030, 100);
    p = params(ARI_FMT_S16_STEREO, 22030);
    if (which == 5 || which == 10)
        p.pan = which == 5 ? ARI_PAN_MAX / 3 : -ARI_PAN_MAX / 3;
    a = ari_engine_open_stream(&e, &p, &err);
    CHECK(a->ring->size % 400 && a->ring->size < 3200);     /* the passes meet its wrap */
    if (which == 3) {
        p.gain = 2000;
        b = ari_engine_open_stream(&e, &p, &err);
    }
    if (which == 6)
        o->gain = 3000;
    for (pass = 0; pass < 8; pass++) {
        if (which == 2) {
            if (pass < 3)
                ari_ring_write(a->ring, (const uint8_t *)in + pass * 400, 400);
            else if (pass == 3) {
                ari_ring_write(a->ring, (const uint8_t *)in + pass * 400, 120);
                a->ring->client_flags |= ARI_RING_C_DRAIN;
            }
        } else if (which != 1 || pass != 3) {
            ari_ring_write(a->ring, (const uint8_t *)in + pass * 400, 400);
        }
        if (b)
            ari_ring_write(b->ring, (const uint8_t *)in + 1000 + pass * 400, 400);
        if (which == 4)
            a->gain = pass == 3 || pass == 4 ? 4095 : 4096;
        if (which == 7)
            o->mute = pass == 2 || pass == 3;
        if (which == 8)
            a->mute = pass == 2 || pass == 3;
        if (which == 11)
            a->dropped = pass == 2 || pass == 3;
        mix_into(&e, o, out + pass * 200);
        notes[pass * 8] = o->peak_l;
        notes[pass * 8 + 1] = o->peak_r;
        notes[pass * 8 + 2] = a->peak_l;
        notes[pass * 8 + 3] = a->peak_r;
        notes[pass * 8 + 4] = a->state;
        notes[pass * 8 + 5] = a->position;
        notes[pass * 8 + 6] = a->underruns;
        notes[pass * 8 + 7] = ari_ring_fill(a->ring);
    }
    ari_engine_free(&e, 1);
}

static void test_copy_equivalence(void)
{
    static int16_t x[8 * 200], y[8 * 200];
    static uint32_t nx[8 * 8], ny[8 * 8];
    int which;

    for (which = 0; which <= 11; which++) {
        memset(x, 0x5a, sizeof(x));
        memset(y, 0x5a, sizeof(y));
        run_copy_case(which, 0, x, nx);
        run_copy_case(which, 1, y, ny);
        CHECK(memcmp(x, y, sizeof(x)) == 0);
        CHECK(memcmp(nx, ny, sizeof(nx)) == 0);
        if (which == 0) {               /* it played, and it is the source as it was */
            static int16_t in0[1600];
            uint32_t i;

            for (i = 0; i < 1600; i++)
                in0[i] = (int16_t)(i * 7919 + (i >> 3) * 104729);
            CHECK(memcmp(x, in0, sizeof(in0)) == 0);
            CHECK(nx[0] != 0 && nx[2] != 0 && nx[5] == 100);
        }
    }
}

int main(void)
{
    test_store_equivalence();
    test_copy_equivalence();
    test_peak_equivalence();
    test_paula_peak_equivalence();
    test_ratesnap();
    test_engine_model();
    test_engine_wrap();
    test_engine_drain();
    test_engine_drain_latency();
    test_engine_underrun_position();
    test_engine_drain_linear();
    test_engine_underrun();
    test_engine_attrs();
    test_engine_notify();
    test_engine_event_hook();
    test_engine_overload();
    test_engine_fast_step();
    test_engine_silence();
    test_engine_meters();
    test_engine_silenced();
    test_engine_keep_rings();
    test_engine_master();
    if (!test_failures)
        printf("test_engine: all passed\n");
    return TEST_RESULT();
}
