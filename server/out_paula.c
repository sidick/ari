/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The native Paula output (docs/proposal.md, "Paula driver" and "Software
 * that uses Paula without asking"; docs/phase0/paula-ring.md and
 * audio-device.md).
 *
 * The mixer writes straight into a ring of blocks in chip RAM. Paula's AUD0
 * interrupt comes as Paula starts the block queued last time; the handler
 * only queues the next one (or a silent block, counting an underrun) and
 * wakes the server. No copying and no mixing at interrupt time.
 *
 * Paula is allocated through audio.device at a low precedence with an
 * ADCMD_LOCK always outstanding. The lock's reply means another program
 * has taken the channels: DMA stops and the channels are freed at once,
 * and an allocation is queued to take them back when that program frees
 * them. With no streams for the hold time the channels are freed too, and
 * taken again when a stream opens. Without Paula the driver hands out
 * blocks in real time and discards them, so streams keep running
 * (ARIS_SILENCED) rather than stall.
 *
 * Channels 0 and 3 are left, 1 and 2 right. 14-bit uses all four: 0 and 1
 * coarse at volume 64, 3 and 2 fine at volume 1. 8-bit uses 0 and 1.
 */

#include <stdio.h>
#include <string.h>

#include <devices/audio.h>
#include <exec/interrupts.h>
#include <exec/memory.h>
#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include <hardware/intbits.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <clib/alib_protos.h>

#include <ari/core/paula.h>
#include <ari/core/prefs.h>

#include "server.h"

static volatile struct Custom *const hw = (volatile struct Custom *)0xdff000;

#define MAX_AHEAD ARI_AHEAD_MAX
#define STR_(x)   #x
#define STR(x)    STR_(x)

/* What the interrupt shares with the server. */
struct ring {
    /* Blocks filled and queued, as free-running counts (their difference
     * is the blocks waiting), and the slots they are in: a count modulo the
     * slots would jump when the count wraps, unless slots were a power of 2. */
    volatile UWORD wr;          /* blocks the mixer has filled; written by the server */
    volatile UWORD rd;          /* blocks queued to Paula; written by the interrupt */
    UWORD wr_slot, rd_slot;     /* the next slot each will use */
    UWORD slots;
    UWORD channels;
    UBYTE *slot[MAX_AHEAD + 2][4];  /* per channel, in Paula's channel order */
    UBYTE *silence;
    volatile ULONG underruns;
    void (*wake)(void *);
    void *wake_data;
};

enum hw_state { HW_FREE, HW_ASKING, HW_WAITING, HW_HELD };

struct ari_driver {
    struct ring ring;
    struct Interrupt irq;
    struct Interrupt *old_irq;
    UBYTE *chip;
    ULONG chip_size;
    int8_t *discard[4];         /* fast RAM, for blocks mixed without Paula */

    struct MsgPort *port;
    struct IOAudio *aio, *lock;
    UBYTE audio_open, lock_out, dma;
    enum hw_state hw;
    UWORD key;

    UBYTE mode, released;
    UBYTE taken;                /* lost to another program since last held */
    UWORD period;
    ULONG rate, quantum, quantum_us, ahead;
    BYTE precedence;
    ULONG idle_since, streams;
    ULONG next_us;              /* without Paula: when the next block is due */
    char reason[64];
};

static UBYTE open_once;        /* one Paula, so one instance */

static UBYTE masks[2][1] = { { 3 }, { 15 } };  /* 8-bit: 0 and 1; 14-bit: all */

/* AUD0: Paula has just started the block queued last time. */
static void paula_irq(register struct ring *r __asm("a1"))
{
    UBYTE *const *p;
    UWORD c;

    hw->intreq = INTF_AUD0;
    if (r->wr != r->rd) {
        p = r->slot[r->rd_slot];
        if (++r->rd_slot == r->slots)
            r->rd_slot = 0;
        r->rd++;
        for (c = 0; c < r->channels; c++)
            hw->aud[c].ac_ptr = (UWORD *)p[c];
    } else {
        for (c = 0; c < r->channels; c++)
            hw->aud[c].ac_ptr = (UWORD *)r->silence;
        r->underruns++;
    }
    r->wake(r->wake_data);
}

/* ---- the hardware ------------------------------------------------------- */

/* Our channels' interrupt bits: the others may belong to another program
 * (8-bit mode leaves channels 2 and 3 to audio.device). */
static UWORD our_ints(const struct ari_driver *d)
{
    return d->ring.channels == 4 ? INTF_AUD0 | INTF_AUD1 | INTF_AUD2 | INTF_AUD3
                                 : INTF_AUD0 | INTF_AUD1;
}

static void dma_start(struct ari_driver *d)
{
    UWORD c, n = d->ring.channels;

    Disable();
    d->old_irq = SetIntVector(INTB_AUD0, &d->irq);
    hw->intena = our_ints(d);
    hw->intreq = our_ints(d);
    for (c = 0; c < n; c++) {
        hw->aud[c].ac_ptr = (UWORD *)d->ring.silence;
        hw->aud[c].ac_len = (UWORD)(d->quantum / 2);
        hw->aud[c].ac_per = d->period;
    }
    hw->aud[0].ac_vol = 64;
    hw->aud[1].ac_vol = 64;
    if (n == 4) {
        hw->aud[2].ac_vol = 1;
        hw->aud[3].ac_vol = 1;
    }
    hw->intena = INTF_SETCLR | INTF_AUD0;
    hw->dmacon = DMAF_SETCLR | (n == 4 ? DMAF_AUDIO : DMAF_AUD0 | DMAF_AUD1);
    Enable();
    d->dma = 1;
}

/* Stop Paula and give audio.device its interrupt back, with no AUD0
 * request left for its handler to misread. */
static void dma_stop(struct ari_driver *d)
{
    UWORD c;

    if (!d->dma)
        return;
    Disable();
    hw->dmacon = d->ring.channels == 4 ? DMAF_AUDIO : DMAF_AUD0 | DMAF_AUD1;
    hw->intena = INTF_AUD0;
    hw->intreq = our_ints(d);
    for (c = 0; c < d->ring.channels; c++)
        hw->aud[c].ac_vol = 0;
    SetIntVector(INTB_AUD0, d->old_irq);
    Enable();
    d->dma = 0;
}

/* ---- audio.device -------------------------------------------------------- */

static void ask(struct ari_driver *d, int wait)
{
    struct IOAudio *a = d->aio;

    a->ioa_Request.io_Message.mn_Node.ln_Pri = d->precedence;
    a->ioa_Request.io_Command = ADCMD_ALLOCATE;
    a->ioa_Request.io_Flags = wait ? 0 : ADIOF_NOWAIT;
    a->ioa_AllocKey = d->key;
    a->ioa_Data = masks[d->mode == 14];
    a->ioa_Length = 1;
    BeginIO(&a->ioa_Request);
    d->hw = wait ? HW_WAITING : HW_ASKING;
}

static void cancel_ask(struct ari_driver *d)
{
    if (d->hw != HW_ASKING && d->hw != HW_WAITING)
        return;
    if (!CheckIO(&d->aio->ioa_Request))
        AbortIO(&d->aio->ioa_Request);
    WaitIO(&d->aio->ioa_Request);
    /* An allocation that completed before the abort is freed again. */
    if (!d->aio->ioa_Request.io_Error && d->aio->ioa_Request.io_Unit) {
        d->aio->ioa_Request.io_Command = ADCMD_FREE;
        DoIO(&d->aio->ioa_Request);
    }
    d->hw = HW_FREE;
}

/* The channels are ours: lock them and get the ring ready. Paula starts
 * once the mixer has filled the blocks ahead (commit). */
static void got_channels(struct ari_driver *d)
{
    d->key = d->aio->ioa_AllocKey;
    *d->lock = *d->aio;
    d->lock->ioa_Request.io_Command = ADCMD_LOCK;
    d->lock->ioa_Request.io_Flags = 0;
    BeginIO(&d->lock->ioa_Request);
    d->lock_out = 1;
    d->ring.wr = d->ring.rd = 0;
    d->ring.wr_slot = d->ring.rd_slot = 0;
    d->taken = 0;
    d->hw = HW_HELD;
}

static void free_channels(struct ari_driver *d)
{
    dma_stop(d);
    if (d->hw != HW_HELD)
        return;
    d->aio->ioa_Request.io_Command = ADCMD_FREE;
    d->aio->ioa_Request.io_Flags = 0;
    DoIO(&d->aio->ioa_Request);
    if (d->lock_out) {
        if (!CheckIO(&d->lock->ioa_Request))
            AbortIO(&d->lock->ioa_Request);
        WaitIO(&d->lock->ioa_Request);
        d->lock_out = 0;
    }
    d->hw = HW_FREE;
    d->next_us = server_now_us();
}

/* Act on audio.device's replies, the stream count and the hold time. */
static void poll(struct ari_driver *d)
{
    if (d->hw == HW_HELD && d->lock_out && CheckIO(&d->lock->ioa_Request)) {
        /* Taken: stop at once, since the other program waits until we free. */
        WaitIO(&d->lock->ioa_Request);
        d->lock_out = 0;
        free_channels(d);
        d->taken = 1;
        if (d->streams)
            ask(d, 1);
    }
    if ((d->hw == HW_ASKING || d->hw == HW_WAITING) && CheckIO(&d->aio->ioa_Request)) {
        int waited = d->hw == HW_WAITING;

        WaitIO(&d->aio->ioa_Request);
        if (!d->aio->ioa_Request.io_Error)
            got_channels(d);
        else if (!waited)
            ask(d, 1);          /* held by someone with a higher precedence */
        else
            d->hw = HW_FREE;    /* aborted */
    }
    if (d->released)
        return;
    if (d->streams) {
        d->idle_since = 0;
        if (d->hw == HW_FREE)
            ask(d, 0);
    } else if (d->hw == HW_WAITING) {
        cancel_ask(d);
    } else if (d->hw == HW_HELD) {
        ULONG now = server_now_us();

        if (!d->idle_since)
            d->idle_since = now | 1;
        else if (now - d->idle_since >= server_hold_s * 1000000)
            free_channels(d);
    }
}

/* ---- the driver --------------------------------------------------------- */

static void free_all(struct ari_driver *d)
{
    UWORD c;

    if (d->audio_open)
        CloseDevice(&d->aio->ioa_Request);
    if (d->lock)
        DeleteIORequest((struct IORequest *)d->lock);
    if (d->aio)
        DeleteIORequest((struct IORequest *)d->aio);
    if (d->port) {
        server_extra_sigs &= ~(1UL << d->port->mp_SigBit);
        DeleteMsgPort(d->port);
    }
    if (d->chip)
        FreeMem(d->chip, d->chip_size);
    for (c = 0; c < 4; c++)
        if (d->discard[c])
            FreeVec(d->discard[c]);
    FreeVec(d);
}

static uint32_t paula_open(struct ari_driver **out, const struct ari_output_request *req,
                           struct ari_output_info *info)
{
    const struct paula_config *cfg = &server_paula;
    struct ari_driver *d;
    ULONG clock = server_eclock_freq() * 5, ms = req->quantum_ms ? req->quantum_ms : 10;
    UWORD s, c, n;

    if (open_once) {
        strcpy(info->reason, "there is only one Paula");
        return ARI_DRV_REFUSED;
    }
    if (cfg->mode != 8 && cfg->mode != 14) {
        strcpy(info->reason, "MODE must be 8 or 14");
        return ARI_DRV_REFUSED;
    }
    if (cfg->ahead < 1 || cfg->ahead > MAX_AHEAD) {
        strcpy(info->reason, "AHEAD must be 1-" STR(ARI_AHEAD_MAX) " blocks");
        return ARI_DRV_REFUSED;
    }
    if (ms < ARI_QUANTUM_MIN_MS || ms > ARI_QUANTUM_DEV_MAX_MS) {
        strcpy(info->reason, "quantum out of range (" STR(ARI_QUANTUM_MIN_MS) "-"
               STR(ARI_QUANTUM_DEV_MAX_MS) " ms)");
        return ARI_DRV_REFUSED;
    }
    if (req->rate < ARI_RATE_MIN || req->rate > ARI_RATE_MAX) {
        strcpy(info->reason, "rate out of range");
        return ARI_DRV_REFUSED;
    }
    if (cfg->precedence < -128 || cfg->precedence > 127) {
        strcpy(info->reason, "PRECEDENCE must be -128 to 127");
        return ARI_DRV_REFUSED;
    }
    d = AllocVec(sizeof(*d), MEMF_PUBLIC | MEMF_CLEAR);
    if (!d) {
        strcpy(info->reason, "out of memory");
        return ARI_DRV_FAILED;
    }
    d->mode = (UBYTE)cfg->mode;
    d->ahead = cfg->ahead;
    d->precedence = (BYTE)cfg->precedence;
    d->period = (UWORD)ari_paula_period(clock, req->rate, ARI_PAULA_PERIOD_MIN, &d->rate);
    /* Whole longwords per channel: Paula counts words, CopyMem likes longs. */
    d->quantum = d->rate * ms / 1000 & ~3UL;
    if (d->quantum < 16) {
        FreeVec(d);
        strcpy(info->reason, "quantum too short for this rate");
        return ARI_DRV_REFUSED;
    }
    d->quantum_us = (ULONG)((uint64_t)d->quantum * 1000000 / d->rate);
    n = d->mode == 14 ? 4 : 2;
    d->ring.channels = n;
    d->ring.slots = (UWORD)(d->ahead + 2);
    d->ring.wake = req->wake;
    d->ring.wake_data = req->wake_data;
    d->irq.is_Node.ln_Type = NT_INTERRUPT;
    d->irq.is_Node.ln_Name = (char *)"ARI Paula";
    d->irq.is_Data = &d->ring;
    d->irq.is_Code = (void (*)(void))paula_irq;

    d->chip_size = (d->ring.slots * n + 1) * d->quantum;
    d->chip = AllocMem(d->chip_size, MEMF_CHIP | MEMF_CLEAR);
    for (c = 0; c < n; c++)
        d->discard[c] = AllocVec(d->quantum, MEMF_PUBLIC);
    d->port = CreateMsgPort();
    if (d->port) {
        d->aio = (struct IOAudio *)CreateIORequest(d->port, sizeof(*d->aio));
        d->lock = (struct IOAudio *)CreateIORequest(d->port, sizeof(*d->lock));
    }
    for (c = 0; c < n; c++)
        if (!d->discard[c])
            break;
    if (!d->chip || c < n || !d->aio || !d->lock) {
        free_all(d);
        strcpy(info->reason, "out of memory");
        return ARI_DRV_FAILED;
    }
    for (s = 0; s < d->ring.slots; s++)
        for (c = 0; c < n; c++)
            d->ring.slot[s][c] = d->chip + (s * n + c) * d->quantum;
    d->ring.silence = d->chip + d->ring.slots * n * d->quantum;

    /* Open without allocating: channels are asked for when a stream plays. */
    d->aio->ioa_Length = 0;
    if (OpenDevice((STRPTR)AUDIONAME, 0, &d->aio->ioa_Request, 0)) {
        free_all(d);
        strcpy(info->reason, "cannot open audio.device");
        return ARI_DRV_FAILED;
    }
    d->audio_open = 1;
    open_once = 1;
    server_extra_sigs |= 1UL << d->port->mp_SigBit;
    d->hw = HW_FREE;

    info->rate = d->rate;
    info->quantum = d->quantum;
    info->latency_us = (d->ahead + 1) * d->quantum_us;
    info->layout = d->mode == 14 ? ARI_OUT_PAULA14 : ARI_OUT_S8_SPLIT;
    *out = d;
    return ARI_DRV_ACTIVE;
}

static void paula_close(struct ari_driver *d)
{
    cancel_ask(d);
    free_channels(d);
    free_all(d);
    open_once = 0;
}

static int32_t paula_start(struct ari_driver *d)
{
    d->next_us = server_now_us();
    return 0;
}

static void paula_stop(struct ari_driver *d)
{
    cancel_ask(d);
    free_channels(d);
}

/* Planes in the mixer's order (driver.h) from Paula's channel order. */
static void planes(struct ari_out_block *blk, UBYTE *const *ch, UWORD n)
{
    if (n == 4) {
        blk->plane[0] = ch[0];  /* left coarse */
        blk->plane[1] = ch[3];  /* left fine */
        blk->plane[2] = ch[1];  /* right coarse */
        blk->plane[3] = ch[2];  /* right fine */
    } else {
        blk->plane[0] = ch[0];
        blk->plane[1] = ch[1];
        blk->plane[2] = blk->plane[3] = NULL;
    }
}

static int32_t paula_get_block(struct ari_driver *d, struct ari_out_block *blk)
{
    poll(d);
    blk->frames = d->quantum;
    if (d->hw == HW_HELD) {
        if ((UWORD)(d->ring.wr - d->ring.rd) >= d->ahead)
            return 0;
        planes(blk, d->ring.slot[d->ring.wr_slot], d->ring.channels);
        return 1;
    } else {
        ULONG now = server_now_us();
        LONG late = (LONG)(now - d->next_us);

        if (late < 0)
            return 0;
        if (late > (LONG)(4 * d->quantum_us))
            d->next_us = now;
        d->next_us += d->quantum_us;
        planes(blk, (UBYTE *const *)d->discard, d->ring.channels);
        return 1;
    }
}

static void paula_commit(struct ari_driver *d)
{
    if (d->hw != HW_HELD)
        return;
    if (++d->ring.wr_slot == d->ring.slots)
        d->ring.wr_slot = 0;
    d->ring.wr++;
    if (!d->dma && (UWORD)(d->ring.wr - d->ring.rd) >= d->ahead)
        dma_start(d);
}

static uint32_t paula_latency_us(struct ari_driver *d)
{
    if (d->hw != HW_HELD)
        return (d->ahead + 1) * d->quantum_us;
    return ((UWORD)(d->ring.wr - d->ring.rd) + 1) * d->quantum_us;
}

static uint32_t paula_control(struct ari_driver *d, uint32_t request, uint32_t value,
                              char reason[64])
{
    switch (request) {
    case ARI_DRVC_UNDERRUNS:
        return d->ring.underruns;
    case ARI_DRVC_STATE:
        if (d->hw == HW_HELD) {
            if (reason)
                reason[0] = 0;
            return ARI_DRV_ACTIVE;
        }
        if (d->released) {
            if (reason)
                strcpy(reason, "Paula released (ARIA_Release)");
            return ARI_DRV_RELEASED;
        }
        if (d->hw == HW_WAITING) {
            if (reason)
                strcpy(reason, "Paula is in use by another program");
            return ARI_DRV_TAKEN;
        }
        if (reason)
            strcpy(reason, d->hw == HW_ASKING ? "asking audio.device for Paula"
                           : d->taken ? "Paula was taken by another program while idle"
                           : "Paula freed while idle");
        return ARI_DRV_STANDBY;
    case ARI_DRVC_STREAMS:
        d->streams = value;
        poll(d);
        return 0;
    case ARI_DRVC_RELEASE:
        d->released = value != 0;
        if (d->released) {
            cancel_ask(d);
            free_channels(d);
        }
        poll(d);
        return 1;
    default:
        return 0;
    }
}

const struct ari_driver_ops out_paula_ops = {
    ARI_DRIVER_VERSION, sizeof(struct ari_driver_ops), "paula",
    paula_open, paula_close, paula_start, paula_stop, paula_get_block, paula_commit,
    paula_latency_us, paula_control
};
