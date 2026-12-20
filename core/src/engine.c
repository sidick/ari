/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/engine.h>

typedef void (*mix_fn)(int32_t *, struct ari_mix_src *, uint32_t);

enum mode { MODE_DIRECT, MODE_LINEAR, MODE_NEAREST };

/* ---- helpers ------------------------------------------------------------ */

uint32_t ari_format_frame_size(uint32_t format)
{
    switch (format) {
    case ARI_FMT_S8_MONO:    return 1;
    case ARI_FMT_S8_STEREO:  return 2;
    case ARI_FMT_S16_MONO:   return 2;
    case ARI_FMT_S16_STEREO: return 4;
    default:                 return 0;
    }
}

static int is_s8(uint32_t format)
{
    return format == ARI_FMT_S8_MONO || format == ARI_FMT_S8_STEREO;
}

static int is_stereo(uint32_t format)
{
    return format == ARI_FMT_S8_STEREO || format == ARI_FMT_S16_STEREO;
}

static void copy_name(char *dst, const char *src)
{
    uint32_t i = 0;

    if (src)
        for (; src[i] && i < ARI_NAME_LEN - 1; i++)
            dst[i] = src[i];
    dst[i] = 0;
}

/* Source frames a frame of the output: 16.16. With the output's snap on, a
 * step within ARI_SNAP_TOL (about 0.2%) of 1.0 is 1.0: the stream plays at the
 * output's rate, a hair off pitch, and takes the direct loop. */
static uint32_t step_for(uint32_t src_rate, const struct ari_output *o)
{
    uint32_t step = (uint32_t)(((uint64_t)src_rate << 16) / o->rate);

    if (o->snap && step + ARI_SNAP_TOL >= 0x10000 && step <= 0x10000 + ARI_SNAP_TOL)
        step = 0x10000;
    return step;
}

/* The larger of the stream's step with snap and without, so a ring sized for
 * one fits the other when RATESNAP is switched while it plays. */
static uint32_t wide_step(uint32_t src_rate, const struct ari_output *o)
{
    uint32_t exact = (uint32_t)(((uint64_t)src_rate << 16) / o->rate);

    return exact > 0x10000 && exact <= 0x10000 + ARI_SNAP_TOL ? exact
         : exact < 0x10000 && exact + ARI_SNAP_TOL >= 0x10000 ? 0x10000 : exact;
}

static enum mode stream_mode(const struct ari_stream *s)
{
    if (s->step == 0x10000)
        return MODE_DIRECT;
    return s->out->overload.level >= 1 ? MODE_NEAREST : MODE_LINEAR;
}

static mix_fn pick_mix(const struct ari_mix_ops *m, uint32_t format, enum mode mode)
{
    switch (format) {
    case ARI_FMT_S16_STEREO:
        return mode == MODE_DIRECT ? m->mix_s16_stereo
             : mode == MODE_LINEAR ? m->mix_s16_stereo_linear : m->mix_s16_stereo_nearest;
    case ARI_FMT_S16_MONO:
        return mode == MODE_DIRECT ? m->mix_s16_mono
             : mode == MODE_LINEAR ? m->mix_s16_mono_linear : m->mix_s16_mono_nearest;
    case ARI_FMT_S8_STEREO:
        return mode == MODE_DIRECT ? m->mix_s8_stereo
             : mode == MODE_LINEAR ? m->mix_s8_stereo_linear : m->mix_s8_stereo_nearest;
    default:
        return mode == MODE_DIRECT ? m->mix_s8_mono
             : mode == MODE_LINEAR ? m->mix_s8_mono_linear : m->mix_s8_mono_nearest;
    }
}

/* The loop that stores rather than adds, where there is one. */
static mix_fn pick_store(const struct ari_mix_ops *m, uint32_t format, enum mode mode)
{
    if (format != ARI_FMT_S16_STEREO)
        return NULL;
    return mode == MODE_DIRECT ? m->mix_s16_stereo_store
         : mode == MODE_LINEAR ? m->mix_s16_stereo_linear_store
         : mode == MODE_NEAREST ? m->mix_s16_stereo_nearest_store : NULL;
}

/* Source frames a pass of n output frames needs in the ring: the frames it
 * reads, or the frames it moves past if that is more (a step over 1.0
 * skips frames after the last one read). */
static uint32_t frames_needed(const struct ari_mix_src *src, uint32_t n, enum mode mode)
{
    uint32_t read, advance;

    if (mode == MODE_DIRECT)
        return n;
    read = mode == MODE_LINEAR ? ari_mix_frames_needed(src, n)
                               : ari_mix_frames_needed_nearest(src, n);
    advance = ((src->pos & 0xffff) + src->step * n) >> 16;
    return advance > read ? advance : read;
}

/* Largest frames_needed over a quantum for this step, in any mode and at
 * any fraction. */
static uint32_t worst_needed(uint32_t step, uint32_t quantum)
{
    struct ari_mix_src src;

    src.pos = 0xffff;
    src.step = step;
    return frames_needed(&src, quantum, MODE_LINEAR);
}

static void effective_gains(const struct ari_stream *s, int16_t *gl, int16_t *gr)
{
    int32_t g = s->gain, l = g, r = g;

    if (s->mute || s->dropped) {
        *gl = *gr = 0;
        return;
    }
    if (s->pan > 0)
        l = g * (ARI_PAN_MAX - s->pan) / ARI_PAN_MAX;
    else if (s->pan < 0)
        r = g * (ARI_PAN_MAX + s->pan) / ARI_PAN_MAX;
    *gl = (int16_t)l;
    *gr = (int16_t)r;
}

/* Peak meter with a release of about 20 dB per second: each pass removes
 * ln(10) * quantum / rate of the held value, as the output's Q16 meter_k
 * (at most 1.0, so held * k stays within 32 bits). */
static uint32_t meter_k(uint32_t quantum, uint32_t rate)
{
    uint64_t k = ((uint64_t)quantum * 23 << 16) / ((uint64_t)rate * 10);

    return k > 0x10000 ? 0x10000 : (uint32_t)k;
}

static uint16_t meter(uint16_t held, uint32_t now, uint32_t k)
{
    uint32_t decay = (uint32_t)held * k >> 16;
    uint32_t v = held > decay ? held - decay : 0;

    if (now > 32767)
        now = 32767;
    return (uint16_t)(now > v ? now : v);
}

static uint32_t scaled_peak(uint32_t peak, int16_t gain)
{
    uint32_t g = gain < 0 ? (uint32_t)-gain : (uint32_t)gain;

    return peak * g >> 12;
}

#define ABS(v) ((uint32_t)((v) < 0 ? -(v) : (v)))

/* The meters look at every METER_STRIDE-th frame: enough for a level
 * display, at a quarter of the cost of a full scan in every pass. */
#define METER_STRIDE ARI_METER_STRIDE

/* Peak of `frames` source frames, per channel, at 16-bit scale. */
static void source_peak(const void *data, uint32_t format, uint32_t frames,
                        uint32_t *pl, uint32_t *pr)
{
    uint32_t l = 0, r = 0, i, a;

    if (is_s8(format)) {
        const int8_t *p = data;

        if (is_stereo(format))
            for (i = 0; i < frames; i += METER_STRIDE) {
                if ((a = ABS(p[2 * i])) > l)
                    l = a;
                if ((a = ABS(p[2 * i + 1])) > r)
                    r = a;
            }
        else
            for (i = 0; i < frames; i += METER_STRIDE)
                if ((a = ABS(p[i])) > l)
                    l = a;
        l <<= 8;
        r <<= 8;
    } else {
        const int16_t *p = data;

        if (is_stereo(format)) {
            ari_peak_s16_stereo(p, frames, pl, pr);
            return;
        }
        for (i = 0; i < frames; i += METER_STRIDE)
            if ((a = ABS(p[i])) > l)
                l = a;
    }
    *pl = l;
    *pr = is_stereo(format) ? r : l;
}

/* ---- events ------------------------------------------------------------- */

void ari_engine_post(struct ari_engine *e, uint32_t type, uint32_t id, uint32_t event)
{
    struct ari_notify *n;

    if (e->on_event)
        e->on_event(e->on_event_ctx, type, id, event);
    for (n = e->notifies; n; n = n->next) {
        if (!(n->events & event) || !(n->types & (1u << type)))
            continue;
        if (n->pend_count && (n->pend_id != id))
            n->pend_id = n->pend_type = 0;      /* several objects: re-enumerate */
        else if (!n->pend_count) {
            n->pend_id = id;
            n->pend_type = type;
        }
        n->pend_events |= event;
        n->pend_count++;
    }
}

void ari_engine_flush(struct ari_engine *e)
{
    struct ari_notify *n;

    for (n = e->notifies; n; n = n->next) {
        if (!n->pend_count || n->outstanding)
            continue;
        n->sent_events = n->pend_events;
        n->sent_id = n->pend_id;
        n->sent_type = n->pend_type;
        n->sent_count = n->pend_count;
        n->pend_events = n->pend_id = n->pend_type = n->pend_count = 0;
        if (!n->by_signal)
            n->outstanding = 1;
        e->ops->notify(e->ops->ctx, n);
    }
}

void ari_engine_notify_replied(struct ari_engine *e, struct ari_notify *n)
{
    (void)e;
    n->outstanding = 0;
}

struct ari_notify *ari_engine_add_notify(struct ari_engine *e, void *owner,
                                         void *target, uint32_t events,
                                         uint32_t types, int by_signal)
{
    struct ari_notify *n = e->ops->alloc(e->ops->ctx, sizeof(*n)), **pp;

    if (!n)
        return NULL;
    n->id = e->next_id++;
    n->owner = owner;
    n->target = target;
    n->events = events;
    n->types = types;
    n->by_signal = (uint8_t)(by_signal != 0);
    for (pp = &e->notifies; *pp; pp = &(*pp)->next)
        ;
    *pp = n;
    return n;
}

void ari_engine_remove_notify(struct ari_engine *e, struct ari_notify *n)
{
    struct ari_notify **pp;

    for (pp = &e->notifies; *pp; pp = &(*pp)->next) {
        if (*pp == n) {
            *pp = n->next;
            e->ops->free(e->ops->ctx, n);
            return;
        }
    }
}

/* ---- lifetime ------------------------------------------------------------ */

void ari_engine_init(struct ari_engine *e, const struct ari_core_ops *ops)
{
    memset(e, 0, sizeof(*e));
    e->ops = ops;
    e->mix = ARI_MIX_OPS_BEST;
    e->next_id = 1;
}

void ari_engine_free(struct ari_engine *e, int free_rings)
{
    while (e->streams)
        ari_engine_close_stream(e, e->streams, free_rings);
    while (e->notifies)
        ari_engine_remove_notify(e, e->notifies);
    while (e->outputs) {
        struct ari_output *o = e->outputs;

        e->outputs = o->next;
        e->ops->free(e->ops->ctx, o->acc);
        e->ops->free(e->ops->ctx, o);
    }
    if (e->scratch)
        e->ops->free(e->ops->ctx, e->scratch);
    e->scratch = NULL;
    e->scratch_size = 0;
}

/* ---- outputs ------------------------------------------------------------- */

struct ari_output *ari_engine_add_output(struct ari_engine *e, const char *name,
                                         uint32_t state,
                                         const struct ari_output_info *info)
{
    struct ari_output *o = e->ops->alloc(e->ops->ctx, sizeof(*o)), **pp;

    if (!o)
        return NULL;
    if (ARI_ST_RUNNING(state) && (!info || !info->rate || !info->quantum)) {
        e->ops->free(e->ops->ctx, o);
        return NULL;
    }
    o->id = e->next_id++;
    o->state = state;
    o->gain = 4096;
    o->dither_state = 0x12345678u;
    copy_name(o->name, name);
    if (info) {
        uint32_t i;

        for (i = 0; i < sizeof(o->reason) - 1 && info->reason[i]; i++)
            o->reason[i] = info->reason[i];
        if (ARI_ST_RUNNING(state)) {
            o->rate = info->rate;
            o->quantum = info->quantum;
            o->latency_us = info->latency_us;
            o->latency_frames = (uint32_t)((uint64_t)o->latency_us * o->rate / 1000000);
            o->layout = info->layout;
            o->quantum_us = (uint32_t)((uint64_t)o->quantum * 1000000 / o->rate);
            o->meter_k = meter_k(o->quantum, o->rate);
            o->acc = e->ops->alloc(e->ops->ctx, o->quantum * 2 * sizeof(int32_t));
            if (!o->acc) {
                e->ops->free(e->ops->ctx, o->acc);
                e->ops->free(e->ops->ctx, o);
                return NULL;
            }
        }
    }
    for (pp = &e->outputs; *pp; pp = &(*pp)->next)
        ;
    *pp = o;
    if (ARI_ST_RUNNING(state) && !e->default_output)
        e->default_output = o->id;
    ari_engine_post(e, ARI_OBJ_OUTPUT, o->id, ARI_EV_ADDED);
    return o;
}

int ari_engine_remove_output(struct ari_engine *e, struct ari_output *o)
{
    struct ari_output **pp;
    struct ari_stream *s;

    for (s = e->streams; s; s = s->next)
        if (s->out == o)
            return ARI_E_BUSY;
    for (pp = &e->outputs; *pp; pp = &(*pp)->next) {
        if (*pp == o) {
            *pp = o->next;
            break;
        }
    }
    if (e->default_output == o->id) {
        struct ari_output *d;

        e->default_output = 0;
        for (d = e->outputs; d; d = d->next)
            if (ARI_ST_RUNNING(d->state)) {
                e->default_output = d->id;
                break;
            }
    }
    ari_engine_post(e, ARI_OBJ_OUTPUT, o->id, ARI_EV_REMOVED);
    e->ops->free(e->ops->ctx, o->acc);
    e->ops->free(e->ops->ctx, o);
    return ARI_E_OK;
}

void ari_engine_set_output_state(struct ari_engine *e, struct ari_output *o,
                                 uint32_t state, const char *reason)
{
    struct ari_stream *s;
    uint32_t i, old = o->state;

    for (i = 0; reason && i < sizeof(o->reason) - 1 && reason[i]; i++)
        o->reason[i] = reason[i];
    o->reason[i] = 0;
    if (state == old)
        return;
    o->state = state;
    ari_engine_post(e, ARI_OBJ_OUTPUT, o->id, ARI_EV_STATE);
    if (ARI_ST_SILENT(old) != ARI_ST_SILENT(state))
        for (s = e->streams; s; s = s->next)
            if (s->out == o && s->state == ARI_ST_PLAYING)
                ari_engine_post(e, ARI_OBJ_STREAM, s->id, ARI_EV_STATE);
}

static struct ari_output *find_output(const struct ari_engine *e, uint32_t id)
{
    struct ari_output *o;

    if (!id)
        id = e->default_output;
    for (o = e->outputs; o; o = o->next)
        if (o->id == id)
            return ARI_ST_RUNNING(o->state) ? o : NULL;
    return NULL;
}

/* Make sure the scratch window holds a stream's worst pass, plus one frame
 * for the duplicated last frame at the end of a drain. */
static int ensure_scratch(struct ari_engine *e, const struct ari_stream *s)
{
    uint32_t bytes = (worst_needed(s->step, s->out->quantum) + 1) * s->frame_size;
    uint8_t *p;

    if (bytes <= e->scratch_size)
        return 1;
    p = e->ops->alloc(e->ops->ctx, bytes);
    if (!p)
        return 0;
    if (e->scratch)
        e->ops->free(e->ops->ctx, e->scratch);
    e->scratch = p;
    e->scratch_size = bytes;
    return 1;
}

/* ---- streams ------------------------------------------------------------- */

struct ari_stream *ari_engine_open_stream(struct ari_engine *e,
                                          const struct ari_stream_params *p,
                                          int32_t *err)
{
    struct ari_output *o = find_output(e, p->output_id);
    uint32_t fs = ari_format_frame_size(p->format);
    struct ari_stream *s, **pp;
    uint32_t need, bytes, size, wm;

    *err = ARI_E_OK;
    if (!fs || p->rate < ARI_RATE_MIN || p->rate > ARI_RATE_MAX) {
        *err = ARI_E_FORMAT;
        return NULL;
    }
    if (p->gain > ARI_GAIN_MAX || p->pan < -ARI_PAN_MAX || p->pan > ARI_PAN_MAX ||
        p->priority < -128 || p->priority > 127 || p->buffer_ms > 10000 ||
        p->watermark_ms > 10000) {
        *err = ARI_E_BADTAG;
        return NULL;
    }
    if (!o) {
        *err = ARI_E_NOOUTPUT;
        return NULL;
    }
    s = e->ops->alloc(e->ops->ctx, sizeof(*s));
    if (!s) {
        *err = ARI_E_NOMEM;
        return NULL;
    }
    s->out = o;
    s->format = p->format;
    s->rate = p->rate;
    s->frame_size = fs;
    s->step = step_for(p->rate, o);
    s->gain = (uint16_t)p->gain;
    s->pan = (int16_t)p->pan;
    s->mute = (uint8_t)(p->mute != 0);
    s->priority = (int8_t)p->priority;
    s->owner = p->owner;
    s->sigmask = p->sigmask;
    s->state = ARI_ST_WAITING;
    copy_name(s->name, p->name);

    /* The ring holds the requested time, and at least two worst passes so
     * a pass can always be met by a client that keeps it above the
     * watermark. */
    need = (worst_needed(wide_step(p->rate, o), o->quantum) + 1) * fs;
    bytes = p->buffer_ms ? (uint32_t)((uint64_t)p->rate * p->buffer_ms / 1000) * fs
                         : (uint32_t)((uint64_t)p->rate * o->quantum * 2 / o->rate) * fs;
    if (bytes < 2 * need)
        bytes = 2 * need;
    size = ari_ring_size_for(bytes, fs);
    wm = p->watermark_ms ? (uint32_t)((uint64_t)p->rate * p->watermark_ms / 1000) * fs
                         : size / 2;
    if (wm < need)
        wm = need;
    if (wm >= size)
        wm = size - fs;

    s->ring = size ? e->ops->alloc(e->ops->ctx, sizeof(struct ari_ring) + size) : NULL;
    if (!s->ring || !ensure_scratch(e, s)) {
        if (s->ring)
            e->ops->free(e->ops->ctx, s->ring);
        e->ops->free(e->ops->ctx, s);
        *err = ARI_E_NOMEM;
        return NULL;
    }
    ari_ring_init(s->ring, size, fs, wm);

    s->id = e->next_id++;
    for (pp = &e->streams; *pp; pp = &(*pp)->next)
        ;
    *pp = s;
    ari_engine_post(e, ARI_OBJ_STREAM, s->id, ARI_EV_ADDED);
    return s;
}

void ari_engine_close_stream(struct ari_engine *e, struct ari_stream *s, int free_ring)
{
    struct ari_stream **pp;

    for (pp = &e->streams; *pp; pp = &(*pp)->next) {
        if (*pp == s) {
            *pp = s->next;
            break;
        }
    }
    ari_engine_post(e, ARI_OBJ_STREAM, s->id, ARI_EV_REMOVED);
    /* A ring that is kept is not touched: the shell has marked it closed,
     * and its client may free it at any time after that. */
    if (free_ring)
        e->ops->free(e->ops->ctx, s->ring);
    e->ops->free(e->ops->ctx, s);
}

/* ---- overload ------------------------------------------------------------ */

/* Drop the (level - 1) lowest-priority streams on o, and only those; ties
 * drop the newest first. */
static int ranks_below(const struct ari_stream *a, const struct ari_stream *b)
{
    return a->priority < b->priority || (a->priority == b->priority && a->id > b->id);
}

static void apply_drops(struct ari_engine *e, struct ari_output *o)
{
    uint32_t want = o->overload.level > 1 ? o->overload.level - 1u : 0;
    struct ari_stream *s, *t;

    for (s = e->streams; s; s = s->next) {
        uint32_t below = 0;
        uint8_t drop;

        if (s->out != o)
            continue;
        for (t = e->streams; t && below < want; t = t->next)
            if (t->out == o && ranks_below(t, s))
                below++;
        drop = below < want;
        if (drop != s->dropped) {
            s->dropped = drop;
            ari_engine_post(e, ARI_OBJ_STREAM, s->id, ARI_EV_STATE);
        }
    }
}

/* ---- the mix pass ------------------------------------------------------- */

/* The state clients see: DROPPED and SILENCED stand in for PLAYING. */
static uint32_t reported_state(const struct ari_stream *s)
{
    if (s->state != ARI_ST_PLAYING)
        return s->state;
    if (ARI_ST_SILENT(s->out->state))
        return ARI_ST_SILENCED;
    return s->dropped ? ARI_ST_DROPPED : ARI_ST_PLAYING;
}

static void set_state(struct ari_engine *e, struct ari_stream *s, uint8_t state)
{
    if (s->state != state) {
        s->state = state;
        ari_engine_post(e, ARI_OBJ_STREAM, s->id, ARI_EV_STATE);
    }
}

/* Largest output frame count k <= max with needed(k) <= avail. */
static uint32_t frames_possible(struct ari_mix_src *src, uint32_t avail, uint32_t max,
                                enum mode mode)
{
    uint32_t lo = 0, hi = max;

    while (lo < hi) {
        uint32_t mid = lo + (hi - lo + 1) / 2;

        if (frames_needed(src, mid, mode) <= avail)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/* A pass in which the stream mixed nothing: what it mixed before moves
 * on through the output's buffers. */
static void idle_pass(struct ari_stream *s, uint32_t quantum)
{
    s->since = s->since + quantum < s->out->latency_frames ? s->since + quantum
                                                            : s->out->latency_frames;
}

/* Output frames of the stream's sound still in the output's buffers. */
static uint32_t unheard(const struct ari_stream *s)
{
    return s->out->latency_frames > s->since ? s->out->latency_frames - s->since : 0;
}

static void drained(struct ari_engine *e, struct ari_stream *s)
{
    s->ring->server_flags |= ARI_RING_DRAINED;
    set_state(e, s, ARI_ST_DRAINED);
    if (s->sigmask)
        e->ops->signal(e->ops->ctx, s->owner, s->sigmask);
}

/* Clear the accumulator the first time something needs it clear. */
static void acc_clear_once(int32_t *acc, uint32_t quantum, int *clean)
{
    if (*clean) {
        memset(acc, 0, quantum * 2 * sizeof(int32_t));
        *clean = 0;
    }
}

/* The copy pass: an output's only stream, when it is 16-bit stereo at the
 * output's rate and at full gain into a 16-bit output at full gain, is the
 * output block as it stands. Its frames are copied there, and neither the
 * accumulator nor the output stage runs; the samples are the ones they
 * would have given (x * 4096 >> 12, clipped to 16 bits, is x). */
struct copy_pass {
    int16_t *to;                        /* the output block, or NULL: not this pass */
    int done;
    uint32_t pl, pr;                    /* the meter's scan of the frames copied */
};

/* `clean`: the accumulator is not yet written this pass (and not yet
 * cleared). The first stream to mix writes it by storing, if it fills all of
 * it with a loop that stores; otherwise the accumulator is cleared first and
 * every stream adds. Either way the sums are the same. */
static void mix_stream(struct ari_engine *e, struct ari_stream *s, int32_t *acc,
                       uint32_t quantum, int *clean, struct copy_pass *copy)
{
    struct ari_ring *r = s->ring;
    uint32_t fs = s->frame_size;
    uint32_t avail = ari_ring_fill(r) / fs;
    int draining = (r->client_flags & ARI_RING_C_DRAIN) != 0;
    enum mode mode = stream_mode(s);
    struct ari_mix_src src;
    uint32_t need, n = quantum, used, pl, pr;
    int metered = 0;                    /* the loop did the meter's scan too */
    const uint8_t *data;
    int16_t gl, gr;

    if (s->state == ARI_ST_DRAINED)
        return;
    if (s->ended) {                     /* all mixed; waiting to be heard */
        idle_pass(s, quantum);
        if (!unheard(s))
            drained(e, s);
        return;
    }

    src.pos = s->frac;
    src.step = s->step;
    need = frames_needed(&src, quantum, mode);

    if (avail < need) {
        if (!draining) {
            idle_pass(s, quantum);
            if (s->state == ARI_ST_PLAYING) {
                s->underruns++;
                set_state(e, s, ARI_ST_UNDERRUN);
            }
            if (s->sigmask)
                e->ops->signal(e->ops->ctx, s->owner, s->sigmask);
            return;
        }
        /* The end of a drain: mix what is left. The linear loops look one
         * frame ahead, so the last frame is repeated in the scratch copy. */
        n = avail ? frames_possible(&src, avail + (mode == MODE_LINEAR), quantum, mode) : 0;
        if (n) {
            ari_ring_peek(r, 0, e->scratch, avail * fs);
            memcpy(e->scratch + avail * fs, e->scratch + (avail - 1) * fs, fs);
            data = e->scratch;
        }
    } else {
        uint32_t span = ari_ring_read_span(r, &data);

        if (span < need * fs) {
            ari_ring_peek(r, 0, e->scratch, need * fs);
            data = e->scratch;
        }
    }

    if (n) {
        effective_gains(s, &gl, &gr);
        src.data = data;
        src.gain_l = gl;
        src.gain_r = gr;
        pl = pr = 0;
        if (s->dropped)                 /* keep time without the cost */
            src.pos += (mode == MODE_DIRECT ? 0x10000 : s->step) * n;
        else {
            mix_fn store = *clean && n == quantum ? pick_store(e->mix, s->format, mode) : NULL;
            /* The direct 16-bit stereo loops can scan as they go: the frames
             * they mix are the frames the meter looks at. */
            int scan = mode == MODE_DIRECT && s->format == ARI_FMT_S16_STEREO && (gl || gr);

            if (copy->to && n == quantum && scan && gl == 4096 && gr == 4096) {
                memcpy(copy->to, data, (size_t)n * 4);
                e->mix->peak_s16_stereo((const int16_t *)data, n, &pl, &pr);
                src.pos += n << 16;
                copy->pl = pl;
                copy->pr = pr;
                copy->done = 1;
                metered = 1;
                *clean = 0;
            } else if (store) {
                if (scan && e->mix->mix_s16_stereo_store_peak) {
                    e->mix->mix_s16_stereo_store_peak(acc, &src, n, &pl, &pr);
                    metered = 1;
                } else
                    store(acc, &src, n);
                *clean = 0;
            } else {
                acc_clear_once(acc, quantum, clean);
                if (scan && e->mix->mix_s16_stereo_peak) {
                    e->mix->mix_s16_stereo_peak(acc, &src, n, &pl, &pr);
                    metered = 1;
                } else
                    pick_mix(e->mix, s->format, mode)(acc, &src, n);
            }
        }
        used = src.pos >> 16;
        if (avail < need)
            used = avail;               /* the drain tail is used up */
        if (!metered && (gl || gr)) {   /* silent streams' meters just fall */
            if (s->format == ARI_FMT_S16_STEREO)
                e->mix->peak_s16_stereo((const int16_t *)data, used, &pl, &pr);
            else
                source_peak(data, s->format, used, &pl, &pr);
        }
        s->peak_l = meter(s->peak_l, scaled_peak(pl, gl), s->out->meter_k);
        s->peak_r = meter(s->peak_r, scaled_peak(pr, gr), s->out->meter_k);
        s->frac = src.pos & 0xffff;
        s->position += used;
        s->since = 0;
        ari_ring_consume(r, used * fs);
        set_state(e, s, ARI_ST_PLAYING);
    }

    if (avail < need) {                 /* all mixed */
        s->frac = 0;
        s->peak_l = s->peak_r = 0;
        /* Drained once the output has played the last frame mixed: until
         * then, the stream is still playing. */
        if (!n)
            idle_pass(s, quantum);
        s->ended = 1;
        if (!unheard(s))
            drained(e, s);
        return;
    }
    if (ari_ring_fill(r) < r->watermark && s->sigmask)
        e->ops->signal(e->ops->ctx, s->owner, s->sigmask);
}

/* acc * gain >> 12 in 32-bit arithmetic: split the multiply so neither part
 * overflows, after clamping acc to a range that would clip anyway at any
 * gain of 1/16 or more. */
static int32_t master(int32_t acc, uint16_t gain)
{
    const int32_t lim = 1 << 27;

    if (acc > lim)
        acc = lim;
    else if (acc < -lim)
        acc = -lim;
    return (acc >> 12) * gain + (((acc & 0xfff) * gain) >> 12);
}

static void write_silence(const struct ari_output *o, const struct ari_out_block *blk)
{
    uint32_t q = o->quantum, i;

    switch (o->layout) {
    case ARI_OUT_S16_STEREO:
        memset(blk->plane[0], 0, q * 4);
        break;
    case ARI_OUT_S8_SPLIT:
        memset(blk->plane[0], 0, q);
        memset(blk->plane[1], 0, q);
        break;
    case ARI_OUT_PAULA14:
        for (i = 0; i < 4; i++)
            memset(blk->plane[i], 0, q);
        break;
    }
}

void ari_engine_mix(struct ari_engine *e, struct ari_output *o,
                    const struct ari_out_block *blk)
{
    uint32_t t0 = e->ops->now_us(e->ops->ctx), q = o->quantum, i;
    uint32_t nstreams = 0, pl = 0, pr = 0;
    int clean = 1;
    int32_t *acc = o->acc;
    struct copy_pass copy;
    struct ari_stream *s;
    uint8_t level;

    for (s = e->streams; s; s = s->next)
        if (s->out == o)
            nstreams++;
    if (!nstreams) {
        /* Nothing to mix: silence, without the output stage. */
        write_silence(o, blk);
        o->peak_l = meter(o->peak_l, 0, o->meter_k);
        o->peak_r = meter(o->peak_r, 0, o->meter_k);
        o->last_pass_us = e->ops->now_us(e->ops->ctx) - t0;
        level = o->overload.level;
        ari_overload_pass(&o->overload, o->last_pass_us, o->quantum_us, 0);
        if (o->overload.level != level)
            ari_engine_post(e, ARI_OBJ_OUTPUT, o->id, ARI_EV_STATE);
        return;
    }

    copy.to = nstreams == 1 && o->layout == ARI_OUT_S16_STEREO && !o->mute &&
              o->gain == 4096 && !e->no_copy_pass ? (int16_t *)blk->plane[0] : NULL;
    copy.done = 0;
    for (s = e->streams; s; s = s->next)
        if (s->out == o)
            mix_stream(e, s, acc, q, &clean, &copy);
    if (copy.done) {
        pl = copy.pl;
        pr = copy.pr;
        goto mixed;
    }
    acc_clear_once(acc, q, &clean);     /* no stream mixed: silence */

    if (o->mute || o->gain != 4096) {
        uint16_t g = o->mute ? 0 : o->gain;

        for (i = 0; i < q * 2; i++)
            acc[i] = master(acc[i], g);
    }
    /* The output stage and the meter's scan of the accumulator: in one walk
     * where the table has such a stage. */
    switch (o->layout) {
    case ARI_OUT_S16_STEREO:
        if (e->mix->out_s16_peak)
            e->mix->out_s16_peak(blk->plane[0], acc, q, &pl, &pr);
        else {
            e->mix->peak_acc(acc, q, &pl, &pr);
            e->mix->out_s16(blk->plane[0], acc, q);
        }
        break;
    case ARI_OUT_S8_SPLIT:
        if (e->mix->out_s8_peak)
            e->mix->out_s8_peak(blk->plane[0], blk->plane[1], acc, q,
                                o->dither ? &o->dither_state : NULL, &pl, &pr);
        else {
            e->mix->peak_acc(acc, q, &pl, &pr);
            e->mix->out_s8(blk->plane[0], blk->plane[1], acc, q,
                           o->dither ? &o->dither_state : NULL);
        }
        break;
    case ARI_OUT_PAULA14:
        if (o->cal[0] && e->mix->out_paula14_cal_peak)
            e->mix->out_paula14_cal_peak(blk->plane[0], blk->plane[1], blk->plane[2],
                                         blk->plane[3], acc, q, o->cal[0], o->cal[1], &pl, &pr);
        else if (!o->cal[0] && e->mix->out_paula14_peak)
            e->mix->out_paula14_peak(blk->plane[0], blk->plane[1], blk->plane[2],
                                     blk->plane[3], acc, q, &pl, &pr);
        else {
            e->mix->peak_acc(acc, q, &pl, &pr);
            if (o->cal[0])
                e->mix->out_paula14_cal(blk->plane[0], blk->plane[1], blk->plane[2],
                                        blk->plane[3], acc, q, o->cal[0], o->cal[1]);
            else
                e->mix->out_paula14(blk->plane[0], blk->plane[1], blk->plane[2],
                                    blk->plane[3], acc, q);
        }
        break;
    }
mixed:
    o->peak_l = meter(o->peak_l, pl, o->meter_k);
    o->peak_r = meter(o->peak_r, pr, o->meter_k);

    /* Overload policy. */
    o->last_pass_us = e->ops->now_us(e->ops->ctx) - t0;
    /* The top level drops all but one stream: the output never goes
     * silent for overload alone. Drops are re-applied every pass, so
     * streams opened, closed or re-prioritised take their place. */
    level = o->overload.level;
    ari_overload_pass(&o->overload, o->last_pass_us, o->quantum_us,
                      (uint8_t)(nstreams > 255 ? 255 : nstreams));
    if (o->overload.level != level)
        ari_engine_post(e, ARI_OBJ_OUTPUT, o->id, ARI_EV_STATE);
    apply_drops(e, o);
}

/* ---- objects and attributes --------------------------------------------- */

uint32_t ari_engine_next(const struct ari_engine *e, uint32_t type, uint32_t previd)
{
    if (type == ARI_OBJ_STREAM) {
        const struct ari_stream *s;

        for (s = e->streams; s; s = s->next)
            if (s->id > previd)
                return s->id;
    } else if (type == ARI_OBJ_OUTPUT) {
        const struct ari_output *o;

        for (o = e->outputs; o; o = o->next)
            if (o->id > previd)
                return o->id;
    }
    return 0;
}

void *ari_engine_find(const struct ari_engine *e, uint32_t id, uint32_t *type)
{
    struct ari_stream *s;
    struct ari_output *o;

    for (s = e->streams; s; s = s->next)
        if (s->id == id) {
            *type = ARI_OBJ_STREAM;
            return s;
        }
    for (o = e->outputs; o; o = o->next)
        if (o->id == id) {
            *type = ARI_OBJ_OUTPUT;
            return o;
        }
    return NULL;
}

/* Source frames played: those mixed, less what is still in the output's
 * buffers (an estimate from its latency). */
static uint32_t stream_position(const struct ari_stream *s)
{
    uint32_t out_frames, src_frames;

    if (s->state == ARI_ST_DRAINED)
        return s->position;
    out_frames = unheard(s);
    src_frames = (uint32_t)((uint64_t)out_frames * s->step >> 16);
    return s->position > src_frames ? s->position - src_frames : 0;
}

static uint32_t stream_latency_us(const struct ari_stream *s)
{
    uint32_t frames = ari_ring_fill(s->ring) / s->frame_size;

    return (uint32_t)((uint64_t)frames * 1000000 / s->rate) + s->out->latency_us;
}

int32_t ari_engine_get(const struct ari_engine *e, uint32_t id, uint32_t tag,
                       uint32_t *v)
{
    uint32_t type;
    void *obj = ari_engine_find(e, id, &type);

    if (!obj)
        return ARI_E_NOOBJECT;
    if (tag == ARI_A_ID) {
        *v = id;
        return ARI_E_OK;
    }
    if (tag == ARI_A_TYPE) {
        *v = type;
        return ARI_E_OK;
    }
    if (type == ARI_OBJ_STREAM) {
        const struct ari_stream *s = obj;

        switch (tag) {
        case ARI_A_FORMAT:     *v = s->format; break;
        case ARI_A_RATE:       *v = s->rate; break;
        case ARI_A_OUTPUT:     *v = s->out->id; break;
        case ARI_A_BUFFER_MS:  *v = (uint32_t)((uint64_t)s->ring->size / s->frame_size * 1000 / s->rate); break;
        case ARI_A_WATERMARK_MS: *v = (uint32_t)((uint64_t)s->ring->watermark / s->frame_size * 1000 / s->rate); break;
        case ARI_A_PRIORITY:   *v = (uint32_t)(int32_t)s->priority; break;
        case ARI_A_GAIN:       *v = s->gain; break;
        case ARI_A_PAN:        *v = (uint32_t)(int32_t)s->pan; break;
        case ARI_A_MUTE:       *v = s->mute; break;
        case ARI_A_PEAK_LEFT:  *v = s->peak_l; break;
        case ARI_A_PEAK_RIGHT: *v = s->peak_r; break;
        case ARI_A_LATENCY:    *v = stream_latency_us(s); break;
        case ARI_A_POSITION:   *v = stream_position(s); break;
        case ARI_A_STATE:      *v = reported_state(s); break;
        case ARI_A_UNDERRUNS:  *v = s->underruns; break;
        default:               return ARI_E_BADTAG;
        }
    } else {
        const struct ari_output *o = obj;

        switch (tag) {
        case ARI_A_FORMAT:     *v = o->layout == ARI_OUT_S16_STEREO ? ARI_FMT_S16_STEREO : ARI_FMT_S8_STEREO; break;
        case ARI_A_RATE:       *v = o->rate; break;
        case ARI_A_GAIN:       *v = o->gain; break;
        case ARI_A_MUTE:       *v = o->mute; break;
        case ARI_A_PEAK_LEFT:  *v = o->peak_l; break;
        case ARI_A_PEAK_RIGHT: *v = o->peak_r; break;
        case ARI_A_LATENCY:    *v = o->latency_us; break;
        case ARI_A_STATE:      *v = o->state; break;
        case ARI_A_DEFAULT:    *v = e->default_output == o->id; break;
        case ARI_A_QUANTUM:    *v = o->quantum; break;
        case ARI_A_DEGRADED:   *v = o->overload.level; break;
        case ARI_A_RELEASE:    *v = o->state == ARI_ST_RELEASED; break;
        default:               return ARI_E_BADTAG;
        }
    }
    return ARI_E_OK;
}

const char *ari_engine_get_string(const struct ari_engine *e, uint32_t id, uint32_t tag)
{
    uint32_t type;
    void *obj = ari_engine_find(e, id, &type);

    if (!obj)
        return NULL;
    if (tag == ARI_A_NAME)
        return type == ARI_OBJ_STREAM ? ((struct ari_stream *)obj)->name
                                      : ((struct ari_output *)obj)->name;
    if (tag == ARI_A_REASON && type == ARI_OBJ_OUTPUT)
        return ((struct ari_output *)obj)->reason;
    return NULL;
}

static int32_t move_stream(struct ari_engine *e, struct ari_stream *s, uint32_t out_id)
{
    struct ari_output *o = find_output(e, out_id), *old = s->out;
    uint32_t step;

    if (!o)
        return ARI_E_NOOUTPUT;
    if (o == old)
        return ARI_E_OK;
    step = step_for(s->rate, o);
    /* The ring was sized for the old output's quantum; refuse a move that
     * could never be met by it. */
    if ((worst_needed(wide_step(s->rate, o), o->quantum) + 1) * s->frame_size * 2 > s->ring->size)
        return ARI_E_FORMAT;
    s->out = o;
    s->step = step;
    if (!ensure_scratch(e, s)) {
        s->out = old;
        s->step = step_for(s->rate, old);
        return ARI_E_NOMEM;
    }
    s->frac = 0;
    s->dropped = 0;
    apply_drops(e, old);
    apply_drops(e, o);
    return ARI_E_OK;
}

void ari_output_set_ratesnap(struct ari_engine *e, struct ari_output *o, int on)
{
    struct ari_stream *s;

    on = on != 0;
    if (o->snap == on)
        return;
    o->snap = (uint8_t)on;
    for (s = e->streams; s; s = s->next) {
        uint32_t step, was = s->step;

        if (s->out != o)
            continue;
        step = step_for(s->rate, o);
        if (step == was)
            continue;
        /* The ring was sized for the old step; keep it if the new one
         * would not fit (the change is under a fifth of a percent). */
        if ((worst_needed(step, o->quantum) + 1) * s->frame_size * 2 > s->ring->size)
            continue;
        s->step = step;
        if (!ensure_scratch(e, s))
            s->step = was;
    }
}

int32_t ari_engine_set(struct ari_engine *e, uint32_t id, uint32_t tag, uint32_t v)
{
    uint32_t type;
    void *obj = ari_engine_find(e, id, &type);
    int32_t sv = (int32_t)v, err = ARI_E_OK;

    if (!obj)
        return ARI_E_NOOBJECT;
    if (type == ARI_OBJ_STREAM) {
        struct ari_stream *s = obj;

        switch (tag) {
        case ARI_A_GAIN:
            if (v > ARI_GAIN_MAX)
                return ARI_E_BADTAG;
            s->gain = (uint16_t)v;
            break;
        case ARI_A_PAN:
            if (sv < -ARI_PAN_MAX || sv > ARI_PAN_MAX)
                return ARI_E_BADTAG;
            s->pan = (int16_t)sv;
            break;
        case ARI_A_MUTE:
            s->mute = (uint8_t)(v != 0);
            break;
        case ARI_A_PRIORITY:
            if (sv < -128 || sv > 127)
                return ARI_E_BADTAG;
            s->priority = (int8_t)sv;
            break;
        case ARI_A_OUTPUT:
            err = move_stream(e, s, v);
            break;
        case ARI_A_ID: case ARI_A_TYPE: case ARI_A_FORMAT: case ARI_A_RATE:
        case ARI_A_BUFFER_MS: case ARI_A_WATERMARK_MS: case ARI_A_PEAK_LEFT:
        case ARI_A_PEAK_RIGHT: case ARI_A_LATENCY: case ARI_A_POSITION:
        case ARI_A_STATE: case ARI_A_UNDERRUNS:
            return ARI_E_READONLY;
        default:
            return ARI_E_BADTAG;
        }
    } else {
        struct ari_output *o = obj;

        switch (tag) {
        case ARI_A_GAIN:
            if (v > ARI_GAIN_MAX)
                return ARI_E_BADTAG;
            o->gain = (uint16_t)v;
            break;
        case ARI_A_MUTE:
            o->mute = (uint8_t)(v != 0);
            break;
        case ARI_A_ID: case ARI_A_TYPE: case ARI_A_FORMAT: case ARI_A_RATE:
        case ARI_A_PEAK_LEFT: case ARI_A_PEAK_RIGHT: case ARI_A_LATENCY:
        case ARI_A_STATE: case ARI_A_DEFAULT: case ARI_A_QUANTUM:
        case ARI_A_DEGRADED:
            return ARI_E_READONLY;
        case ARI_A_RELEASE:     /* the shell's: it asks the driver */
        default:
            return ARI_E_BADTAG;
        }
    }
    if (err == ARI_E_OK)
        ari_engine_post(e, type, id, ARI_EV_CHANGED);
    return err;
}

int32_t ari_engine_set_name(struct ari_engine *e, uint32_t id, const char *name)
{
    uint32_t type;
    void *obj = ari_engine_find(e, id, &type);

    if (!obj)
        return ARI_E_NOOBJECT;
    if (type != ARI_OBJ_STREAM)
        return ARI_E_READONLY;
    copy_name(((struct ari_stream *)obj)->name, name);
    ari_engine_post(e, type, id, ARI_EV_CHANGED);
    return ARI_E_OK;
}
