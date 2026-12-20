/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_CHMIX_H
#define ARI_CORE_CHMIX_H

/*
 * The channel mixer behind ARI's ahi.device (docs/proposal.md, "ahi.device").
 *
 * A low-level AHI program loads sounds, then drives a fixed number of
 * channels: each plays a segment of a sound at a frequency, volume and
 * pan, and when the segment ends the channel starts the segment queued
 * for it, or repeats the same one. This is that model without the AHI
 * types: the device turns AHI_SetSound(), AHI_SetFreq() and AHI_SetVol()
 * into the calls below, and ari_chmix_mix() renders the channels into a
 * stereo accumulator of the same scale the stream mixer uses (mix.h), for
 * the device to write to a stream.
 *
 * Portable C: no allocation (the caller supplies the channel and sound
 * arrays), no OS calls, integer only, same arithmetic limits as mix.h.
 * Not thread-safe: set calls, mixing and the started callback all run in
 * the one task that owns the allocation.
 *
 * A dynamic sound (AHI's AHIST_DYNAMICSAMPLE with no address and length
 * ~0, as DeliTracker's AHI-NotePlayer loads its one sound) has no data of
 * its own: each ari_chmix_set_sound_at() gives the channel the address and
 * length to play, so every channel can play a different sample through the
 * same sound number.
 *
 * Not supported, and documented as such by the device: backwards play
 * (a negative length stops the channel), 32-bit and 7.1 samples.
 */

#include <stdint.h>

#include <ari/core/mix.h>

#define ARI_CH_NOSOUND  0xffffu     /* AHI_NOSOUND: the channel is silent */

/* Flags for the set calls: take effect now, or when the current segment
 * ends (AHISF_IMM). */
#define ARI_CH_IMM      1u

/* Sample types, as the 8- and 16-bit AHIST_ types are numbered. */
#define ARI_CHS_M8      0u
#define ARI_CHS_M16     1u
#define ARI_CHS_S8      2u
#define ARI_CHS_S16     3u

/* Results of ari_chmix_load(). */
#define ARI_CH_OK       0
#define ARI_CH_E_RANGE  1       /* sound number out of range */
#define ARI_CH_E_TYPE   2       /* unknown sample type, no data or no frames */

/* Largest source-to-output frequency ratio. A higher frequency is cut to it. */
#define ARI_CH_MAX_RATIO 16

/* Highest output rate ari_chmix_init() accepts. */
#define ARI_CH_MAX_RATE  1000000

struct ari_ch_sound {
    const void *data;           /* NULL: not loaded, or dynamic */
    uint32_t length;            /* frames */
    uint8_t type;               /* ARI_CHS_ */
    uint8_t dynamic;            /* addressed by ari_chmix_set_sound_at() */
};

/* Per-channel state. Private; the caller only supplies the array. */
struct ari_channel {
    uint16_t sound;             /* ARI_CH_NOSOUND when silent */
    uint16_t pend_sound;
    uint8_t pend;               /* what is queued; internal */
    uint8_t fresh;              /* the segment has begun: callback due */
    uint32_t offset, length;    /* the playing segment, frames */
    uint32_t pend_offset, pend_length;
    const void *base, *pend_base;   /* a dynamic sound's data for this channel; else NULL */
    uint32_t pos, frac;         /* frames into the segment; 16-bit fraction */
    uint32_t step, pend_step;   /* source frames per output frame, 16.16; 0 stops */
    int32_t vol, pan, pend_vol, pend_pan;   /* AHI Fixed, 16.16 */
};

struct ari_chmix {
    const struct ari_mix_ops *ops;  /* inner loops; version 2 or later */
    uint32_t rate;                  /* output rate, Hz */
    int32_t master;                 /* Q12 gain on every channel */
    uint8_t hifi;                   /* 1: interpolate; 0: nearest frame (cheaper) */
    uint16_t nchannels, nsounds;
    struct ari_channel *ch;
    struct ari_ch_sound *snd;
    /* Called when a channel's segment starts, including each repeat, and
     * once more when ARI_CH_NOSOUND takes over from a segment that ends
     * (AHI's SoundFunc). It may call the set calls with ARI_CH_IMM clear.
     * May be NULL. */
    void (*started)(void *ctx, uint16_t channel);
    void *ctx;
};

/* Source frames per output frame, 16.16, for a sound played at freq Hz
 * on an output of rate Hz; 0 when freq is 0. Exact to the 16 bits. */
uint32_t ari_ch_step(uint32_t freq, uint32_t rate);

/* The gains (Q12) a channel mixes a source with, from AHI Fixed volume and
 * pan (0 far left, 0x8000 centre, 0x10000 far right) and the mixer's
 * master gain: left gets vol * (1 - pan), right vol * pan, as stock AHI
 * does for mono and stereo sources alike (a stereo source's left goes to
 * the left output). A negative volume inverts the sound. */
void ari_ch_gains(int32_t vol, int32_t pan, int32_t master, int16_t *gl, int16_t *gr);

/* Set up with every channel and sound empty. Returns 0 when the arguments
 * are usable. */
int ari_chmix_init(struct ari_chmix *cm, const struct ari_mix_ops *ops,
                   uint32_t rate, int32_t master,
                   struct ari_channel *ch, uint16_t nchannels,
                   struct ari_ch_sound *snd, uint16_t nsounds);

/* Define sound `sound`. The memory must stay as it is until unloaded. */
int ari_chmix_load(struct ari_chmix *cm, uint16_t sound, uint8_t type,
                   const void *data, uint32_t frames);

/* Define sound `sound` as dynamic: of the given type, with its data given
 * to each channel by ari_chmix_set_sound_at(). ari_chmix_set_sound() on it
 * is silence. */
int ari_chmix_load_dynamic(struct ari_chmix *cm, uint16_t sound, uint8_t type);

/* Forget a sound; channels playing or queued with it go silent. */
void ari_chmix_unload(struct ari_chmix *cm, uint16_t sound);

/* AHI_SetSound(): play frames offset to offset+length-1 of a sound, then
 * repeat them unless something else is queued. A length of 0 is the rest of
 * the sound; a negative length (backwards) silences the channel, as does
 * ARI_CH_NOSOUND. The range is cut to the sound. A channel plays once it has a
 * sound and a frequency. Without ARI_CH_IMM the call waits for the end of
 * the current segment, unless the channel is silent (or, for frequency
 * and volume, paused): then there is nothing to wait for and it applies
 * now. */
void ari_chmix_set_sound(struct ari_chmix *cm, uint16_t channel, uint16_t sound,
                         uint32_t offset, int32_t length, uint32_t flags);

/* AHI_SetSound() on a dynamic sound: play `length` frames at `data`, of
 * the sound's type, then repeat them unless something else is queued. No
 * data or no frames is silence. Flags as ari_chmix_set_sound(). */
void ari_chmix_set_sound_at(struct ari_chmix *cm, uint16_t channel, uint16_t sound,
                            const void *data, uint32_t length, uint32_t flags);

/* AHI_SetFreq(): freq in Hz, 0 to pause (the sound carries on from the
 * same place when it is set again). */
void ari_chmix_set_freq(struct ari_chmix *cm, uint16_t channel, uint32_t freq,
                        uint32_t flags);

/* AHI_SetVol(): AHI Fixed volume and pan. */
void ari_chmix_set_vol(struct ari_chmix *cm, uint16_t channel, int32_t vol,
                       int32_t pan, uint32_t flags);

/* True when nothing is playing on the channel: it was never started, or
 * its last segment ended with silence queued after it. */
int ari_chmix_idle(const struct ari_chmix *cm, uint16_t channel);

/* Source frames played of the channel's current segment; for a one-shot,
 * how far it got. 0 when idle. */
uint32_t ari_chmix_position(const struct ari_chmix *cm, uint16_t channel);

/* Add `frames` output frames of every channel into acc (interleaved
 * stereo int32_t, already cleared or holding other mixing). */
void ari_chmix_mix(struct ari_chmix *cm, int32_t *acc, uint32_t frames);

/* The same frames into an accumulator that holds nothing wanted: what
 * ari_chmix_mix() gives onto a cleared one, without the clear. The first
 * channel that plays stores its frames (the table's store loops, where it
 * has them) and only what it leaves of the block is cleared. */
void ari_chmix_fill(struct ari_chmix *cm, int32_t *acc, uint32_t frames);

#endif
