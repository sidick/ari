/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_ENGINE_H
#define ARI_CORE_ENGINE_H

/*
 * The mixing engine: streams, outputs, attributes, notification and the
 * overload policy, as described in docs/api.md. Portable C with no OS
 * calls; the server shell supplies memory, time and signalling through
 * struct ari_core_ops. Not thread-safe: the server calls it from its mix
 * task only. Clients touch only their rings.
 */

#include <stdint.h>

#include <ari/core/mix.h>
#include <ari/core/overload.h>
#include <ari/core/ring.h>
#include <ari/driver.h>

/* Error codes: the same values as ARIERR_ in <libraries/ari.h>. */
#define ARI_E_OK        0
#define ARI_E_NOMEM     2
#define ARI_E_BADTAG    3
#define ARI_E_FORMAT    4
#define ARI_E_NOOBJECT  5
#define ARI_E_READONLY  6
#define ARI_E_BUSY      7
#define ARI_E_NOOUTPUT  11

/* Object types and formats: the same values as ARIOT_ and ARIFMT_. */
#define ARI_OBJ_OUTPUT  1
#define ARI_OBJ_STREAM  2

#define ARI_FMT_S8_MONO     1
#define ARI_FMT_S8_STEREO   2
#define ARI_FMT_S16_MONO    3
#define ARI_FMT_S16_STEREO  4

/* States: the same values as ARIS_. */
#define ARI_ST_WAITING  0
#define ARI_ST_PLAYING  1
#define ARI_ST_UNDERRUN 2
#define ARI_ST_DRAINED  3
#define ARI_ST_DROPPED  4
#define ARI_ST_SILENCED 5       /* playing, but its output has lost the hardware */
#define ARI_ST_ACTIVE   16
#define ARI_ST_FAILED   17
#define ARI_ST_REFUSED  18
#define ARI_ST_STANDBY  19      /* hardware freed while idle; taken back on demand */
#define ARI_ST_RELEASED 20      /* hardware freed on request, kept free */
#define ARI_ST_TAKEN    21      /* another program has the hardware */

/* An output in one of these states takes streams and mixes; only ACTIVE,
 * and STANDBY between its streams, is heard. */
#define ARI_ST_RUNNING(st) ((st) == ARI_ST_ACTIVE || (st) >= ARI_ST_STANDBY)
#define ARI_ST_SILENT(st)  ((st) == ARI_ST_RELEASED || (st) == ARI_ST_TAKEN)

/* Events: the same values as ARINF_. */
#define ARI_EV_ADDED    (1u << 0)
#define ARI_EV_REMOVED  (1u << 1)
#define ARI_EV_CHANGED  (1u << 2)
#define ARI_EV_STATE    (1u << 3)
#define ARI_EV_QUIT     (1u << 4)

/* A stream whose rate is within this of its output's (16.16 of a frame, about
 * 0.2%) plays at the output's rate when the output's snap is on. */
#define ARI_SNAP_TOL    131

#define ARI_GAIN_MAX    32767
#define ARI_PAN_MAX     4096
#define ARI_RATE_MIN    4000
#define ARI_RATE_MAX    96000
#define ARI_NAME_LEN    32

struct ari_notify;

#define ARI_CORE_OPS_VERSION 1

struct ari_core_ops {
    uint16_t version;
    void *ctx;
    /* Zeroed memory that clients can also reach (MEMF_PUBLIC). NULL if none. */
    void *(*alloc)(void *ctx, uint32_t bytes);
    void (*free)(void *ctx, void *p);
    /* A free-running microsecond clock. */
    uint32_t (*now_us)(void *ctx);
    /* Signal a stream's owner; the shell checks the owner still exists. */
    void (*signal)(void *ctx, void *owner, uint32_t mask);
    /* Deliver a notification: n->sent_* hold what to send. For a message
     * handle the shell calls ari_engine_notify_replied() when it comes back. */
    void (*notify)(void *ctx, struct ari_notify *n);
};

struct ari_stream_params {
    uint32_t format;            /* ARI_FMT_ */
    uint32_t rate;
    uint32_t output_id;         /* 0 = default */
    uint32_t buffer_ms;         /* 0 = two quanta */
    uint32_t watermark_ms;      /* 0 = half the ring */
    int32_t priority;
    uint32_t gain;
    int32_t pan;
    uint32_t mute;
    const char *name;           /* may be NULL */
    void *owner;                /* opaque to the core: the shell's client record */
    uint32_t sigmask;
};

struct ari_output;

struct ari_stream {
    struct ari_stream *next;
    uint32_t id;
    void *owner;
    uint32_t sigmask;
    struct ari_ring *ring;
    struct ari_output *out;
    uint32_t format, rate, frame_size;
    uint32_t step;              /* 16.16 source frames per output frame */
    uint32_t frac;              /* fraction of a frame carried between passes */
    uint16_t gain;
    int16_t pan;
    uint8_t mute, dropped, state, pad;
    int8_t priority;
    uint32_t underruns;
    uint32_t position;          /* source frames mixed */
    uint32_t since;             /* output frames since it last mixed any */
    uint8_t ended, pad2[3];     /* drain: everything is mixed */
    uint16_t peak_l, peak_r;
    char name[ARI_NAME_LEN];
};

struct ari_output {
    struct ari_output *next;
    uint32_t id;
    uint32_t state;             /* ARI_ST_ACTIVE, _FAILED, _REFUSED */
    uint32_t rate, quantum, latency_us, layout;
    uint32_t latency_frames;    /* latency_us at the output's rate */
    uint16_t gain;
    uint8_t mute, dither;       /* dither: TPDF on 8-bit output */
    uint8_t snap;               /* ari_output_set_ratesnap() */
    uint16_t peak_l, peak_r;
    uint32_t dither_state;
    /* 14-bit calibration, left and right (ari_paula_cal_table()); set by
     * the shell, NULL for the plain split. */
    const uint16_t *cal[2];
    int32_t *acc;               /* quantum * 2 */
    struct ari_overload overload;
    uint32_t last_pass_us;
    uint32_t quantum_us;        /* how long a quantum plays */
    uint32_t meter_k;           /* meter release per pass, Q16 */
    char name[ARI_NAME_LEN];
    char reason[64];
};

/* A notification handle; the shell owns `target` (its port or task). */
struct ari_notify {
    struct ari_notify *next;
    uint32_t id;
    void *owner;
    void *target;
    uint32_t events, types;     /* ARI_EV_ mask; mask of 1 << ARI_OBJ_ */
    uint8_t by_signal;          /* only signal; no message, no merging */
    uint8_t outstanding;        /* a message is out and not yet replied */
    uint32_t pend_events, pend_id, pend_type, pend_count;
    uint32_t sent_events, sent_id, sent_type, sent_count;
};

struct ari_engine {
    const struct ari_core_ops *ops;
    const struct ari_mix_ops *mix;
    uint32_t next_id;
    uint32_t default_output;
    struct ari_stream *streams;     /* in ID order */
    struct ari_output *outputs;     /* in ID order */
    struct ari_notify *notifies;    /* in ID order */
    uint8_t *scratch;               /* contiguous copy of a ring's wrapped window */
    uint32_t scratch_size;
    /* Called for every event posted (the shell's event log), before it is
     * merged for the notify handles; NULL for none. It may read the engine
     * but not change it, and it runs inside the mix pass when the event
     * comes from one: it must not wait or do I/O. */
    void (*on_event)(void *ctx, uint32_t type, uint32_t id, uint32_t event);
    void *on_event_ctx;
    /* Set to have every pass go through the accumulator, with no copy pass
     * (ari_engine_mix); the two give the same output. For the tests. */
    uint8_t no_copy_pass;
};

void ari_engine_init(struct ari_engine *e, const struct ari_core_ops *ops);
/* Free everything. With free_rings false, streams' rings are left to their
 * clients and not touched (forced quit, docs/api.md): the caller marks them
 * ARI_RING_CLOSED first. The same holds for close_stream's free_ring. */
void ari_engine_free(struct ari_engine *e, int free_rings);

/* Outputs. `info` is what the driver answered; state is ARI_ST_ACTIVE,
 * _FAILED or _REFUSED. The first active output becomes the default. */
struct ari_output *ari_engine_add_output(struct ari_engine *e, const char *name,
                                         uint32_t state,
                                         const struct ari_output_info *info);
int ari_engine_remove_output(struct ari_engine *e, struct ari_output *o);
/* Rate snap (the RATESNAP setting): streams within about 0.2% of the output's
 * rate play at the output's rate, without resampling, as AHI's
 * AHIpaulaFakeMixFreq does for Paula. Off by default. Applies to the streams
 * playing now as well. */
void ari_output_set_ratesnap(struct ari_engine *e, struct ari_output *o, int on);

/* A running output's hardware state changed (ARI_ST_ACTIVE, _STANDBY,
 * _RELEASED, _TAKEN), with a reason for ARIA_Reason (may be NULL). Posts a
 * state event for the output, and for each of its streams whose reported
 * state changes between PLAYING and SILENCED. */
void ari_engine_set_output_state(struct ari_engine *e, struct ari_output *o,
                                 uint32_t state, const char *reason);

/* Streams. */
struct ari_stream *ari_engine_open_stream(struct ari_engine *e,
                                          const struct ari_stream_params *p,
                                          int32_t *err);
void ari_engine_close_stream(struct ari_engine *e, struct ari_stream *s,
                             int free_ring);

/* One mix pass of one quantum into blk. */
void ari_engine_mix(struct ari_engine *e, struct ari_output *o,
                    const struct ari_out_block *blk);

/* Objects and attributes. Tags are the ARIA_ values. */
uint32_t ari_engine_next(const struct ari_engine *e, uint32_t type, uint32_t previd);
void *ari_engine_find(const struct ari_engine *e, uint32_t id, uint32_t *type);
int32_t ari_engine_get(const struct ari_engine *e, uint32_t id, uint32_t tag,
                       uint32_t *value);
/* String attributes (ARIA_Name, ARIA_Reason); NULL if none. */
const char *ari_engine_get_string(const struct ari_engine *e, uint32_t id,
                                  uint32_t tag);
int32_t ari_engine_set(struct ari_engine *e, uint32_t id, uint32_t tag,
                       uint32_t value);
int32_t ari_engine_set_name(struct ari_engine *e, uint32_t id, const char *name);

/* Notification. */
struct ari_notify *ari_engine_add_notify(struct ari_engine *e, void *owner,
                                         void *target, uint32_t events,
                                         uint32_t types, int by_signal);
void ari_engine_remove_notify(struct ari_engine *e, struct ari_notify *n);
void ari_engine_post(struct ari_engine *e, uint32_t type, uint32_t id,
                     uint32_t event);
/* Deliver pending events to handles with nothing outstanding. */
void ari_engine_flush(struct ari_engine *e);
void ari_engine_notify_replied(struct ari_engine *e, struct ari_notify *n);

/* Format helpers. */
uint32_t ari_format_frame_size(uint32_t format);   /* 0 if not supported */

/* Tag values used by the core: the ARIA_ values of <libraries/ari.h>. */
#define ARI_TAG(n)          (0x80000000u + 0x41520000u + (n))
#define ARI_A_ID            ARI_TAG(2)
#define ARI_A_TYPE          ARI_TAG(3)
#define ARI_A_NAME          ARI_TAG(4)
#define ARI_A_FORMAT        ARI_TAG(6)
#define ARI_A_RATE          ARI_TAG(7)
#define ARI_A_OUTPUT        ARI_TAG(8)
#define ARI_A_BUFFER_MS     ARI_TAG(9)
#define ARI_A_WATERMARK_MS  ARI_TAG(10)
#define ARI_A_PRIORITY      ARI_TAG(11)
#define ARI_A_GAIN          ARI_TAG(12)
#define ARI_A_PAN           ARI_TAG(13)
#define ARI_A_MUTE          ARI_TAG(14)
#define ARI_A_PEAK_LEFT     ARI_TAG(15)
#define ARI_A_PEAK_RIGHT    ARI_TAG(16)
#define ARI_A_LATENCY       ARI_TAG(17)
#define ARI_A_POSITION      ARI_TAG(18)
#define ARI_A_STATE         ARI_TAG(19)
#define ARI_A_DEFAULT       ARI_TAG(20)
#define ARI_A_REASON        ARI_TAG(21)
#define ARI_A_UNDERRUNS     ARI_TAG(22)
#define ARI_A_QUANTUM       ARI_TAG(24)
#define ARI_A_DEGRADED      ARI_TAG(25)
#define ARI_A_RELEASE       ARI_TAG(26)

#endif
