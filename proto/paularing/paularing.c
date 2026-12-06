/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* paularing: Phase 0 Paula output prototype (throwaway).
 *
 * A mix task mixes ahead into a ring in fast RAM; Paula's AUD0 interrupt only
 * copies the next block into the idle chip-RAM buffer. The task is woken by
 * the interrupt each block and keeps AHEAD blocks mixed.
 *
 *   paularing MODE PERIOD BLOCK_MS AHEAD LOADSTREAMS FORBID_MS SECS
 *
 *   MODE         8 (8-bit stereo, channels 0/1) or 14 (14-bit stereo, all four).
 *                Paula wires channels 0 and 3 to the left output, 1 and 2 to
 *                the right.
 *   PERIOD       Paula period; the true rate is the colour clock / PERIOD
 *   BLOCK_MS     block (and mix quantum) length, 1..100
 *   AHEAD        blocks kept mixed ahead in the ring (1..7)
 *   LOADSTREAMS  extra 16-bit stereo 44.1 kHz noise streams, resampled and
 *                mixed at gain 0: full mixing cost, no output (0..4)
 *   FORBID_MS    if non-zero, a task at priority 0 Forbid()s for this long,
 *                then sleeps 100 ms, repeatedly
 *   SECS         run time, 1..60; refused if the run would exceed 60000
 *                blocks (16-bit block numbers)
 *
 * The audible content is a 1 kHz sine. Reports underruns, latency from a
 * block being mixed to it starting to play, and time spent in the interrupt. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <devices/audio.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <exec/interrupts.h>
#include <exec/memory.h>
#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include <hardware/intbits.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include <ari/core/mix.h>

struct Device *TimerBase;

static volatile struct Custom *const hw = (volatile struct Custom *)0xdff000;

#define RING_SLOTS 8
#define HISTORY 4096
#define MAX_LOAD 4

/* Shared between the mix task and the interrupt. */
struct state {
    struct Task *task;
    ULONG sigmask;
    int channels;                       /* Paula channels in use: 2 or 4 */
    ULONG block;                        /* bytes per channel per block */
    BYTE *ring[RING_SLOTS][4];          /* fast RAM, per channel */
    BYTE *chip[2][4];                   /* chip RAM double buffer, per channel */
    volatile UWORD wr, rd;              /* ring indices; wr by task, rd by irq */
    UWORD next_chip;                    /* chip buffer the irq fills next */
    LONG playing_seq;                   /* block queued into Paula, -1 if none */
    volatile ULONG underruns;
    volatile ULONG irqs;
    ULONG irq_ticks_max, irq_ticks_sum;
    ULONG mix_t[HISTORY];               /* E-clock low word when block was mixed */
    ULONG play_t[HISTORY];              /* E-clock low word when it began playing */
};

static struct state st;
static volatile int stop_forbidder;
static ULONG forbid_ms;
static ULONG efreq;

static ULONG eclock(void)
{
    struct EClockVal ev;

    ReadEClock(&ev);
    return ev.ev_lo;
}

/* AUD0 interrupt: Paula has just started the block queued last time, so
 * queue the next one into the other chip buffer. */
static void audio_irq(register struct state *s __asm("a1"))
{
    ULONG t0 = eclock(), dt;
    UWORD buf = s->next_chip;
    int c;

    hw->intreq = INTF_AUD0;
    s->irqs++;

    if (s->playing_seq >= 0)
        s->play_t[s->playing_seq % HISTORY] = t0 | 1;  /* 0 means not played */

    if (s->wr != s->rd) {
        UWORD slot = s->rd % RING_SLOTS;

        for (c = 0; c < s->channels; c++)
            CopyMemQuick(s->ring[slot][c], s->chip[buf][c], s->block);
        s->playing_seq = s->rd;
        s->rd++;
    } else {
        for (c = 0; c < s->channels; c++)
            memset(s->chip[buf][c], 0, s->block);
        s->playing_seq = -1;
        s->underruns++;
    }
    for (c = 0; c < s->channels; c++)
        hw->aud[c].ac_ptr = (UWORD *)s->chip[buf][c];
    s->next_chip = buf ^ 1;

    Signal(s->task, s->sigmask);

    dt = eclock() - t0;
    s->irq_ticks_sum += dt;
    if (dt > s->irq_ticks_max)
        s->irq_ticks_max = dt;
}

static struct Interrupt irq = {
    { NULL, NULL, NT_INTERRUPT, 0, (char *)"ari paularing" },
    &st,
    (void (*)(void))audio_irq,
};

/* Takes the CPU away from the mix task for forbid_ms, then sleeps 100 ms. */
static void forbidder(void)
{
    while (!stop_forbidder) {
        ULONG t0 = eclock(), ticks = forbid_ms * efreq / 1000;

        Forbid();
        while (eclock() - t0 < ticks)
            ;
        Permit();
        Delay(5);
    }
    /* Stay in Forbid() until this task is gone, so main() cannot exit and
     * unload the code this task is still running. */
    Forbid();
    stop_forbidder = 2;
}

static void fill_noise(void *buf, ULONG bytes, ULONG seed)
{
    UBYTE *p = buf;
    ULONG i;

    for (i = 0; i < bytes; i++) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = (UBYTE)(seed >> 24);
    }
}

/* Mixer state, set up in main(). */
static int g_mode, g_ahead, g_nload;
static ULONG g_frames, g_sine_frames;
static int32_t *g_acc;
static struct ari_mix_src g_sine, g_load[MAX_LOAD];

/* Mix blocks until AHEAD are waiting in the ring. */
static void mix_fill(void)
{
    int i;

    while ((UWORD)(st.wr - st.rd) < (UWORD)g_ahead) {
        UWORD slot = st.wr % RING_SLOTS;

        memset(g_acc, 0, g_frames * 2 * sizeof(int32_t));
        if ((g_sine.pos >> 16) >= g_sine_frames)
            g_sine.pos -= g_sine_frames << 16;
        ari_mix_s16_stereo(g_acc, &g_sine, g_frames);
        for (i = 0; i < g_nload; i++) {
            if ((g_load[i].pos >> 16) + ari_mix_frames_needed(&g_load[i], g_frames) + 1 > 44100)
                g_load[i].pos &= 0xffff;
            ari_mix_s16_stereo_linear(g_acc, &g_load[i], g_frames);
        }
        /* Channels 0 and 3 are left, 1 and 2 right. */
        if (g_mode == 14)
            ari_out_paula14(st.ring[slot][0], st.ring[slot][3],
                            st.ring[slot][1], st.ring[slot][2], g_acc, g_frames);
        else
            ari_out_s8(st.ring[slot][0], st.ring[slot][1], g_acc, g_frames, NULL);

        st.mix_t[st.wr % HISTORY] = eclock();
        st.wr++;
    }
}

/* Quarter wave of a sine, amplitude 16000, 64 steps per quarter. */
static const int16_t quarter_sine[65] = {
    0, 393, 785, 1177, 1568, 1959, 2348, 2735, 3121, 3506, 3888, 4267, 4645,
    5019, 5390, 5758, 6123, 6484, 6841, 7194, 7542, 7886, 8226, 8560, 8889,
    9213, 9531, 9844, 10150, 10451, 10745, 11033, 11314, 11588, 11855, 12115,
    12368, 12614, 12851, 13081, 13304, 13518, 13724, 13921, 14111, 14292,
    14464, 14627, 14782, 14928, 15065, 15192, 15311, 15420, 15521, 15611,
    15693, 15764, 15827, 15880, 15923, 15957, 15981, 15995, 16000,
};

/* Sine at an 8-bit phase (256 steps per cycle). */
static int16_t sine8(unsigned phase)
{
    unsigned q = phase & 63;

    switch (phase >> 6 & 3) {
    case 0:  return quarter_sine[q];
    case 1:  return quarter_sine[64 - q];
    case 2:  return (int16_t)-quarter_sine[q];
    default: return (int16_t)-quarter_sine[64 - q];
    }
}

static void free_buffers(void)
{
    int i, c;

    for (i = 0; i < RING_SLOTS; i++)
        for (c = 0; c < 4; c++)
            if (st.ring[i][c])
                FreeMem(st.ring[i][c], st.block);
    for (i = 0; i < 2; i++)
        for (c = 0; c < 4; c++)
            if (st.chip[i][c])
                FreeMem(st.chip[i][c], st.block);
}

int main(int argc, char **argv)
{
    struct MsgPort *port;
    struct IOAudio *aio = NULL, *lock = NULL;
    struct timerequest *treq;
    struct Interrupt *old_irq;
    struct EClockVal ev;
    static UBYTE all[] = { 15 };
    int mode, ahead, nload, c, i;
    ULONG period, block_ms, secs, clock, rate, frames;
    int16_t *sine, *noise[MAX_LOAD];
    ULONG sine_frames, phase, step;
    UWORD seq_first, first;
    BYTE sigbit = -1, old_pri = 0;
    int pri_set = 0;
    ULONG t_start, t_stop, reloads;     /* E-clock low words */
    int timer_open = 0, audio_open = 0, rc = 20;
    ULONG portsig;
    LONG lat_min = 0x7fffffff, lat_max = 0;
    unsigned long long lat_sum = 0;
    ULONG lat_n = 0;
    struct Process *fproc = NULL;

    if (argc < 8) {
        printf("usage: paularing MODE PERIOD BLOCK_MS AHEAD LOADSTREAMS FORBID_MS SECS\n");
        return 20;
    }
    mode = atoi(argv[1]);
    period = (ULONG)atol(argv[2]);
    block_ms = (ULONG)atol(argv[3]);
    ahead = atoi(argv[4]);
    nload = atoi(argv[5]);
    forbid_ms = (ULONG)atol(argv[6]);
    secs = (ULONG)atol(argv[7]);
    if (ahead < 1 || ahead >= RING_SLOTS || nload < 0 || nload > MAX_LOAD ||
        (mode != 8 && mode != 14) || block_ms < 1 || block_ms > 100 ||
        period < 124 || period > 65535 || secs < 1 || secs > 60 ||
        forbid_ms > 1000) {
        printf("paularing: argument out of range\n");
        return 20;
    }

    port = CreateMsgPort();
    treq = (struct timerequest *)CreateIORequest(port, sizeof(*treq));
    if (!port || !treq || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &treq->tr_node, 0))
        goto done;
    timer_open = 1;
    portsig = 1UL << port->mp_SigBit;
    TimerBase = treq->tr_node.io_Device;
    efreq = ReadEClock(&ev);

    /* Colour clock = 5 x E clock (3546895 Hz PAL, 3579545 NTSC). */
    clock = efreq * 5;
    rate = (clock + period / 2) / period;
    frames = rate * block_ms / 1000 & ~3UL;    /* whole longwords per channel */
    if (frames < 4 || (unsigned long long)secs * rate / frames > 60000) {
        printf("paularing: block too short for this run time\n");
        goto done;
    }

    st.task = FindTask(NULL);
    st.channels = mode == 14 ? 4 : 2;
    st.block = frames;
    st.playing_seq = -1;

    /* Ring, chip buffers, mixer state. malloc'd memory is freed by libnix at
     * exit; AllocMem'd buffers are freed by free_buffers(). */
    for (i = 0; i < RING_SLOTS; i++)
        for (c = 0; c < st.channels; c++)
            st.ring[i][c] = AllocMem(frames, MEMF_PUBLIC | MEMF_CLEAR);
    for (i = 0; i < 2; i++)
        for (c = 0; c < st.channels; c++)
            st.chip[i][c] = AllocMem(frames, MEMF_CHIP | MEMF_CLEAR);
    g_acc = malloc(frames * 2 * sizeof(int32_t));
    sine_frames = rate;
    sine = malloc((sine_frames + frames) * 4);
    for (i = 0; i < nload; i++)
        noise[i] = malloc(44100 * 4);
    for (i = 0; i < RING_SLOTS; i++)
        for (c = 0; c < st.channels; c++)
            if (!st.ring[i][c] || (i < 2 && !st.chip[i][c]))
                goto nomem;
    if (!g_acc || !sine)
        goto nomem;
    for (i = 0; i < nload; i++)
        if (!noise[i])
            goto nomem;

    /* 1 kHz sine with (to within a fraction of a phase step) a whole number
     * of cycles in sine_frames, plus one block
     * of overrun so a direct mix can read past the end before wrapping. */
    step = (ULONG)((1000ULL << 32) / sine_frames);
    for (phase = 0, i = 0; i < (int)(sine_frames + frames); i++, phase += step)
        sine[2 * i] = sine[2 * i + 1] = sine8(phase >> 24);
    g_sine.data = sine;
    g_sine.pos = 0;
    g_sine.step = 0;
    g_sine.gain_l = g_sine.gain_r = ARI_GAIN_UNITY;

    for (i = 0; i < nload; i++) {
        fill_noise(noise[i], 44100 * 4, 200 + i);
        g_load[i].data = noise[i];
        g_load[i].pos = 0;
        g_load[i].step = (ULONG)((44100ULL << 16) / rate);
        g_load[i].gain_l = g_load[i].gain_r = 0;    /* CPU load only, silent */
    }

    /* Allocate all four channels at precedence -90 and keep a lock out. */
    aio = (struct IOAudio *)CreateIORequest(port, sizeof(*aio));
    lock = (struct IOAudio *)CreateIORequest(port, sizeof(*lock));
    sigbit = AllocSignal(-1);
    if (!aio || !lock || sigbit < 0)
        goto nomem;
    aio->ioa_Request.io_Message.mn_Node.ln_Pri = -90;
    aio->ioa_Data = all;
    aio->ioa_Length = sizeof(all);
    if (OpenDevice((CONST_STRPTR)AUDIONAME, 0, &aio->ioa_Request, 0)) {
        printf("paularing: cannot allocate Paula\n");
        goto done;
    }
    audio_open = 1;
    *lock = *aio;
    lock->ioa_Request.io_Command = ADCMD_LOCK;
    lock->ioa_Request.io_Flags = 0;
    BeginIO(&lock->ioa_Request);

    st.sigmask = 1UL << sigbit;

    if (forbid_ms) {
        fproc = CreateNewProcTags(NP_Entry, (ULONG)forbidder, NP_Name, (ULONG)"ari forbidder",
                                  NP_Priority, 0, TAG_END);
        if (!fproc) {
            printf("paularing: cannot start the Forbid() task\n");
            goto done;
        }
    }

    /* The CLI runs us on its own process: put its priority back at the end. */
    old_pri = SetTaskPri(st.task, 10);
    pri_set = 1;

    /* Fill the ring before Paula starts, so the first block is not an underrun. */
    g_mode = mode;
    g_ahead = ahead;
    g_nload = nload;
    g_frames = frames;
    g_sine_frames = sine_frames;
    mix_fill();

    /* Start Paula: both chip buffers silent, buffer 0 first. */
    Disable();
    old_irq = SetIntVector(INTB_AUD0, &irq);
    hw->intena = INTF_AUD0 | INTF_AUD1 | INTF_AUD2 | INTF_AUD3;
    hw->intreq = INTF_AUD0 | INTF_AUD1 | INTF_AUD2 | INTF_AUD3;
    for (c = 0; c < 4; c++) {
        hw->aud[c].ac_ptr = (UWORD *)st.chip[0][c < st.channels ? c : 0];
        hw->aud[c].ac_len = (UWORD)(frames / 2);
        hw->aud[c].ac_per = (UWORD)period;
        hw->aud[c].ac_vol = 0;
    }
    if (mode == 14) {
        hw->aud[0].ac_vol = 64;     /* left, coarse */
        hw->aud[1].ac_vol = 64;     /* right, coarse */
        hw->aud[2].ac_vol = 1;      /* right, fine */
        hw->aud[3].ac_vol = 1;      /* left, fine */
    } else {
        hw->aud[0].ac_vol = 64;
        hw->aud[1].ac_vol = 64;
    }
    st.next_chip = 1;
    hw->intena = INTF_SETCLR | INTF_AUD0;
    hw->dmacon = DMAF_SETCLR | (mode == 14 ? DMAF_AUDIO : (DMAF_AUD0 | DMAF_AUD1));
    Enable();

    seq_first = st.wr;
    t_start = eclock();

    /* Run time is a timer request on the same port as the lock, so either
     * ends the loop even if Paula's interrupts stop. */
    treq->tr_node.io_Command = TR_ADDREQUEST;
    treq->tr_time.tv_secs = secs;
    treq->tr_time.tv_micro = 0;
    SendIO(&treq->tr_node);

    /* Mix task: keep AHEAD blocks mixed. */
    while (!CheckIO(&treq->tr_node) && !CheckIO(&lock->ioa_Request)) {
        mix_fill();
        Wait(st.sigmask | portsig);
    }
    if (!CheckIO(&treq->tr_node))
        AbortIO(&treq->tr_node);
    WaitIO(&treq->tr_node);
    t_stop = eclock();

    /* Stop Paula and put audio.device's interrupt back, with no AUD0 request
     * left pending for its handler to misread. */
    Disable();
    hw->dmacon = DMAF_AUDIO;
    hw->intena = INTF_AUD0;
    hw->intreq = INTF_AUD0 | INTF_AUD1 | INTF_AUD2 | INTF_AUD3;
    SetIntVector(INTB_AUD0, old_irq);
    Enable();
    SetTaskPri(st.task, old_pri);
    pri_set = 0;

    if (fproc) {
        stop_forbidder = 1;
        while (stop_forbidder != 2)
            Delay(1);
        fproc = NULL;
    }

    /* Latency per block: start of playback minus end of its mix. Skip the
     * first few blocks while the ring fills, and anything older than the
     * history kept, less the slots the mix task has already reused for blocks
     * ahead of rd. The last block read may not have started playing. */
    first = (UWORD)(seq_first + 8);
    if ((UWORD)(st.rd - seq_first) <= 9)
        first = st.rd;                          /* too short: no statistics */
    else if ((UWORD)(st.rd - first) > HISTORY - RING_SLOTS)
        first = (UWORD)(st.rd - (HISTORY - RING_SLOTS));
    for (; (UWORD)(st.rd - first) > 1; first++) {
        UWORD h = first % HISTORY;
        LONG d = (LONG)(st.play_t[h] - st.mix_t[h]);

        if (st.play_t[h] == 0)
            continue;
        if (d < lat_min)
            lat_min = d;
        if (d > lat_max)
            lat_max = d;
        lat_sum += (ULONG)d;
        lat_n++;
    }

    printf("mode %d-bit, period %lu (%lu Hz), block %lu frames (%lu.%lu ms), ahead %d, "
           "load %d, forbid %lu ms, %lu s\n",
           mode, (unsigned long)period, (unsigned long)rate, (unsigned long)frames,
           (unsigned long)(frames * 1000 / rate), (unsigned long)(frames * 10000 / rate % 10),
           ahead, nload, (unsigned long)forbid_ms, (unsigned long)secs);
    printf("  stolen: %s\n", CheckIO(&lock->ioa_Request) ? "yes" : "no");
    /* An interrupt held off for a whole block merges two Paula reloads into
     * one handler call, and Paula replays a block. Count reloads by time. */
    reloads = (ULONG)((unsigned long long)(t_stop - t_start) * rate / ((unsigned long long)frames * efreq));
    printf("  interrupts %lu, underruns %lu, reloads by time %lu\n", (unsigned long)st.irqs,
           (unsigned long)st.underruns, (unsigned long)reloads);
    if (lat_n)
        printf("  mix-to-play latency ms: min %lu, avg %lu, max %lu (%lu blocks)\n",
               (unsigned long)(lat_min * 1000 / efreq),
               (unsigned long)(lat_sum * 1000 / efreq / lat_n),
               (unsigned long)(lat_max * 1000 / efreq), (unsigned long)lat_n);
    printf("  interrupt us: avg %lu, max %lu\n",
           (unsigned long)(st.irqs ? (unsigned long long)st.irq_ticks_sum * 1000000 / efreq / st.irqs : 0),
           (unsigned long)((unsigned long long)st.irq_ticks_max * 1000000 / efreq));

    rc = 0;
    goto done;

nomem:
    printf("paularing: out of memory or signals\n");
done:
    if (fproc) {
        stop_forbidder = 1;
        while (stop_forbidder != 2)
            Delay(1);
    }
    if (pri_set)
        SetTaskPri(st.task, old_pri);
    if (audio_open) {
        if (!CheckIO(&lock->ioa_Request))
            AbortIO(&lock->ioa_Request);
        WaitIO(&lock->ioa_Request);
        CloseDevice(&aio->ioa_Request);
    }
    if (sigbit >= 0)
        FreeSignal(sigbit);
    DeleteIORequest((struct IORequest *)lock);
    DeleteIORequest((struct IORequest *)aio);
    if (timer_open)
        CloseDevice(&treq->tr_node);
    DeleteIORequest((struct IORequest *)treq);
    DeleteMsgPort(port);
    free_buffers();
    return rc;
}
