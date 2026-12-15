/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Hosted AHI drivers (docs/proposal.md, "AHI-driver adapter"; the host's
 * side of the interface is written up in docs/phase3.md).
 *
 * OUTPUT=ahi:MODEID[,RATE] loads the driver of that audio mode from
 * DEVS:AHI and acts as its host in place of ahi.device. Only drivers that
 * let the host mix (AHISF_MIXING) and take 16-bit stereo can be hosted.
 *
 * - Every driver call comes from one task of our own, since drivers make
 *   signals and processes in the calling task (toccata.audio does both).
 * - The server mixes into a ring in fast RAM; the driver's mixer hook,
 *   called when it wants a buffer and often from an interrupt or a
 *   high-priority task of its own, only copies from the ring (silence for
 *   what is missing) and wakes the server. The hook preserves every
 *   register, as v4-era drivers expect.
 * - Drivers have no position or latency call: latency is estimated from
 *   the ring's fill and the driver's buffering.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/ahi.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <libraries/ahi_sub.h>
#include <utility/hooks.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>

#define __NOLIBBASE__
#define AHI_SUB_BASE_NAME (d->base)
#include <proto/ahi_sub.h>

#include <ari/core/ahimode.h>
#include <ari/core/prefs.h>
#include <ari/core/ring.h>
#include <ari/private/stackprobe.h>

#include "server.h"

/* Driver buffers of at most 5 ms and 120 frames. toccata.audio mixes a
 * buffer of up to 128 frames in its interrupt as the card takes it, and a
 * longer one in a priority-127 process; a Forbid() can hold that process
 * off past the next buffer, and the card then plays a buffer three old
 * (docs/phase4.md, "Application corpus"). */
#define PERIOD_HZ        200     /* 5 ms: the shortest player rate, and the buffering's unit */
#define BUFF_FRAMES_MAX  120
#define MODE_DIR         "DEVS:AudioModes"
#define MODE_FILE_MAX    (1024 * 1024)  /* larger is not a mode file */

/* Commands to the driver's task. TAKE and GIVE are sent without waiting,
 * since a driver can take a while (toccata.audio starts a process), and
 * the server must keep the other outputs fed meanwhile. */
enum {
    DC_ALLOC = 1,       /* allocate (at open, to learn the rate) */
    DC_FREE,
    DC_TAKE,            /* allocate and start; freed again on failure */
    DC_GIVE,            /* stop and free */
    DC_QUIT
};

struct command {
    struct Message msg;
    ULONG cmd;
    LONG result;
    struct ari_driver *drv;
};

struct ari_driver {
    struct Process *task;
    struct MsgPort *task_port;  /* the task's */
    struct MsgPort *reply;      /* the server's, for replies */
    struct command cmd;

    struct Library *base;       /* the driver */
    struct AHIAudioCtrlDrv *ac;
    struct Hook mixer, player, sampler;
    UBYTE allocated, started;   /* in the driver's task */

    /* The card: held (allocated and playing) only while wanted, as Paula
     * is. Without it, blocks are paced by the clock and discarded. */
    volatile UBYTE held;        /* the hook reads these two */
    volatile UBYTE busy;        /* DC_TAKE or DC_GIVE in the driver's task */
    UBYTE released, taken;
    ULONG streams, idle_since, next_us, retry_us;

    struct TagItem *tags;       /* AHIDB_Driver ... TAG_MORE the mode's tags */
    UBYTE *mode_tags;           /* the mode's AUDM chunk, relocated */
    UBYTE *mode_data;           /* AUDD, or NULL */
    char driver[32];
    char error[64];

    struct ari_ring *ring;      /* mixed frames, server to hook */
    ULONG target;               /* bytes the server keeps in the ring */
    int16_t *block;
    ULONG rate, quantum, quantum_us, buff_samples, player_hz;
    volatile ULONG underruns;
    volatile ULONG missed;      /* buffers the card played without a hook call */
    APTR seen[4];               /* the hook's last buffers, newest first */
    UBYTE cycle;                /* how many buffers the driver turns, once known */
    void (*wake)(void *);
    void *wake_data;
};

/* ---- hooks ---------------------------------------------------------------
 *
 * Hooks are entered with a0 = hook, a2 = the AHIAudioCtrlDrv, a1 = the
 * message. The mixer saves every register around a call to C; the others
 * do nothing. PreTimer returns FALSE (never skip a buffer) with Z set. */

void ahi_mixer_entry(void);
void ahi_nop_entry(void);
BOOL ahi_pretimer(void);
void ahi_posttimer(void);

__asm__(
    "       .text\n"
    "       .even\n"
    "_ahi_mixer_entry:\n"
    "       movem.l d0-d7/a0-a6,-(sp)\n"
    "       move.l  a1,-(sp)\n"
    "       move.l  a2,-(sp)\n"
    "       move.l  a0,-(sp)\n"
    "       jsr     _ahi_mix\n"
    "       lea     12(sp),sp\n"
    "       movem.l (sp)+,d0-d7/a0-a6\n"
    "       rts\n"
    "_ahi_nop_entry:\n"
    "_ahi_posttimer:\n"
    "       rts\n"
    "_ahi_pretimer:\n"
    "       moveq   #0,d0\n"
    "       rts\n"
    "       .globl  _ahi_mixer_entry\n"
    "       .globl  _ahi_nop_entry\n"
    "       .globl  _ahi_posttimer\n"
    "       .globl  _ahi_pretimer\n");

/* Whether the server is filling the ring: while the card is held, and
 * while it is being taken (the ring fills, then waits for the card). */
static int feeding(const struct ari_driver *d)
{
    return d->held || d->busy == DC_TAKE;
}

/* Room in the ring for another quantum. */
static int wants_quantum(const struct ari_driver *d)
{
    return ari_ring_fill(d->ring) + d->quantum * 4 <= d->target;
}

/* A driver turns a few buffers in order (toccata.audio three). One out
 * of turn means the card has played a buffer the hook never filled: a
 * stale one, a buffer late. Learned from the first repeat. */
static void count_missed(struct ari_driver *d, APTR buf)
{
    int k;

    if (d->cycle) {
        if (buf != d->seen[d->cycle - 1])
            d->missed++;
    } else {
        for (k = 1; k < 4 && !d->cycle; k++)  /* a repeat after another */
            if (d->seen[k] == buf)
                d->cycle = k + 1;
    }
    for (k = 3; k > 0; k--)
        d->seen[k] = d->seen[k - 1];
    d->seen[0] = buf;
}

/* The driver wants ahiac_BuffSamples frames of 16-bit stereo at buf. Any
 * context: no OS calls but the wake (Signal). */
void ahi_mix(struct Hook *h, struct AHIAudioCtrlDrv *ac, void *buf)
    __attribute__((used));
void ahi_mix(struct Hook *h, struct AHIAudioCtrlDrv *ac, void *buf)
{
    struct ari_driver *d = h->h_Data;
    ULONG want = ac->ahiac_BuffSamples * 4, have = ari_ring_fill(d->ring);

    count_missed(d, buf);
    if (have > want)
        have = want;
    ari_ring_peek(d->ring, 0, buf, have);
    ari_ring_consume(d->ring, have);
    if (have < want) {
        memset((UBYTE *)buf + have, 0, want - have);
        if (feeding(d))         /* not while the card is being given back */
            d->underruns++;
    }
    /* Only when the server has a quantum to mix (ahi_get_block): the hook
     * comes up to 400 times a second. */
    if (!feeding(d) || wants_quantum(d))
        d->wake(d->wake_data);
}

/* ---- the driver's task -------------------------------------------------- */

/* Allocate the card. The first time also opens the driver and learns the
 * rate and buffer size it gives; later times must give the same. */
static void do_free(struct ari_driver *d);

static LONG do_alloc(struct ari_driver *d)
{
    char name[64];
    ULONG flags, n;

    if (!d->base) {
        snprintf(name, sizeof(name), "DEVS:AHI/%s.audio", d->driver);
        d->base = OpenLibrary((STRPTR)name, 2);
        if (!d->base) {
            snprintf(d->error, sizeof(d->error), "cannot open %.40s", name);
            return 0;
        }
        d->ac = AllocVec(sizeof(*d->ac), MEMF_PUBLIC);
        if (!d->ac) {
            strcpy(d->error, "out of memory");
            return 0;
        }
        d->mixer.h_Entry = (HOOKFUNC)ahi_mixer_entry;
        d->mixer.h_Data = d;
        d->player.h_Entry = (HOOKFUNC)ahi_nop_entry;
        d->sampler.h_Entry = (HOOKFUNC)ahi_nop_entry;
    }
    memset(d->ac, 0, sizeof(*d->ac));
    memset(d->seen, 0, sizeof(d->seen));     /* new buffers each time */
    d->cycle = 0;
    d->ac->ahiac_MixFreq = d->rate;
    d->ac->ahiac_Channels = 1;
    d->ac->ahiac_Sounds = 1;
    d->ac->ahiac_PlayerFunc = &d->player;
    if (!d->player_hz) {        /* from the rate asked for: the same every time */
        d->player_hz = d->rate / BUFF_FRAMES_MAX + 1;
        if (d->player_hz < PERIOD_HZ)
            d->player_hz = PERIOD_HZ;
    }
    d->ac->ahiac_PlayerFreq = d->player_hz << 16;
    d->ac->ahiac_MinPlayerFreq = d->player_hz << 16;
    d->ac->ahiac_MaxPlayerFreq = d->player_hz << 16;
    d->ac->ahiac_Flags = AHIACF_STEREO;

    flags = AHIsub_AllocAudio(d->tags, d->ac);
    d->allocated = 1;
    if (flags & AHISF_ERROR) {
        strcpy(d->error, "the card is in use, or missing");
        return 0;
    }
    if (!(flags & AHISF_MIXING)) {
        strcpy(d->error, "the card mixes in hardware: not hostable");
        return 0;
    }
    if (!(flags & AHISF_KNOWSTEREO)) {
        strcpy(d->error, "the driver takes no 16-bit stereo: not hostable");
        return 0;
    }
    if (flags & AHISF_TIMING) {
        n = (d->ac->ahiac_MixFreq << 8) / (d->ac->ahiac_PlayerFreq >> 8);
        d->ac->ahiac_BuffSamples = n > 65535 ? 65535 : n;
    }
    n = d->ac->ahiac_BuffSamples;
    if (!n) {
        strcpy(d->error, "the driver gave no buffer size");
        return 0;
    }
    if (!d->buff_samples && n > BUFF_FRAMES_MAX && d->ac->ahiac_MixFreq != d->rate) {
        /* The driver rounded the rate up past the buffer size: again,
         * with the player rate for the rate it gives. */
        d->rate = d->ac->ahiac_MixFreq;
        d->player_hz = 0;
        do_free(d);
        return do_alloc(d);
    }
    if (d->buff_samples && (n != d->buff_samples || d->ac->ahiac_MixFreq != d->rate)) {
        strcpy(d->error, "the driver changed its rate");
        return 0;
    }
    d->rate = d->ac->ahiac_MixFreq;     /* as the driver rounded it */
    d->buff_samples = n;
    d->ac->ahiac_MinBuffSamples = n;
    d->ac->ahiac_MaxBuffSamples = n;
    d->ac->ahiac_BuffType = AHIST_S16S;
    d->ac->ahiac_BuffSize = ((n * 4 * (flags & AHISF_CANPOSTPROCESS ? 2 : 1) + 7) & ~7UL) + 80;
    d->ac->ahiac_MixerFunc = &d->mixer;
    d->ac->ahiac_SamplerFunc = &d->sampler;
    d->ac->ahiac_PreTimer = ahi_pretimer;
    d->ac->ahiac_PostTimer = ahi_posttimer;
    return 1;
}

static void do_free(struct ari_driver *d)
{
    if (d->allocated)
        AHIsub_FreeAudio(d->ac);    /* also after a failed AllocAudio */
    d->allocated = 0;
}

static void task_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct command *c;
    struct ari_driver *d;

    stackprobe_paint();
    WaitPort(&me->pr_MsgPort);
    c = (struct command *)GetMsg(&me->pr_MsgPort);
    d = c->drv;
    d->task_port = CreateMsgPort();
    c->result = d->task_port != NULL;
    ReplyMsg(&c->msg);
    if (!d->task_port)
        return;
    for (;;) {
        WaitPort(d->task_port);
        c = (struct command *)GetMsg(d->task_port);
        switch (c->cmd) {
        case DC_ALLOC:
            c->result = do_alloc(d);
            break;
        case DC_FREE:
            do_free(d);
            break;
        case DC_TAKE:
            c->result = do_alloc(d);
            if (c->result) {
                /* Stop is due even after a failed Start (the driver's rule). */
                d->started = 1;
                c->result = AHIsub_Start(AHISF_PLAY, d->ac) == AHIE_OK;
                if (!c->result) {
                    strcpy(d->error, "the driver would not start");
                    AHIsub_Stop(AHISF_PLAY | AHISF_RECORD, d->ac);
                    d->started = 0;
                }
            }
            if (!c->result)
                do_free(d);
            break;
        case DC_GIVE:
            if (d->started)
                AHIsub_Stop(AHISF_PLAY | AHISF_RECORD, d->ac);
            d->started = 0;
            do_free(d);
            break;
        case DC_QUIT:
            do_free(d);
            if (d->ac)
                FreeVec(d->ac);
            if (d->base)
                CloseLibrary(d->base);
            DeleteMsgPort(d->task_port);
            d->task_port = NULL;
            stackprobe_report("ARI-AHI-driver", "process");
            /* Exit inside Forbid(), so the server cannot unload this code
             * before the task is gone. */
            Forbid();
            ReplyMsg(&c->msg);
            return;
        }
        ReplyMsg(&c->msg);
    }
}

static void send(struct ari_driver *d, ULONG cmd)
{
    d->cmd.msg.mn_Node.ln_Type = NT_MESSAGE;
    d->cmd.msg.mn_ReplyPort = d->reply;
    d->cmd.msg.mn_Length = sizeof(d->cmd);
    d->cmd.cmd = cmd;
    d->cmd.result = 0;
    d->cmd.drv = d;
    PutMsg(cmd ? d->task_port : &d->task->pr_MsgPort, &d->cmd.msg);
}

/* The reply to a TAKE or GIVE, if it has come. */
static void collect(struct ari_driver *d)
{
    if (!d->busy || !GetMsg(d->reply))
        return;
    if (d->busy == DC_TAKE) {
        d->held = d->cmd.result != 0;
        d->taken = !d->held;
        d->retry_us = server_now_us() + 1000000;    /* while taken, ask once a second */
    } else {
        d->next_us = server_now_us();
    }
    d->busy = 0;
}

/* Wait for a TAKE or GIVE to finish. */
static void settle(struct ari_driver *d)
{
    while (d->busy) {
        WaitPort(d->reply);
        collect(d);
    }
}

/* Run one command in the driver's task and wait for it. */
static LONG command(struct ari_driver *d, ULONG cmd)
{
    settle(d);
    send(d, cmd);
    WaitPort(d->reply);
    GetMsg(d->reply);
    return d->cmd.result;
}

/* ---- mode files --------------------------------------------------------- */

/* Find mode `id` in DEVS:AudioModes and build the driver's tag list. */
static int load_mode(struct ari_driver *d, ULONG id, char *name, ULONG name_len)
{
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
    UBYTE *buf = NULL;
    BPTR dir = Lock((STRPTR)MODE_DIR, ACCESS_READ), old;
    struct ari_ahi_file *f = AllocVec(sizeof(*f), MEMF_PUBLIC);
    int found = 0;

    if (!fib || !dir || !f || !Examine(dir, fib))
        goto done;
    old = CurrentDir(dir);
    while (!found && ExNext(dir, fib)) {
        const struct ari_ahi_mode *m;
        BPTR fh;
        LONG n;

        if (fib->fib_DirEntryType > 0 || fib->fib_Size <= 0 || fib->fib_Size > MODE_FILE_MAX)
            continue;
        if (buf)
            FreeVec(buf);
        buf = AllocVec(fib->fib_Size, MEMF_PUBLIC);
        if (!buf || !(fh = Open(fib->fib_FileName, MODE_OLDFILE)))
            continue;
        n = Read(fh, buf, fib->fib_Size);
        Close(fh);
        if (n <= 0 || !ari_ahi_parse(buf, (ULONG)n, f) || !(m = ari_ahi_find(f, id)))
            continue;
        found = 1;
        strcpy(d->driver, f->driver);
        if (!Stricmp((STRPTR)f->driver, (STRPTR)"device") ||
            !Stricmp((STRPTR)f->driver, (STRPTR)"ari")) {
            found = -1;         /* AHI's own, or ARI through AHI: a loop */
            break;
        }
        if (!ari_ahi_tag(m, ARI_AHIDB_STEREO, 0)) {
            found = -2;
            break;
        }
        {
            const char *mn = ari_ahi_string(m, ARI_AHIDB_NAME);

            snprintf(name, name_len, "%s", mn ? mn : f->driver);
        }
        /* The mode's tags, relocated: strings are offsets into the chunk. */
        d->mode_tags = AllocVec(m->size, MEMF_PUBLIC);
        if (f->data_size)
            d->mode_data = AllocVec(f->data_size, MEMF_PUBLIC);
        d->tags = AllocVec(4 * sizeof(struct TagItem), MEMF_PUBLIC);
        if (!d->mode_tags || !d->tags || (f->data_size && !d->mode_data)) {
            found = 0;
            break;
        }
        CopyMem((APTR)m->chunk, d->mode_tags, m->size);
        {
            struct TagItem *t;

            for (t = (struct TagItem *)d->mode_tags; t->ti_Tag != TAG_DONE; t++)
                if ((t->ti_Tag & AHI_TagBaseR) == AHI_TagBaseR)
                    t->ti_Data += (ULONG)d->mode_tags;
        }
        if (d->mode_data)
            CopyMem((APTR)f->data, d->mode_data, f->data_size);
        d->tags[0].ti_Tag = AHIDB_Driver;
        d->tags[0].ti_Data = (ULONG)d->driver;
        d->tags[1].ti_Tag = d->mode_data ? AHIDB_Data : TAG_IGNORE;
        d->tags[1].ti_Data = (ULONG)d->mode_data;
        d->tags[2].ti_Tag = AHIDB_DriverBaseName;
        d->tags[2].ti_Data = (ULONG)"DEVS:AHI";
        d->tags[3].ti_Tag = TAG_MORE;
        d->tags[3].ti_Data = (ULONG)d->mode_tags;
    }
    CurrentDir(old);
done:
    if (dir)
        UnLock(dir);
    if (fib)
        FreeDosObject(DOS_FIB, fib);
    if (buf)
        FreeVec(buf);
    if (f)
        FreeVec(f);
    return found;
}

/* ---- the driver --------------------------------------------------------- */

static void ahi_stop(struct ari_driver *d);

static void free_all(struct ari_driver *d)
{
    if (d->task) {
        ahi_stop(d);
        command(d, DC_QUIT);    /* frees the card and closes the driver */
    }
    if (d->reply) {
        server_extra_sigs &= ~(1UL << d->reply->mp_SigBit);
        DeleteMsgPort(d->reply);
    }
    if (d->ring)
        FreeVec(d->ring);
    if (d->block)
        FreeVec(d->block);
    if (d->tags)
        FreeVec(d->tags);
    if (d->mode_tags)
        FreeVec(d->mode_tags);
    if (d->mode_data)
        FreeVec(d->mode_data);
    FreeVec(d);
}

static uint32_t ahi_open(struct ari_driver **out, const struct ari_output_request *req,
                         struct ari_output_info *info)
{
    struct ari_driver *d;
    const char *a = req->args;
    char *end;
    ULONG id, rate, ms = req->quantum_ms ? req->quantum_ms : 10, bytes, size, period;
    int found;

    if (!a || !*a) {
        strcpy(info->reason, "no audio mode ID (ahi:MODEID[,RATE])");
        return ARI_DRV_REFUSED;
    }
    /* Hex, as AHI prefs show it: "0x000A0003", "$A0003" or "A0003". */
    id = strtoul(a + (a[0] == '$'), &end, 16);
    if (end == a + (a[0] == '$') || (*end && *end != ',') || !id) {
        strcpy(info->reason, "bad audio mode ID (ahi:MODEID[,RATE], in hex)");
        return ARI_DRV_REFUSED;
    }
    rate = req->rate;
    if (*end == ',') {
        rate = strtoul(end + 1, &end, 10);
        if (*end) {
            strcpy(info->reason, "bad rate (ahi:MODEID[,RATE])");
            return ARI_DRV_REFUSED;
        }
    }
    d = AllocVec(sizeof(*d), MEMF_PUBLIC | MEMF_CLEAR);
    if (!d) {
        strcpy(info->reason, "out of memory");
        return ARI_DRV_FAILED;
    }
    d->rate = rate;
    d->wake = req->wake;
    d->wake_data = req->wake_data;
    if (d->rate < ARI_RATE_MIN || d->rate > ARI_RATE_MAX || ms < ARI_QUANTUM_MIN_MS ||
        ms > ARI_QUANTUM_DEV_MAX_MS) {
        FreeVec(d);
        strcpy(info->reason, "rate or quantum out of range");
        return ARI_DRV_REFUSED;
    }

    found = load_mode(d, id, info->name, sizeof(info->name));
    if (found <= 0) {
        snprintf(info->reason, sizeof(info->reason),
                 found == -1 ? "mode 0x%08lx is AHI's own or ARI's: not hosted"
                 : found == -2 ? "mode 0x%08lx is mono: use a stereo mode"
                 : "no audio mode 0x%08lx in " MODE_DIR, id);
        free_all(d);
        return ARI_DRV_REFUSED;
    }

    /* The driver's own task, at the server's priority. */
    d->reply = CreateMsgPort();
    if (d->reply)
        d->task = CreateNewProcTags(NP_Entry, (ULONG)task_main, NP_Name, (ULONG)"ARI AHI driver",
                                    NP_Priority, SERVER_PRI_MAX, NP_StackSize, 16384, TAG_DONE);
    if (!d->task || !command(d, 0)) {
        if (d->task && !d->task_port)
            d->task = NULL;     /* it has already gone */
        strcpy(info->reason, "cannot start the driver's task");
        free_all(d);
        return ARI_DRV_FAILED;
    }
    /* Allocate once to learn whether the mode can be hosted, at what rate
     * and with what buffer; the card is taken again when a stream wants it. */
    if (!command(d, DC_ALLOC)) {
        strcpy(info->reason, d->error);
        free_all(d);
        return ARI_DRV_FAILED;
    }
    command(d, DC_FREE);
    server_extra_sigs |= 1UL << d->reply->mp_SigBit;    /* TAKE and GIVE replies */

    d->quantum = d->rate * ms / 1000;
    d->quantum_us = (ULONG)((uint64_t)d->quantum * 1000000 / d->rate);
    /* The server tops the ring up in quanta after each hook call, so it
     * holds more than target - quantum after a refill. The ring and the
     * driver's two buffers hold four 5 ms periods and a quantum: two
     * periods there leave a whole driver period of slack for a late
     * server, as with 5 ms driver buffers. */
    period = d->rate / PERIOD_HZ;
    if (period < d->buff_samples)
        period = d->buff_samples;
    d->target = (4 * period + d->quantum - 2 * d->buff_samples) * 4;
    bytes = d->target + d->quantum * 4;
    size = ari_ring_size_for(bytes, 4);
    d->ring = size ? AllocVec(sizeof(struct ari_ring) + size, MEMF_PUBLIC | MEMF_CLEAR) : NULL;
    d->block = AllocVec(d->quantum * 4, MEMF_PUBLIC | MEMF_CLEAR);
    if (!d->ring || !d->block) {
        strcpy(info->reason, "out of memory");
        free_all(d);
        return ARI_DRV_FAILED;
    }
    ari_ring_init(d->ring, size, 4, 0);

    info->rate = d->rate;
    info->quantum = d->quantum;
    info->latency_us = (ULONG)((uint64_t)(d->target / 4 + 2 * d->buff_samples) * 1000000 /
                               d->rate);
    info->layout = ARI_OUT_S16_STEREO;
    *out = d;
    return ARI_DRV_ACTIVE;
}

static void ahi_close(struct ari_driver *d)
{
    free_all(d);
}

/* Take the card: prime the ring with silence (so the first buffers are
 * not underruns), then have the driver's task allocate and start it. */
static void take(struct ari_driver *d)
{
    ari_ring_consume(d->ring, ari_ring_fill(d->ring));     /* the hook is not running */
    memset(d->block, 0, d->quantum * 4);
    while (ari_ring_fill(d->ring) < d->target)
        ari_ring_write(d->ring, d->block, d->quantum * 4);
    send(d, DC_TAKE);
    d->busy = DC_TAKE;
}

static void give_back(struct ari_driver *d)
{
    if (!d->held)
        return;
    d->held = 0;
    send(d, DC_GIVE);
    d->busy = DC_GIVE;
}

/* Act on the driver task's replies, the stream count and the hold time. */
static void poll(struct ari_driver *d)
{
    ULONG now = server_now_us();

    collect(d);
    if (d->busy)
        return;
    if (d->released) {
        give_back(d);           /* taken while the release was asked for */
        return;
    }
    if (d->streams) {
        d->idle_since = 0;
        if (!d->held && (!d->taken || (LONG)(now - d->retry_us) >= 0))
            take(d);
    } else if (d->held) {
        if (!d->idle_since)
            d->idle_since = now | 1;
        else if (now - d->idle_since >= server_hold_s * 1000000)
            give_back(d);
    }
}

static int32_t ahi_start(struct ari_driver *d)
{
    d->next_us = server_now_us();
    return 0;
}

static void ahi_stop(struct ari_driver *d)
{
    settle(d);
    if (d->held) {
        d->held = 0;
        command(d, DC_GIVE);
    }
}

static int32_t ahi_get_block(struct ari_driver *d, struct ari_out_block *blk)
{
    poll(d);
    blk->plane[0] = d->block;
    blk->plane[1] = blk->plane[2] = blk->plane[3] = NULL;
    blk->frames = d->quantum;
    if (feeding(d))
        return wants_quantum(d);
    if (d->busy)
        return 0;               /* being given back */
    {
        ULONG now = server_now_us();
        LONG late = (LONG)(now - d->next_us);

        if (late < 0)
            return 0;
        if (late > (LONG)(4 * d->quantum_us))
            d->next_us = now;
        d->next_us += d->quantum_us;
        return 1;
    }
}

static void ahi_commit(struct ari_driver *d)
{
    if (feeding(d))
        ari_ring_write(d->ring, d->block, d->quantum * 4);
}

/* Estimated: what is in the ring, plus the driver's buffer being played
 * and the one it has queued. */
static uint32_t ahi_latency_us(struct ari_driver *d)
{
    ULONG frames = (feeding(d) ? ari_ring_fill(d->ring) : d->target) / 4 + 2 * d->buff_samples;

    return (uint32_t)((uint64_t)frames * 1000000 / d->rate);
}

/* Paced by the card while it is held (the hook wakes the server). */
static uint32_t ahi_control(struct ari_driver *d, uint32_t request, uint32_t value,
                            char reason[64])
{
    switch (request) {
    case ARI_DRVC_UNDERRUNS:
        return d->underruns;
    case ARI_DRVC_MISSED:
        return d->missed;
    case ARI_DRVC_STATE:
        if (reason)
            reason[0] = 0;
        if (d->held)
            return ARI_DRV_ACTIVE;
        if (d->released) {
            if (reason)
                strcpy(reason, "card released (ARIA_Release)");
            return ARI_DRV_RELEASED;
        }
        if (d->busy == DC_TAKE) {
            if (reason)
                strcpy(reason, "starting the card");
            return ARI_DRV_STANDBY;
        }
        if (d->taken) {
            if (reason)
                strcpy(reason, d->error);
            return ARI_DRV_TAKEN;
        }
        if (reason)
            strcpy(reason, "card freed while idle");
        return ARI_DRV_STANDBY;
    case ARI_DRVC_STREAMS:
        d->streams = value;
        poll(d);
        return 0;
    case ARI_DRVC_RELEASE:
        d->released = value != 0;
        if (d->released) {
            give_back(d);
            d->taken = 0;
        }
        poll(d);
        return 1;
    default:
        return 0;
    }
}

const struct ari_driver_ops out_ahi_ops = {
    ARI_DRIVER_VERSION, sizeof(struct ari_driver_ops), "ahi",
    ahi_open, ahi_close, ahi_start, ahi_stop, ahi_get_block, ahi_commit,
    ahi_latency_us, ahi_control
};
