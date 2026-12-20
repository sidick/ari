/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <stddef.h>

#include <string.h>

#include <ari/core/chmix.h>

/* What a channel has queued for when its segment ends. */
#define CHP_SOUND   1
#define CHP_FREQ    2
#define CHP_VOL     4

/* Output frames mixed per inner-loop call. At the highest ratio a call reads
 * under 2^14 source frames, so the 16.16 position the inner loops use never
 * wraps; the sound's own position is kept apart, in whole frames. */
#define CHUNK       1024

/* Segment starts the callback may report in one mix call for one channel:
 * stops a callback that restarts its own channel from looping for ever. */
#define MAX_STARTS  64

#define MODE_DIRECT  0
#define MODE_LINEAR  1
#define MODE_NEAREST 2

static const uint8_t frame_size[4] = { 1, 2, 2, 4 };    /* by ARI_CHS_ */

uint32_t ari_ch_step(uint32_t freq, uint32_t rate)
{
    uint32_t q, r, frac = 0, i;

    if (!freq || !rate)
        return 0;
    q = freq / rate;
    if (q >= ARI_CH_MAX_RATIO)
        return (uint32_t)ARI_CH_MAX_RATIO << 16;
    r = freq % rate;
    /* Long division for the fraction: r stays under 2 * rate, so no
     * 64-bit step is needed. */
    for (i = 0; i < 16; i++) {
        r <<= 1;
        frac <<= 1;
        if (r >= rate) {
            r -= rate;
            frac |= 1;
        }
    }
    r = q << 16 | frac;
    return r ? r : 1;
}

static int16_t clamp16(int32_t v)
{
    return v > 32767 ? 32767 : v < -32767 ? -32767 : (int16_t)v;
}

void ari_ch_gains(int32_t vol, int32_t pan, int32_t master, int16_t *gl, int16_t *gr)
{
    int32_t v = vol >> 4, p, l, r;

    v = v > 32767 ? 32767 : v < -32767 ? -32767 : v;
    /* A negative pan asks for the surround speakers; there are none, so it
     * plays as its mirror. */
    if (pan < 0)
        pan = pan == INT32_MIN ? INT32_MAX : -pan;
    p = pan >> 4;
    if (p > 4096)
        p = 4096;
    l = 4096 - p;
    r = p;
    master = master > 32767 ? 32767 : master < 0 ? 0 : master;
    *gl = clamp16(((v * l) >> 12) * master >> 12);
    *gr = clamp16(((v * r) >> 12) * master >> 12);
}

int ari_chmix_init(struct ari_chmix *cm, const struct ari_mix_ops *ops,
                   uint32_t rate, int32_t master,
                   struct ari_channel *ch, uint16_t nchannels,
                   struct ari_ch_sound *snd, uint16_t nsounds)
{
    uint16_t i;

    if (!cm || !ops || ops->version < 2 || !rate || rate > ARI_CH_MAX_RATE ||
        master < 0 || (nchannels && !ch) || (nsounds && !snd) ||
        nsounds >= ARI_CH_NOSOUND)
        return -1;
    if (!ops->mix_s16_stereo || !ops->mix_s16_mono || !ops->mix_s8_stereo ||
        !ops->mix_s8_mono || !ops->mix_s16_stereo_linear ||
        !ops->mix_s16_mono_linear || !ops->mix_s8_stereo_linear ||
        !ops->mix_s8_mono_linear || !ops->mix_s16_stereo_nearest ||
        !ops->mix_s16_mono_nearest || !ops->mix_s8_stereo_nearest ||
        !ops->mix_s8_mono_nearest)
        return -1;
    cm->ops = ops;
    cm->rate = rate;
    cm->master = master;
    cm->hifi = 1;
    cm->nchannels = nchannels;
    cm->nsounds = nsounds;
    cm->ch = ch;
    cm->snd = snd;
    cm->started = NULL;
    cm->ctx = NULL;
    for (i = 0; i < nchannels; i++) {
        struct ari_channel *c = &ch[i];

        *c = (struct ari_channel){ 0 };
        c->sound = ARI_CH_NOSOUND;
        c->pend_sound = ARI_CH_NOSOUND;
    }
    for (i = 0; i < nsounds; i++)
        snd[i] = (struct ari_ch_sound){ 0 };
    return 0;
}

int ari_chmix_load(struct ari_chmix *cm, uint16_t sound, uint8_t type,
                   const void *data, uint32_t frames)
{
    struct ari_ch_sound *s;

    if (sound >= cm->nsounds)
        return ARI_CH_E_RANGE;
    if (type > ARI_CHS_S16 || !data || !frames)
        return ARI_CH_E_TYPE;
    s = &cm->snd[sound];
    s->data = data;
    s->length = frames;
    s->type = type;
    s->dynamic = 0;
    return ARI_CH_OK;
}

int ari_chmix_load_dynamic(struct ari_chmix *cm, uint16_t sound, uint8_t type)
{
    struct ari_ch_sound *s;

    if (sound >= cm->nsounds)
        return ARI_CH_E_RANGE;
    if (type > ARI_CHS_S16)
        return ARI_CH_E_TYPE;
    s = &cm->snd[sound];
    s->data = NULL;
    s->length = 0;
    s->type = type;
    s->dynamic = 1;
    return ARI_CH_OK;
}

void ari_chmix_unload(struct ari_chmix *cm, uint16_t sound)
{
    uint16_t i;

    if (sound >= cm->nsounds)
        return;
    cm->snd[sound] = (struct ari_ch_sound){ 0 };
    for (i = 0; i < cm->nchannels; i++) {
        struct ari_channel *c = &cm->ch[i];

        if (c->sound == sound) {
            c->sound = ARI_CH_NOSOUND;
            c->base = NULL;         /* a dynamic sound's data is the program's */
            c->length = 0;
            c->fresh = 0;
        }
        if ((c->pend & CHP_SOUND) && c->pend_sound == sound) {
            c->pend_sound = ARI_CH_NOSOUND;
            c->pend_base = NULL;
            c->pend_length = 0;
        }
    }
}

/* Start a segment now, or queue it for the end of the current one. */
static void begin(struct ari_channel *c, uint16_t sound, const void *base,
                  uint32_t offset, uint32_t len, uint32_t flags)
{
    /* Nothing is playing, so nothing is going to end: start it now. */
    if ((flags & ARI_CH_IMM) || c->sound == ARI_CH_NOSOUND) {
        c->sound = sound;
        c->base = base;
        c->offset = offset;
        c->length = len;
        c->pos = 0;
        c->frac = 0;
        c->fresh = sound != ARI_CH_NOSOUND;
        c->pend &= ~CHP_SOUND;
    } else {
        c->pend_sound = sound;
        c->pend_base = base;
        c->pend_offset = offset;
        c->pend_length = len;
        c->pend |= CHP_SOUND;
    }
}

void ari_chmix_set_sound(struct ari_chmix *cm, uint16_t channel, uint16_t sound,
                         uint32_t offset, int32_t length, uint32_t flags)
{
    struct ari_channel *c;
    const struct ari_ch_sound *s;
    uint32_t len;

    if (channel >= cm->nchannels)
        return;
    c = &cm->ch[channel];
    s = sound < cm->nsounds ? &cm->snd[sound] : NULL;
    /* Not a sound we have, or backwards: silence. A length of 0 is the rest
     * of the sound, as stock AHI plays it. */
    if (!s || !s->data || length < 0 || offset >= s->length) {
        sound = ARI_CH_NOSOUND;
        offset = 0;
        len = 0;
    } else {
        len = length ? (uint32_t)length : s->length;
        if (len > s->length - offset)
            len = s->length - offset;
    }
    begin(c, sound, NULL, offset, len, flags);
}

void ari_chmix_set_sound_at(struct ari_chmix *cm, uint16_t channel, uint16_t sound,
                            const void *data, uint32_t length, uint32_t flags)
{
    struct ari_channel *c;
    const struct ari_ch_sound *s;

    if (channel >= cm->nchannels)
        return;
    c = &cm->ch[channel];
    s = sound < cm->nsounds ? &cm->snd[sound] : NULL;
    if (!s || !s->dynamic || !data || !length) {
        sound = ARI_CH_NOSOUND;
        data = NULL;
        length = 0;
    }
    begin(c, sound, data, 0, length, flags);
}

void ari_chmix_set_freq(struct ari_chmix *cm, uint16_t channel, uint32_t freq,
                        uint32_t flags)
{
    struct ari_channel *c;
    uint32_t step = ari_ch_step(freq, cm->rate);

    if (channel >= cm->nchannels)
        return;
    c = &cm->ch[channel];
    /* Nothing to wait for on a channel that is silent or paused. */
    if ((flags & ARI_CH_IMM) || c->sound == ARI_CH_NOSOUND || c->step == 0) {
        c->step = step;
        c->pend &= ~CHP_FREQ;
    } else {
        c->pend_step = step;
        c->pend |= CHP_FREQ;
    }
}

void ari_chmix_set_vol(struct ari_chmix *cm, uint16_t channel, int32_t vol,
                       int32_t pan, uint32_t flags)
{
    struct ari_channel *c;

    if (channel >= cm->nchannels)
        return;
    c = &cm->ch[channel];
    if ((flags & ARI_CH_IMM) || c->sound == ARI_CH_NOSOUND || c->step == 0) {
        c->vol = vol;
        c->pan = pan;
        c->pend &= ~CHP_VOL;
    } else {
        c->pend_vol = vol;
        c->pend_pan = pan;
        c->pend |= CHP_VOL;
    }
}

/* The segment has been played to its end: start what was queued, or play
 * the same one again. Either way the overshoot (whole frames and the
 * fraction) carries into the next segment, as stock AHI does: the
 * position runs on as if the segments were one sample, so a loop keeps
 * its pitch and a loop queued behind a one-shot starts in phase with it.
 * Stock also moves on by one 16.16 LSB at every segment end, as if a
 * segment were that much shorter than its length; so does this, and the
 * frames are then stock's exactly, loop after loop (measured against AHI
 * 4.18 in docs/phase6.md, "Application corpus"). */
static void segment_end(struct ari_chmix *cm, uint16_t index)
{
    struct ari_channel *c = &cm->ch[index];
    uint32_t over = c->pos - c->length;

    if (c->pend & CHP_SOUND) {
        c->sound = c->pend_sound;
        c->base = c->pend_base;
        c->offset = c->pend_offset;
        c->length = c->pend_length;
    }
    if (c->pend & CHP_FREQ)
        c->step = c->pend_step;
    if (c->pend & CHP_VOL) {
        c->vol = c->pend_vol;
        c->pan = c->pend_pan;
    }
    c->pend = 0;
    if (c->sound == ARI_CH_NOSOUND || !c->length) {
        c->sound = ARI_CH_NOSOUND;
        /* Stock AHI calls the sound hook once more when silence takes
         * over, so a program can tell its one-shot has ended. */
        if (cm->started)
            cm->started(cm->ctx, index);
        return;
    }
    c->pos = over % c->length;
    if (++c->frac >= 0x10000) {
        c->frac -= 0x10000;
        if (++c->pos >= c->length)
            c->pos -= c->length;
    }
    c->fresh = 1;
}

/* Can the channel play now? Cuts the segment to the sound as it is now,
 * which may have been unloaded or replaced since the channel was set. */
static int playable(const struct ari_chmix *cm, struct ari_channel *c)
{
    const struct ari_ch_sound *s;

    if (c->sound >= cm->nsounds)
        return 0;
    s = &cm->snd[c->sound];
    if (c->base) {
        /* A dynamic sound: the channel's own data, the sound's type. */
        if (!s->dynamic) {
            c->sound = ARI_CH_NOSOUND;
            return 0;
        }
    } else {
        if (!s->data || c->offset >= s->length) {
            c->sound = ARI_CH_NOSOUND;
            return 0;
        }
        if (c->length > s->length - c->offset)
            c->length = s->length - c->offset;
    }
    return c->step != 0 && c->length != 0;
}

typedef void (*loop_fn)(int32_t *, struct ari_mix_src *, uint32_t);

#define STORE_OPS_VERSION 9     /* the table version with all the store loops */

static loop_fn add_loop(const struct ari_mix_ops *m, int mode, uint8_t type)
{
    switch (type) {
    case ARI_CHS_M8:
        return mode == MODE_DIRECT ? m->mix_s8_mono
             : mode == MODE_LINEAR ? m->mix_s8_mono_linear : m->mix_s8_mono_nearest;
    case ARI_CHS_S8:
        return mode == MODE_DIRECT ? m->mix_s8_stereo
             : mode == MODE_LINEAR ? m->mix_s8_stereo_linear : m->mix_s8_stereo_nearest;
    case ARI_CHS_M16:
        return mode == MODE_DIRECT ? m->mix_s16_mono
             : mode == MODE_LINEAR ? m->mix_s16_mono_linear : m->mix_s16_mono_nearest;
    default:
        return mode == MODE_DIRECT ? m->mix_s16_stereo
             : mode == MODE_LINEAR ? m->mix_s16_stereo_linear : m->mix_s16_stereo_nearest;
    }
}

/* The loop of the same kind that stores, or NULL: the table may be older
 * than the store loops, or leave one out. */
static loop_fn store_loop(const struct ari_mix_ops *m, int mode, uint8_t type)
{
    if (m->version < STORE_OPS_VERSION)
        return NULL;
    switch (type) {
    case ARI_CHS_M8:
        return mode == MODE_DIRECT ? m->mix_s8_mono_store
             : mode == MODE_LINEAR ? m->mix_s8_mono_linear_store : m->mix_s8_mono_nearest_store;
    case ARI_CHS_S8:
        return mode == MODE_DIRECT ? m->mix_s8_stereo_store
             : mode == MODE_LINEAR ? m->mix_s8_stereo_linear_store
             : m->mix_s8_stereo_nearest_store;
    case ARI_CHS_M16:
        return mode == MODE_DIRECT ? m->mix_s16_mono_store
             : mode == MODE_LINEAR ? m->mix_s16_mono_linear_store
             : m->mix_s16_mono_nearest_store;
    default:
        return mode == MODE_DIRECT ? m->mix_s16_stereo_store
             : mode == MODE_LINEAR ? m->mix_s16_stereo_linear_store
             : m->mix_s16_stereo_nearest_store;
    }
}

static void run_loop(const struct ari_mix_ops *m, int mode, uint8_t type,
                     int32_t *acc, struct ari_mix_src *src, uint32_t n, int store)
{
    loop_fn fn = store ? store_loop(m, mode, type) : NULL;

    if (!fn) {
        if (store)
            memset(acc, 0, (size_t)n * 2 * sizeof(int32_t));
        fn = add_loop(m, mode, type);
    }
    fn(acc, src, n);
}

/* Mixes the channel's frames into acc, adding to it or (store) writing over
 * it; returns the frames written, which are the first of the block. */
static uint32_t mix_channel(struct ari_chmix *cm, uint16_t index, int32_t *acc,
                            uint32_t frames, int store)
{
    struct ari_channel *c = &cm->ch[index];
    uint32_t done = 0, starts = 0;

    while (done < frames) {
        const struct ari_ch_sound *s;
        struct ari_mix_src src;
        uint32_t n = frames - done, rem, rem16, outs, fsize;
        int mode;

        if (!playable(cm, c))
            break;
        if (c->pos >= c->length) {      /* the sound shrank under it */
            segment_end(cm, index);
            continue;
        }
        if (c->fresh) {
            c->fresh = 0;
            if (cm->started && ++starts <= MAX_STARTS)
                cm->started(cm->ctx, index);
            continue;                   /* it may have changed the channel */
        }
        s = &cm->snd[c->sound];
        fsize = frame_size[s->type];

        if (n > CHUNK)
            n = CHUNK;
        /* Output frames to the end of the segment, rounded up: the last
         * one starts inside it. rem is capped so rem16 fits 32 bits. */
        rem = c->length - c->pos;
        if (rem > 0x7fff)
            rem = 0x7fff;
        rem16 = (rem << 16) - c->frac;
        outs = (rem16 + c->step - 1) / c->step;
        if (n > outs)
            n = outs;

        src.data = (const uint8_t *)(c->base ? c->base : s->data) +
                   (size_t)(c->offset + c->pos) * fsize;
        src.pos = c->frac;
        src.step = c->step;
        ari_ch_gains(c->vol, c->pan, cm->master, &src.gain_l, &src.gain_r);

        if (c->step == 0x10000) {
            /* At unity the fraction never changes the frame read (the
             * direct loop keeps it), so this holds after a segment end
             * has moved the position on by a fraction. */
            mode = MODE_DIRECT;
        } else if (cm->hifi && rem >= 2) {
            /* Interpolation also reads the frame after the one it is on.
             * Take the output frames that stay inside the segment now and
             * the last one or two, which would not, on a later pass. */
            uint32_t lin = ((rem - 1) << 16) - c->frac;
            uint32_t nl = (lin + c->step - 1) / c->step;

            if (n > nl)
                n = nl;
            mode = MODE_LINEAR;
        } else {
            mode = MODE_NEAREST;
        }
        if (!src.gain_l && !src.gain_r) {
            /* A silent channel adds nothing: its frames are not read, only
             * its place moved on by what the loop would have moved it. */
            if (store)
                memset(acc, 0, (size_t)n * 2 * sizeof(int32_t));
            src.pos += n * src.step;
        } else {
            run_loop(cm->ops, mode, s->type, acc, &src, n, store);
        }

        c->pos += src.pos >> 16;
        c->frac = src.pos & 0xffff;
        acc += 2 * n;
        done += n;
        if (c->pos >= c->length)
            segment_end(cm, index);
    }
    return done;
}

void ari_chmix_mix(struct ari_chmix *cm, int32_t *acc, uint32_t frames)
{
    uint16_t i;

    for (i = 0; i < cm->nchannels; i++)
        mix_channel(cm, i, acc, frames, 0);
}

void ari_chmix_fill(struct ari_chmix *cm, int32_t *acc, uint32_t frames)
{
    uint32_t done = 0;
    uint16_t i;

    /* The channels store until one has written something; the rest of the
     * block is cleared behind it and the others add. */
    for (i = 0; i < cm->nchannels; i++) {
        if (done) {
            mix_channel(cm, i, acc, frames, 0);
        } else {
            done = mix_channel(cm, i, acc, frames, 1);
            if (done && done < frames)
                memset(acc + 2 * done, 0, (size_t)(frames - done) * 2 * sizeof(int32_t));
        }
    }
    if (!done)
        memset(acc, 0, (size_t)frames * 2 * sizeof(int32_t));
}

int ari_chmix_idle(const struct ari_chmix *cm, uint16_t channel)
{
    return channel >= cm->nchannels || cm->ch[channel].sound == ARI_CH_NOSOUND;
}

uint32_t ari_chmix_position(const struct ari_chmix *cm, uint16_t channel)
{
    if (ari_chmix_idle(cm, channel))
        return 0;
    return cm->ch[channel].pos;
}
