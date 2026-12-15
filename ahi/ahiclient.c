/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * An AHI program with a known signal, for testing ari.audio
 * (scripts/ahiaudiotest, docs/phase4.md).
 *
 *   ahiclient info MODEID
 *       Print what AHI_GetAudioAttrs() says of MODEID (hex).
 *   ahiclient play MODEID FREQ SECS SEED
 *       Low-level: AHI_AllocAudio() on MODEID (hex; 0 for the music unit's
 *       mode) mixing at FREQ, one channel looping the signal at full volume,
 *       centre pan, for SECS seconds.
 *   ahiclient dev UNIT FREQ SECS SEED
 *       Device: CMD_WRITE of the signal to ahi.device unit UNIT, as 16-bit
 *       mono at FREQ, SECS times.
 *   ahiclient devmix UNIT FREQ SEEDA SEEDB
 *       Device: two one-second writes at once (not linked), so they play
 *       together.
 *   ahiclient devstop UNIT FREQ SEEDA SEEDB
 *       The same two writes sent between CMD_STOP and CMD_START: they begin
 *       together, when the START comes.
 *   ahiclient devabort UNIT FREQ SECS SEED
 *       Device: a write of SECS seconds, aborted after one, and what the
 *       device says of it.
 *   ahiclient devquery UNIT
 *       Device: NSCMD_DEVICEQUERY.
 *   ahiclient mark MODEID FREQ COUNT
 *   ahiclient devmark UNIT FREQ COUNT
 *       Latency: COUNT times, half a second apart, start a 20 ms burst
 *       (low-level: AHI_SetSound(); device: CMD_WRITE to an idle unit) and
 *       in the same instant a mark on Paula channel 3 (bench/mark.h), as
 *       bench/latprobe does.
 *
 * The signal is one second at FREQ: a sine of 441 x SEED Hz at 5000 plus
 * noise of up to 3000 from SEED, so that it lines up with another capture
 * of it at one place only within the second, and two programs with
 * different seeds do not cancel.
 *
 * Pure tones, for comparing ARI's ahi.device with stock AHI
 * (scripts/ahicompare, docs/phase6.md). A tone sound is one second at
 * SFREQ of a sine of TONE Hz (an integer, so the loop is seamless) at the
 * peak AMP (16-bit units; 8-bit types are scaled down), TYPE being the
 * AHIST_ sample type (0 M8S, 1 M16S, 2 S8S, 3 S16S); for a stereo type
 * TONE is L/R, two tones. VOL and PAN are hex Fixed, and may be two
 * values "A,B": odd channels then get B.
 *
 *   ahiclient tone MODEID MIXFREQ CHANS ACTIVE VOL PAN TYPE SFREQ TONE AMP SECS
 *       Low-level: CHANS channels allocated, the first ACTIVE of them
 *       playing the tone (started in one instant) at SetFreq SFREQ.
 *   ahiclient seq MODEID MIXFREQ CASE SFREQ
 *       Low-level, one channel, a one-second 997 Hz tone at SFREQ: a
 *       sequence of set calls as a module player makes them, for
 *       comparing the exact frames with stock AHI. CASE: queue (half the
 *       sound, then a quarter queued as its loop), vol (the whole sound
 *       looping, volume halved without AHISF_IMM half a second in), freq
 *       (the same with the frequency raised by half), freqimm (with
 *       AHISF_IMM), retrig (the sound started again, AHISF_IMM, half a
 *       second in), shortloop (a 64-frame loop), loopN (a loop of N
 *       frames), qloopN (half the sound, then a loop of N queued). 2.5
 *       seconds.
 *   ahiclient player MODEID MIXFREQ PLAYERHZ SECS
 *       Low-level, a 997 Hz tone playing: the PlayerFunc at PLAYERHZ
 *       (Fixed) for SECS seconds; how many calls, and their spacing by the
 *       E clock.
 *   ahiclient sfunc MODEID MIXFREQ CASE SECS
 *       Low-level with a SoundFunc, on a one-second sound whose first half
 *       is 1000 Hz and second half 2000 Hz. CASE: loop (a quarter of it
 *       looping), oneshot (the hook queues AHI_NOSOUND), queue (the hook
 *       queues the second half's first quarter, then AHI_NOSOUND),
 *       length0 (offset a half, length 0), mainnosound (AHI_NOSOUND queued
 *       at once from the main task, flags 0), playa (AHI_PlayA with a
 *       loop segment), playa1 (AHI_PlayA one-shot). Prints the hook calls.
 *   ahiclient wtone UNIT TYPE SFREQ TONE AMP VOL PAN SECS LINK
 *       Device: CMD_WRITE of the tone, SECS seconds, as one request
 *       (LINK 0) or SECS linked one-second requests (LINK 1).
 *   ahiclient wtwo UNIT SFREQ TONEA TONEB AMP SECS
 *       Device: two writes at once from one opener, not linked.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/ahi.h>
#include <devices/newstyle.h>
#include <devices/timer.h>
#include <exec/exec.h>
#include <proto/ahi.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <utility/hooks.h>

#include "mark.h"

/* The device's entry points run on this program's stack: the probe build
 * measures them here (docs/stack.md). */
#include <ari/private/stackprobe.h>

#define BURST_LEVEL 16000
#define REG(r, arg) arg __asm(#r)

struct Library *AHIBase;
struct Device *TimerBase;

static WORD *make_signal(ULONG freq, ULONG seed)
{
    WORD *s = AllocVec(freq * 2, MEMF_PUBLIC);
    ULONG i, ph = 0, step = (ULONG)(((unsigned long long)441 * seed << 32) / freq);

    if (!s)
        return NULL;
    /* Integer only: a parabola per half cycle stands in for the sine. */
    for (i = 0; i < freq; i++) {
        LONG x = (LONG)(ph >> 16) - 32768;          /* -32768..32767 over a cycle */
        LONG ax = x < 0 ? -x : x;
        LONG sine = (LONG)(4 * ax * (32768 - ax) / 32768) * (x < 0 ? -1 : 1); /* +-32768 */
        LONG noise;

        seed = seed * 1103515245UL + 12345UL;
        noise = (LONG)((seed >> 16) % 6001) - 3000;
        s[i] = (WORD)(sine * 5000 / 32768 + noise);
        ph += step;
    }
    return s;
}

/* ---- low-level ---------------------------------------------------------- */

static int info(ULONG id)
{
    char name[64] = "", driver[64] = "";
    ULONG realtime = 0, freqs = 0, bits = 0, record = 1;

    BOOL got;

    STACKPROBE("ahiclient", "AHI_GetAudioAttrs",
    got = AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(name), AHIDB_Name, (ULONG)name,
                            AHIDB_Driver, (ULONG)driver, AHIDB_Realtime, (ULONG)&realtime,
                            AHIDB_Frequencies, (ULONG)&freqs, AHIDB_Bits, (ULONG)&bits,
                            AHIDB_Record, (ULONG)&record, TAG_DONE));
    if (!got) {
        printf("ahiclient: no mode %08lx\n", (unsigned long)id);
        return RETURN_FAIL;
    }
    printf("ahiclient: %08lx \"%s\" driver %s realtime %lu record %lu bits %lu rates %lu\n",
           (unsigned long)id, name, driver, (unsigned long)realtime, (unsigned long)record,
           (unsigned long)bits, (unsigned long)freqs);
    return RETURN_OK;
}

static struct AHIAudioCtrl *alloc_lowlevel(ULONG id, ULONG freq, WORD *sound, ULONG frames)
{
    struct AHIAudioCtrl *ac;
    struct AHISampleInfo si;
    ULONG mix = 0, err;

    STACKPROBE("ahiclient", "AHI_AllocAudio",
    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, freq,
                        AHIA_Channels, 1, AHIA_Sounds, 1, TAG_DONE));
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed\n");
        return NULL;
    }
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = sound;
    si.ahisi_Length = frames;
    STACKPROBE("ahiclient", "AHI_LoadSound", err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac));
    if (err == AHIE_OK) {
        STACKPROBE("ahiclient", "AHI_SetVol", AHI_SetVol(0, 0x10000, 0x8000, ac, AHISF_IMM));
        AHI_SetFreq(0, freq, ac, AHISF_IMM);
        STACKPROBE("ahiclient", "AHI_ControlAudio",
                   err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE));
    }
    if (err != AHIE_OK) {
        printf("ahiclient: cannot play (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(ac);
        return NULL;
    }
    AHI_ControlAudio(ac, AHIC_MixFreq_Query, (ULONG)&mix, TAG_DONE);
    printf("ahiclient: playing on %08lx at %lu Hz\n", (unsigned long)id, (unsigned long)mix);
    return ac;
}

static void free_lowlevel(struct AHIAudioCtrl *ac)
{
    AHI_ControlAudio(ac, AHIC_Play, FALSE, TAG_DONE);
    STACKPROBE("ahiclient", "AHI_FreeAudio", AHI_FreeAudio(ac));
}

static APTR make_tone(ULONG type, ULONG rate, ULONG l, ULONG r, LONG amp);
static void sin_init(void);

static int seq_lowlevel(ULONG id, ULONG mix, const char *name, ULONG sfreq)
{
    struct AHIAudioCtrl *ac;
    struct AHISampleInfo si;
    WORD *snd = make_tone(AHIST_M16S, sfreq, 997, 997, 16000);
    ULONG err;

    if (!snd)
        return RETURN_FAIL;
    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, mix,
                        AHIA_Channels, 1, AHIA_Sounds, 1, TAG_DONE);
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed\n");
        FreeVec(snd);
        return RETURN_FAIL;
    }
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = snd;
    si.ahisi_Length = sfreq;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac);
    if (err == AHIE_OK)
        err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE);
    if (err != AHIE_OK) {
        printf("ahiclient: cannot play (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(ac);
        FreeVec(snd);
        return RETURN_FAIL;
    }
    printf("ahiclient: seq %s at %lu into %lu\n", name, (unsigned long)sfreq, (unsigned long)mix);
    Delay(25);
    Forbid();
    AHI_SetVol(0, 0x10000, 0x8000, ac, AHISF_IMM);
    AHI_SetFreq(0, sfreq, ac, AHISF_IMM);
    if (!strcmp(name, "queue")) {
        AHI_SetSound(0, 0, 0, sfreq / 2, ac, AHISF_IMM);
        AHI_SetSound(0, 0, sfreq / 2, sfreq / 4, ac, 0);
    } else if (!strcmp(name, "shortloop")) {
        AHI_SetSound(0, 0, 0, 64, ac, AHISF_IMM);
    } else if (!strncmp(name, "loop", 4)) {
        AHI_SetSound(0, 0, 0, strtoul(name + 4, NULL, 10), ac, AHISF_IMM);
    } else if (!strncmp(name, "qloop", 5)) {
        /* half the sound once, then a loop of the given length queued */
        AHI_SetSound(0, 0, 0, sfreq / 2, ac, AHISF_IMM);
        AHI_SetSound(0, 0, sfreq / 2, strtoul(name + 5, NULL, 10), ac, 0);
    } else {
        AHI_SetSound(0, 0, 0, sfreq, ac, AHISF_IMM);
    }
    Permit();
    Delay(25);
    if (!strcmp(name, "vol"))
        AHI_SetVol(0, 0x8000, 0x8000, ac, 0);
    else if (!strcmp(name, "freq"))
        AHI_SetFreq(0, sfreq * 3 / 2, ac, 0);
    else if (!strcmp(name, "freqimm"))
        AHI_SetFreq(0, sfreq * 3 / 2, ac, AHISF_IMM);
    else if (!strcmp(name, "retrig"))
        AHI_SetSound(0, 0, 0, sfreq, ac, AHISF_IMM);
    Delay(100);
    free_lowlevel(ac);
    FreeVec(snd);
    return RETURN_OK;
}

static int play_lowlevel(ULONG id, ULONG freq, ULONG secs, WORD *sig)
{
    struct AHIAudioCtrl *ac = alloc_lowlevel(id, freq, sig, freq);

    if (!ac)
        return RETURN_FAIL;
    STACKPROBE("ahiclient", "AHI_SetSound", AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM));
    Delay(secs * 50);
    free_lowlevel(ac);
    return RETURN_OK;
}

static int mark_lowlevel(ULONG id, ULONG freq, ULONG count, WORD *level)
{
    struct AHIAudioCtrl *ac = alloc_lowlevel(id, freq, level, freq);
    ULONG i;

    if (!ac)
        return RETURN_FAIL;
    Delay(25);
    for (i = 0; i < count; i++) {
        Disable();                      /* start and mark at one instant */
        AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM);
        mark(1);
        Enable();
        Delay(5);                       /* sound across several mixer passes */
        AHI_SetSound(0, AHI_NOSOUND, 0, 0, ac, AHISF_IMM);
        Delay(5);
        mark(0);
        Delay(15);
    }
    free_lowlevel(ac);
    return RETURN_OK;
}

/* ---- device ------------------------------------------------------------- */

static void write_req(struct AHIRequest *r, WORD *data, ULONG frames, ULONG freq,
                      struct AHIRequest *prev)
{
    r->ahir_Std.io_Command = CMD_WRITE;
    r->ahir_Std.io_Data = data;
    r->ahir_Std.io_Length = frames * 2;
    r->ahir_Std.io_Offset = 0;
    r->ahir_Type = AHIST_M16S;
    r->ahir_Frequency = freq;
    r->ahir_Volume = 0x10000;
    r->ahir_Position = 0x8000;
    r->ahir_Link = prev;
}

static int play_device(struct AHIRequest *io0, ULONG freq, ULONG secs, WORD *sig)
{
    struct AHIRequest *io[2] = { io0, NULL }, *prev = NULL;
    ULONG i;

    io[1] = AllocVec(sizeof(*io[1]), MEMF_PUBLIC);
    if (!io[1])
        return RETURN_FAIL;
    *io[1] = *io0;
    printf("ahiclient: writing to the device at %lu Hz\n", (unsigned long)freq);
    for (i = 0; i < secs; i++) {
        struct AHIRequest *r = io[i & 1];

        if (i >= 2)
            WaitIO((struct IORequest *)r);
        write_req(r, sig, freq, freq, prev);
        STACKPROBE("ahiclient", "CMD_WRITE", SendIO((struct IORequest *)r));
        prev = r;
    }
    for (i = secs > 2 ? secs - 2 : 0; i < secs; i++)
        WaitIO((struct IORequest *)io[i & 1]);
    FreeVec(io[1]);
    return RETURN_OK;
}

/* A command on a copy of the open request: copies share the unit. */
static LONG dev_cmd(const struct AHIRequest *proto, UWORD cmd)
{
    struct AHIRequest *r = AllocVec(sizeof(*r), MEMF_PUBLIC);
    LONG err;

    if (!r)
        return -1;
    *r = *proto;
    r->ahir_Std.io_Command = cmd;
    STACKPROBE("ahiclient", "DoIO", err = DoIO((struct IORequest *)r));
    FreeVec(r);
    return err;
}

/* Two writes that are not linked. */
static int mix_device(struct AHIRequest *io, ULONG freq, WORD *a, WORD *b, int stop)
{
    struct AHIRequest base = *io, *r2 = AllocVec(sizeof(*r2), MEMF_PUBLIC);

    if (!r2)
        return RETURN_FAIL;
    *r2 = base;
    if (stop)
        dev_cmd(&base, CMD_STOP);
    write_req(io, a, freq, freq, NULL);
    write_req(r2, b, freq, freq, NULL);
    SendIO((struct IORequest *)io);
    SendIO((struct IORequest *)r2);
    if (stop) {
        Delay(25);                  /* nothing may have started */
        dev_cmd(&base, CMD_START);
    }
    WaitIO((struct IORequest *)io);
    WaitIO((struct IORequest *)r2);
    printf("ahiclient: both done, errors %ld %ld\n", (long)io->ahir_Std.io_Error,
           (long)r2->ahir_Std.io_Error);
    FreeVec(r2);
    return RETURN_OK;
}

static int abort_device(struct AHIRequest *io, ULONG freq, ULONG secs, WORD *sig)
{
    ULONG i;
    WORD *big = AllocVec(freq * secs * 2, MEMF_PUBLIC);

    if (!big)
        return RETURN_FAIL;
    for (i = 0; i < freq * secs; i++)
        big[i] = sig[i % freq];
    write_req(io, big, freq * secs, freq, NULL);
    SendIO((struct IORequest *)io);
    Delay(50);
    STACKPROBE("ahiclient", "AbortIO", AbortIO((struct IORequest *)io));
    WaitIO((struct IORequest *)io);
    printf("ahiclient: aborted error %ld actual %lu of %lu\n", (long)io->ahir_Std.io_Error,
           (unsigned long)io->ahir_Std.io_Actual, (unsigned long)(freq * secs * 2));
    FreeVec(big);
    return RETURN_OK;
}

static int query_device(struct AHIRequest *io)
{
    struct NSDeviceQueryResult q;
    LONG err;
    const UWORD *c;

    memset(&q, 0, sizeof(q));
    io->ahir_Std.io_Command = NSCMD_DEVICEQUERY;
    io->ahir_Std.io_Data = &q;
    io->ahir_Std.io_Length = sizeof(q);
    STACKPROBE("ahiclient", "NSCMD_DEVICEQUERY", err = DoIO((struct IORequest *)io));
    printf("ahiclient: query error %ld size %lu type %lu commands:", (long)err,
           (unsigned long)q.nsdqr_SizeAvailable, (unsigned long)q.nsdqr_DeviceType);
    for (c = q.nsdqr_SupportedCommands; c && *c; c++)
        printf(" %x", (unsigned)*c);
    printf("\n");
    return err ? RETURN_FAIL : RETURN_OK;
}

static int mark_device(struct AHIRequest *io, ULONG freq, ULONG count, WORD *level)
{
    ULONG i;

    printf("ahiclient: marking writes to the device at %lu Hz\n", (unsigned long)freq);
    for (i = 0; i < count; i++) {
        write_req(io, level, freq / 50, freq, NULL);
        Disable();
        SendIO((struct IORequest *)io);
        mark(1);
        Enable();
        WaitIO((struct IORequest *)io);
        Delay(10);
        mark(0);
        Delay(15);
    }
    return RETURN_OK;
}

/* ---- pure tones (scripts/ahicompare) ------------------------------------- */

/* One cycle of a sine in Q15, 4096 steps, the last entry a copy of the
 * first for interpolation. Filled by the Taylor series in Q30 with 64-bit
 * intermediates: integer only, exact to well below 16 bits. */
static WORD sintab[4097];

static void sin_init(void)
{
    ULONG i;

    for (i = 0; i <= 1024; i++) {
        LONG x = (LONG)(((long long)1686629713 * i) >> 10);     /* i/1024 of pi/2, Q30 */
        long long x2 = ((long long)x * x) >> 30, term = x, sum = x;
        WORD v;
        int k;

        for (k = 1; k <= 6; k++) {
            term = -((term * x2) >> 30) / ((2 * k) * (2 * k + 1));
            sum += term;
        }
        v = (WORD)((sum * 32767 + (1 << 29)) >> 30);
        sintab[i] = v;
        sintab[2048 - i] = v;
        sintab[2048 + i] = -v;
        sintab[4096 - i] = -v;
    }
    sintab[4096] = sintab[0];
}

/* sin of a phase in turns (Q32), Q15, interpolated. */
static LONG sin_q15(ULONG ph)
{
    ULONG i = ph >> 20, f = (ph >> 4) & 0xffff;
    LONG a = sintab[i], b = sintab[i + 1];

    return a + (((b - a) * (LONG)f) >> 16);
}

static ULONG frame_size(ULONG type)
{
    return type == AHIST_M8S ? 1 : type == AHIST_S8S ? 2 : type == AHIST_S16S ? 4 : 2;
}

/* One second at rate of tones l (and r, stereo types) at peak amp. */
static APTR make_tone(ULONG type, ULONG rate, ULONG l, ULONG r, LONG amp)
{
    ULONG fs = frame_size(type), i, phl = 0, phr = 0;
    ULONG sl = (ULONG)(((unsigned long long)l << 32) / rate);
    ULONG sr = (ULONG)(((unsigned long long)r << 32) / rate);
    UBYTE *s = AllocVec(rate * fs, MEMF_PUBLIC);

    if (!s)
        return NULL;
    for (i = 0; i < rate; i++) {
        LONG vl = (sin_q15(phl) * amp) >> 15, vr = (sin_q15(phr) * amp) >> 15;

        switch (type) {
        case AHIST_M8S: ((BYTE *)s)[i] = (BYTE)(vl >> 8); break;
        case AHIST_S8S: ((BYTE *)s)[2 * i] = (BYTE)(vl >> 8); ((BYTE *)s)[2 * i + 1] = (BYTE)(vr >> 8); break;
        case AHIST_S16S: ((WORD *)s)[2 * i] = (WORD)vl; ((WORD *)s)[2 * i + 1] = (WORD)vr; break;
        default: ((WORD *)s)[i] = (WORD)vl; break;
        }
        phl += sl;
        phr += sr;
    }
    return s;
}

/* "L" or "L/R"; r = l when there is one. */
static void parse_pair(const char *s, ULONG *l, ULONG *r)
{
    char *e;

    *l = strtoul(s, &e, 10);
    *r = *e == '/' ? strtoul(e + 1, NULL, 10) : *l;
}

/* Hex Fixed, "A" or "A,B"; b = a when there is one. */
static void parse_fixed2(const char *s, LONG *a, LONG *b)
{
    char *e;

    *a = strtol(s, &e, 16);
    *b = *e == ',' ? strtol(e + 1, NULL, 16) : *a;
}

/* ---- E clock stamps from the hooks ---- */

#define STAMPS 1024

static struct {
    ULONG count, bad_channel, stamps;
    ULONG stamp[STAMPS];
    ULONG efreq;
    struct AHIAudioCtrl *ac;
    int sf_case;
    ULONG half, quarter;
} hk;

static void stamp(void)
{
    struct EClockVal ev;

    hk.count++;
    if (hk.stamps < STAMPS) {
        ReadEClock(&ev);
        hk.stamp[hk.stamps++] = ev.ev_lo;
    }
}

static int open_timer(struct timerequest **trp, struct MsgPort **portp)
{
    struct MsgPort *port = CreateMsgPort();
    struct timerequest *tr = port ? (struct timerequest *)CreateIORequest(port, sizeof(*tr)) : NULL;

    if (!tr || OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, &tr->tr_node, 0)) {
        if (tr)
            DeleteIORequest(&tr->tr_node);
        if (port)
            DeleteMsgPort(port);
        return 0;
    }
    TimerBase = tr->tr_node.io_Device;
    *trp = tr;
    *portp = port;
    return 1;
}

static void close_timer(struct timerequest *tr, struct MsgPort *port)
{
    CloseDevice(&tr->tr_node);
    DeleteIORequest(&tr->tr_node);
    DeleteMsgPort(port);
}

/* The intervals between the stamps, in microseconds: count, min, max,
 * mean, how many under half and over one and a half times the nominal,
 * and the first sixteen. */
static void print_stamps(const char *what, ULONG nominal_us)
{
    ULONG i, n = hk.stamps, mn = ~0UL, mx = 0, under = 0, over = 0;
    unsigned long long sum = 0;

    printf("ahiclient: %s: %lu calls, %lu stamped", what, (unsigned long)hk.count, (unsigned long)n);
    if (n < 2) {
        printf("\n");
        return;
    }
    for (i = 1; i < n; i++) {
        ULONG d = (ULONG)(((unsigned long long)(hk.stamp[i] - hk.stamp[i - 1]) * 1000000) / hk.efreq);

        sum += d;
        if (d < mn)
            mn = d;
        if (d > mx)
            mx = d;
        if (d < nominal_us / 2)
            under++;
        if (d > nominal_us + nominal_us / 2)
            over++;
    }
    printf(", intervals us: min %lu max %lu mean %lu, under half %lu, over 1.5x %lu, first:",
           (unsigned long)mn, (unsigned long)mx, (unsigned long)(sum / (n - 1)),
           (unsigned long)under, (unsigned long)over);
    for (i = 1; i < n && i <= 16; i++)
        printf(" %lu", (unsigned long)(((unsigned long long)(hk.stamp[i] - hk.stamp[i - 1]) * 1000000) / hk.efreq));
    printf("\n");
}

static ULONG player_hook(REG(a0, struct Hook *h), REG(a2, struct AHIAudioCtrl *ac), REG(a1, APTR msg))
{
    (void)h; (void)ac; (void)msg;
    stamp();
    return 0;
}

enum { SF_LOOP, SF_ONESHOT, SF_QUEUE, SF_LENGTH0, SF_MAINNOSOUND, SF_PLAYA, SF_PLAYA1 };

static ULONG sound_hook(REG(a0, struct Hook *h), REG(a2, struct AHIAudioCtrl *ac),
                        REG(a1, struct AHISoundMessage *msg))
{
    (void)h;
    stamp();
    if (msg->ahism_Channel != 0)
        hk.bad_channel++;
    switch (hk.sf_case) {
    case SF_ONESHOT:
        if (hk.count == 1)
            AHI_SetSound(0, AHI_NOSOUND, 0, 0, ac, 0);
        break;
    case SF_QUEUE:
        if (hk.count == 1)
            AHI_SetSound(0, 0, hk.half, hk.quarter, ac, 0);
        else if (hk.count == 2)
            AHI_SetSound(0, AHI_NOSOUND, 0, 0, ac, 0);
        break;
    default:
        break;
    }
    return 0;
}

static int tone_lowlevel(ULONG id, ULONG mix, ULONG chans, ULONG active, const char *vols,
                         const char *pans, ULONG type, ULONG sfreq, const char *tones, LONG amp,
                         ULONG secs)
{
    struct AHIAudioCtrl *ac;
    struct AHISampleInfo si;
    ULONG got = 0, err, i, tl, tr;
    LONG va, vb, pa, pb;
    APTR snd;

    parse_pair(tones, &tl, &tr);
    parse_fixed2(vols, &va, &vb);
    parse_fixed2(pans, &pa, &pb);
    snd = make_tone(type, sfreq, tl, tr, amp);
    if (!snd)
        return RETURN_FAIL;
    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, mix,
                        AHIA_Channels, chans, AHIA_Sounds, 1, TAG_DONE);
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed (%lu channels)\n", (unsigned long)chans);
        FreeVec(snd);
        return RETURN_FAIL;
    }
    si.ahisi_Type = type;
    si.ahisi_Address = snd;
    si.ahisi_Length = sfreq;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac);
    if (err == AHIE_OK)
        err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE);
    if (err != AHIE_OK) {
        printf("ahiclient: cannot play (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(ac);
        FreeVec(snd);
        return RETURN_FAIL;
    }
    AHI_ControlAudio(ac, AHIC_MixFreq_Query, (ULONG)&got, TAG_DONE);
    /* The channels start in one instant, so their tones add in phase. */
    Forbid();
    for (i = 0; i < active && i < chans; i++) {
        AHI_SetVol(i, i & 1 ? vb : va, i & 1 ? pb : pa, ac, AHISF_IMM);
        AHI_SetFreq(i, sfreq, ac, AHISF_IMM);
        AHI_SetSound(i, 0, 0, 0, ac, AHISF_IMM);
    }
    Permit();
    printf("ahiclient: tone %08lx mix %lu chans %lu active %lu vol %s pan %s type %lu sfreq %lu"
           " tone %s amp %ld secs %lu\n", (unsigned long)id, (unsigned long)got,
           (unsigned long)chans, (unsigned long)active, vols, pans, (unsigned long)type,
           (unsigned long)sfreq, tones, (long)amp, (unsigned long)secs);
    Delay(secs * 50);
    free_lowlevel(ac);
    FreeVec(snd);
    return RETURN_OK;
}

/* The player hook at hz, with a 997 Hz tone playing so that the capture
 * shows whether the stream kept up. */
static int player_lowlevel(ULONG id, ULONG mix, ULONG hz, ULONG secs)
{
    struct Hook hook;
    struct AHIAudioCtrl *ac;
    struct AHISampleInfo si;
    struct timerequest *tr;
    struct MsgPort *port;
    struct EClockVal ev;
    ULONG got = 0, err;
    WORD *snd = make_tone(AHIST_M16S, mix, 997, 997, 16000);

    if (!snd)
        return RETURN_FAIL;
    if (!open_timer(&tr, &port)) {
        FreeVec(snd);
        return RETURN_FAIL;
    }
    hk.efreq = ReadEClock(&ev);
    memset(&hook, 0, sizeof(hook));
    hook.h_Entry = (HOOKFUNC)player_hook;
    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, mix,
                        AHIA_Channels, 1, AHIA_Sounds, 1,
                        AHIA_PlayerFunc, (ULONG)&hook, AHIA_PlayerFreq, hz << 16,
                        AHIA_MinPlayerFreq, 10 << 16, AHIA_MaxPlayerFreq, 200 << 16, TAG_DONE);
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed\n");
        FreeVec(snd);
        close_timer(tr, port);
        return RETURN_FAIL;
    }
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = snd;
    si.ahisi_Length = mix;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac);
    if (err == AHIE_OK)
        err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE);
    if (err != AHIE_OK) {
        printf("ahiclient: cannot play (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(ac);
        FreeVec(snd);
        close_timer(tr, port);
        return RETURN_FAIL;
    }
    AHI_ControlAudio(ac, AHIC_MixFreq_Query, (ULONG)&got, TAG_DONE);
    AHI_SetVol(0, 0x10000, 0x8000, ac, AHISF_IMM);
    AHI_SetFreq(0, mix, ac, AHISF_IMM);
    AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM);
    Delay(secs * 50);
    AHI_ControlAudio(ac, AHIC_Play, FALSE, TAG_DONE);
    printf("ahiclient: player %lu Hz on %08lx at %lu Hz for %lu s, eclock %lu:\n",
           (unsigned long)hz, (unsigned long)id, (unsigned long)got, (unsigned long)secs,
           (unsigned long)hk.efreq);
    print_stamps("player", 1000000 / hz);
    AHI_FreeAudio(ac);
    FreeVec(snd);
    close_timer(tr, port);
    return RETURN_OK;
}

static int sfunc_lowlevel(ULONG id, ULONG mix, const char *name, ULONG secs)
{
    static const char *names[] = { "loop", "oneshot", "queue", "length0", "mainnosound",
                                   "playa", "playa1" };
    struct Hook hook;
    struct AHIAudioCtrl *ac;
    struct AHISampleInfo si;
    struct timerequest *tr;
    struct MsgPort *port;
    struct EClockVal ev;
    ULONG got = 0, err, i;
    WORD *snd;
    int c = -1;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (!strcmp(name, names[i]))
            c = (int)i;
    if (c < 0) {
        printf("ahiclient: no sfunc case %s\n", name);
        return RETURN_FAIL;
    }
    /* First half 1000 Hz, second half 2000 Hz, both at 16000 peak. */
    snd = make_tone(AHIST_M16S, mix, 1000, 1000, 16000);
    if (!snd || !open_timer(&tr, &port)) {
        if (snd)
            FreeVec(snd);
        return RETURN_FAIL;
    }
    {
        WORD *second = make_tone(AHIST_M16S, mix, 2000, 2000, 16000);

        if (!second) {
            printf("ahiclient: out of memory\n");
            FreeVec(snd);
            return RETURN_FAIL;
        }
        memcpy(snd + mix / 2, second + mix / 2, (mix - mix / 2) * 2);
        FreeVec(second);
    }
    hk.efreq = ReadEClock(&ev);
    hk.sf_case = c;
    hk.half = mix / 2;
    hk.quarter = mix / 4;
    memset(&hook, 0, sizeof(hook));
    hook.h_Entry = (HOOKFUNC)sound_hook;
    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, mix,
                        AHIA_Channels, 2, AHIA_Sounds, 1, AHIA_SoundFunc, (ULONG)&hook, TAG_DONE);
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed\n");
        FreeVec(snd);
        close_timer(tr, port);
        return RETURN_FAIL;
    }
    hk.ac = ac;
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = snd;
    si.ahisi_Length = mix;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac);
    if (err == AHIE_OK)
        err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE);
    if (err != AHIE_OK) {
        printf("ahiclient: cannot play (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(ac);
        FreeVec(snd);
        close_timer(tr, port);
        return RETURN_FAIL;
    }
    AHI_ControlAudio(ac, AHIC_MixFreq_Query, (ULONG)&got, TAG_DONE);
    Delay(25);                  /* so the first hook call is not at the start of the stream */
    switch (c) {
    case SF_PLAYA:
        AHI_Play(ac, AHIP_BeginChannel, 0, AHIP_Freq, mix, AHIP_Vol, 0x10000, AHIP_Pan, 0x8000,
                 AHIP_Sound, 0, AHIP_Offset, 0, AHIP_Length, hk.half,
                 AHIP_LoopSound, 0, AHIP_LoopOffset, hk.half, AHIP_LoopLength, hk.quarter,
                 AHIP_EndChannel, 0, TAG_DONE);
        break;
    case SF_PLAYA1:
        AHI_Play(ac, AHIP_BeginChannel, 0, AHIP_Freq, mix, AHIP_Vol, 0x10000, AHIP_Pan, 0x8000,
                 AHIP_Sound, 0, AHIP_Offset, 0, AHIP_Length, 0,
                 AHIP_LoopSound, AHI_NOSOUND, AHIP_EndChannel, 0, TAG_DONE);
        break;
    default:
        Forbid();
        AHI_SetVol(0, 0x10000, 0x8000, ac, AHISF_IMM);
        AHI_SetFreq(0, mix, ac, AHISF_IMM);
        if (c == SF_LOOP)
            AHI_SetSound(0, 0, 0, hk.quarter, ac, AHISF_IMM);
        else if (c == SF_LENGTH0)
            AHI_SetSound(0, 0, hk.half, 0, ac, AHISF_IMM);
        else
            AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM);
        if (c == SF_MAINNOSOUND)
            AHI_SetSound(0, AHI_NOSOUND, 0, 0, ac, 0);
        Permit();
        break;
    }
    Delay(secs * 50);
    AHI_ControlAudio(ac, AHIC_Play, FALSE, TAG_DONE);
    printf("ahiclient: sfunc %s on %08lx at %lu Hz for %lu s: other channel %lu times\n", name,
           (unsigned long)id, (unsigned long)got, (unsigned long)secs, (unsigned long)hk.bad_channel);
    print_stamps("sfunc", 1000000 / 4);
    AHI_FreeAudio(ac);
    FreeVec(snd);
    close_timer(tr, port);
    return RETURN_OK;
}

static void write_tone(struct AHIRequest *r, APTR data, ULONG frames, ULONG type, ULONG freq,
                       LONG vol, LONG pan, struct AHIRequest *prev)
{
    r->ahir_Std.io_Command = CMD_WRITE;
    r->ahir_Std.io_Data = data;
    r->ahir_Std.io_Length = frames * frame_size(type);
    r->ahir_Std.io_Offset = 0;
    r->ahir_Type = type;
    r->ahir_Frequency = freq;
    r->ahir_Volume = vol;
    r->ahir_Position = pan;
    r->ahir_Link = prev;
}

static int wtone_device(struct AHIRequest *io0, ULONG type, ULONG sfreq, const char *tones,
                        LONG amp, LONG vol, LONG pan, ULONG secs, int link)
{
    struct AHIRequest *io[2] = { io0, NULL }, *prev = NULL;
    ULONG tl, tr, i, fs = frame_size(type);
    UBYTE *snd, *big = NULL;

    parse_pair(tones, &tl, &tr);
    snd = make_tone(type, sfreq, tl, tr, amp);
    if (!snd)
        return RETURN_FAIL;
    printf("ahiclient: wtone type %lu sfreq %lu tone %s amp %ld vol %lx pan %lx secs %lu link %d\n",
           (unsigned long)type, (unsigned long)sfreq, tones, (long)amp, (unsigned long)vol,
           (unsigned long)pan, (unsigned long)secs, link);
    if (!link) {
        if (!secs || secs > 60 || sfreq > 96000 || fs * secs > 0xffffffffUL / (sfreq ? sfreq : 1)) {
            printf("ahiclient: wtone: too long\n");
            FreeVec(snd);
            return RETURN_FAIL;
        }
        big = AllocVec(sfreq * fs * secs, MEMF_PUBLIC);
        if (!big) {
            FreeVec(snd);
            return RETURN_FAIL;
        }
        for (i = 0; i < secs; i++)
            memcpy(big + i * sfreq * fs, snd, sfreq * fs);
        write_tone(io0, big, sfreq * secs, type, sfreq, vol, pan, NULL);
        DoIO((struct IORequest *)io0);
        printf("ahiclient: wtone done, error %ld actual %lu\n", (long)io0->ahir_Std.io_Error,
               (unsigned long)io0->ahir_Std.io_Actual);
        FreeVec(big);
        FreeVec(snd);
        return RETURN_OK;
    }
    io[1] = AllocVec(sizeof(*io[1]), MEMF_PUBLIC);
    if (!io[1]) {
        FreeVec(snd);
        return RETURN_FAIL;
    }
    *io[1] = *io0;
    for (i = 0; i < secs; i++) {
        struct AHIRequest *r = io[i & 1];

        if (i >= 2)
            WaitIO((struct IORequest *)r);
        write_tone(r, snd, sfreq, type, sfreq, vol, pan, prev);
        SendIO((struct IORequest *)r);
        prev = r;
    }
    for (i = secs > 2 ? secs - 2 : 0; i < secs; i++)
        WaitIO((struct IORequest *)io[i & 1]);
    printf("ahiclient: wtone done, errors %ld %ld\n", (long)io[0]->ahir_Std.io_Error,
           (long)io[1]->ahir_Std.io_Error);
    FreeVec(io[1]);
    FreeVec(snd);
    return RETURN_OK;
}

static int wtwo_device(struct AHIRequest *io, ULONG sfreq, ULONG ta, ULONG tb, LONG amp, ULONG secs)
{
    struct AHIRequest *r2 = AllocVec(sizeof(*r2), MEMF_PUBLIC);
    WORD *a = make_tone(AHIST_M16S, sfreq, ta, ta, amp), *b = make_tone(AHIST_M16S, sfreq, tb, tb, amp);
    WORD *biga = AllocVec(sfreq * 2 * secs, MEMF_PUBLIC), *bigb = AllocVec(sfreq * 2 * secs, MEMF_PUBLIC);
    ULONG i;

    if (!r2 || !a || !b || !biga || !bigb) {
        printf("ahiclient: out of memory\n");
        return RETURN_FAIL;
    }
    for (i = 0; i < secs; i++) {
        memcpy(biga + i * sfreq, a, sfreq * 2);
        memcpy(bigb + i * sfreq, b, sfreq * 2);
    }
    *r2 = *io;
    write_tone(io, biga, sfreq * secs, AHIST_M16S, sfreq, 0x10000, 0x8000, NULL);
    write_tone(r2, bigb, sfreq * secs, AHIST_M16S, sfreq, 0x10000, 0x8000, NULL);
    printf("ahiclient: wtwo sfreq %lu tones %lu %lu amp %ld secs %lu\n", (unsigned long)sfreq,
           (unsigned long)ta, (unsigned long)tb, (long)amp, (unsigned long)secs);
    SendIO((struct IORequest *)io);
    SendIO((struct IORequest *)r2);
    WaitIO((struct IORequest *)io);
    WaitIO((struct IORequest *)r2);
    printf("ahiclient: wtwo done, errors %ld %ld\n", (long)io->ahir_Std.io_Error,
           (long)r2->ahir_Std.io_Error);
    FreeVec(r2);
    FreeVec(a);
    FreeVec(b);
    FreeVec(biga);
    FreeVec(bigb);
    return RETURN_OK;
}

/* The tone commands have their own argument layouts. */
static int tone_main(int argc, char **argv)
{
    const char *cmd = argv[1];
    struct MsgPort *port;
    struct AHIRequest *io;
    int dev = !strcmp(cmd, "wtone") || !strcmp(cmd, "wtwo");
    int rc = RETURN_FAIL;

    if (!((!strcmp(cmd, "tone") && argc == 13) || (!strcmp(cmd, "player") && argc == 6) ||
          (!strcmp(cmd, "sfunc") && argc == 6) || (!strcmp(cmd, "seq") && argc == 6) ||
          (!strcmp(cmd, "wtone") && argc == 11) ||
          (!strcmp(cmd, "wtwo") && argc == 8))) {
        printf("usage: ahiclient tone MODEID MIXFREQ CHANS ACTIVE VOL PAN TYPE SFREQ TONE AMP SECS |"
               " player MODEID MIXFREQ PLAYERHZ SECS | sfunc MODEID MIXFREQ CASE SECS |"
               " seq MODEID MIXFREQ CASE SFREQ |"
               " wtone UNIT TYPE SFREQ TONE AMP VOL PAN SECS LINK | wtwo UNIT SFREQ TONEA TONEB AMP SECS\n");
        return RETURN_FAIL;
    }
    sin_init();
    port = CreateMsgPort();
    io = port ? (struct AHIRequest *)CreateIORequest(port, sizeof(struct AHIRequest)) : NULL;
    if (io) {
        ULONG id = strtoul(argv[2], NULL, dev ? 10 : 16);

        io->ahir_Version = 4;
        if (!OpenDevice((STRPTR)AHINAME, dev ? id : AHI_NO_UNIT, (struct IORequest *)io, 0)) {
            AHIBase = (struct Library *)io->ahir_Std.io_Device;
            if (!strcmp(cmd, "tone"))
                rc = tone_lowlevel(id, strtoul(argv[3], NULL, 10), strtoul(argv[4], NULL, 10),
                                   strtoul(argv[5], NULL, 10), argv[6], argv[7],
                                   strtoul(argv[8], NULL, 10), strtoul(argv[9], NULL, 10), argv[10],
                                   strtol(argv[11], NULL, 10), strtoul(argv[12], NULL, 10));
            else if (!strcmp(cmd, "player"))
                rc = player_lowlevel(id, strtoul(argv[3], NULL, 10), strtoul(argv[4], NULL, 10),
                                     strtoul(argv[5], NULL, 10));
            else if (!strcmp(cmd, "sfunc"))
                rc = sfunc_lowlevel(id, strtoul(argv[3], NULL, 10), argv[4], strtoul(argv[5], NULL, 10));
            else if (!strcmp(cmd, "seq"))
                rc = seq_lowlevel(id, strtoul(argv[3], NULL, 10), argv[4], strtoul(argv[5], NULL, 10));
            else if (!strcmp(cmd, "wtone"))
                rc = wtone_device(io, strtoul(argv[3], NULL, 10), strtoul(argv[4], NULL, 10), argv[5],
                                  strtol(argv[6], NULL, 10), strtol(argv[7], NULL, 16),
                                  strtol(argv[8], NULL, 16), strtoul(argv[9], NULL, 10),
                                  (int)strtol(argv[10], NULL, 10));
            else
                rc = wtwo_device(io, strtoul(argv[3], NULL, 10), strtoul(argv[4], NULL, 10),
                                 strtoul(argv[5], NULL, 10), strtol(argv[6], NULL, 10),
                                 strtoul(argv[7], NULL, 10));
            CloseDevice((struct IORequest *)io);
        } else
            printf("ahiclient: cannot open ahi.device\n");
        DeleteIORequest((struct IORequest *)io);
    }
    if (port)
        DeleteMsgPort(port);
    return rc;
}

/* ---- programs that fail --------------------------------------------------- */

static int open_dev(struct AHIRequest **iop, ULONG unit)
{
    struct MsgPort *port = CreateMsgPort();
    struct AHIRequest *io = port ? (struct AHIRequest *)CreateIORequest(port, sizeof(*io)) : NULL;

    if (!io)
        return 0;
    io->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHINAME, unit, (struct IORequest *)io, 0)) {
        printf("ahiclient: cannot open ahi.device\n");
        return 0;
    }
    AHIBase = (struct Library *)io->ahir_Std.io_Device;
    *iop = io;
    return 1;
}

/* ahiclient leave lowlevel MODEID FREQ SEED
 * ahiclient leave unit UNIT FREQ SEED
 * Play, and exit at once without AHI_FreeAudio() or CloseDevice(): a program
 * that crashed or forgot. (The allocations stay: nothing frees them.)
 *
 * ahiclient devlate UNIT FREQ SEED
 * Open a unit, wait three seconds (the server may be stopped meanwhile),
 * then write one second and say what the device answers. */
static int failure_cmd(int argc, char **argv)
{
    struct AHIRequest *io = NULL;
    int late = !strcmp(argv[1], "devlate");
    const char *what = late ? "late" : argc > 2 ? argv[2] : "";
    ULONG id, freq, seed;
    WORD *sig;

    if ((late && argc != 5) || (!late && argc != 6) ||
        (!late && strcmp(what, "lowlevel") && strcmp(what, "unit"))) {
        printf("usage: ahiclient leave lowlevel MODEID FREQ SEED | leave unit UNIT FREQ SEED |"
               " devlate UNIT FREQ SEED\n");
        return RETURN_FAIL;
    }
    id = strtoul(argv[late ? 2 : 3], NULL, late || !strcmp(what, "unit") ? 10 : 16);
    freq = strtoul(argv[late ? 3 : 4], NULL, 10);
    seed = strtoul(argv[late ? 4 : 5], NULL, 10);
    sig = make_signal(freq, seed);
    if (!sig)
        return RETURN_FAIL;
    if (!strcmp(what, "lowlevel")) {
        struct AHIAudioCtrl *ac;

        if (!open_dev(&io, AHI_NO_UNIT) || !(ac = alloc_lowlevel(id, freq, sig, freq)))
            return RETURN_FAIL;
        AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM);
        printf("ahiclient: leaving\n");
        fflush(stdout);
        return RETURN_OK;                   /* the allocation and the device stay open */
    }
    if (!strcmp(what, "unit")) {
        WORD *big = AllocVec(freq * 2 * 3, MEMF_PUBLIC);
        ULONG i;

        if (!big || !open_dev(&io, id))
            return RETURN_FAIL;
        for (i = 0; i < 3; i++)
            memcpy(big + i * freq, sig, freq * 2);
        write_req(io, big, freq * 3, freq, NULL);
        SendIO((struct IORequest *)io);
        printf("ahiclient: leaving\n");
        fflush(stdout);
        return RETURN_OK;                   /* the write, the request and the unit stay */
    }
    if (late) {
        LONG err;

        if (!open_dev(&io, id))
            return RETURN_FAIL;
        printf("ahiclient: devlate open\n");
        fflush(stdout);
        Delay(150);
        write_req(io, sig, freq, freq, NULL);
        err = DoIO((struct IORequest *)io);
        printf("ahiclient: devlate error %ld actual %lu\n", (long)err,
               (unsigned long)io->ahir_Std.io_Actual);
        CloseDevice((struct IORequest *)io);
        return err ? RETURN_FAIL : RETURN_OK;
    }
    printf("usage: ahiclient leave lowlevel|unit ...\n");
    return RETURN_FAIL;
}

/* ---- the mode requester ------------------------------------------------ */

/* ahiclient requester [freq] [default] [mono] [init=HEXID]: the requester,
 * with a rate gadget, the default entry, only mono modes, an entry
 * selected to begin with; what the user chose is printed. */
static int requester_cmd(int argc, char **argv)
{
    struct MsgPort *port = CreateMsgPort();
    struct AHIRequest *io = port ? (struct AHIRequest *)CreateIORequest(port, sizeof(*io)) : NULL;
    struct AHIAudioModeRequester *rq;
    struct TagItem filter[2];
    ULONG init = AHI_INVALID_ID;
    BOOL do_freq = FALSE, do_default = FALSE, mono = FALSE, none = FALSE;
    int i, rc = RETURN_FAIL;

    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "freq"))
            do_freq = TRUE;
        else if (!strcmp(argv[i], "default"))
            do_default = TRUE;
        else if (!strcmp(argv[i], "mono"))
            mono = TRUE;
        else if (!strcmp(argv[i], "none"))
            none = TRUE;                /* a filter nothing passes */
        else if (!strncmp(argv[i], "init=", 5))
            init = strtoul(argv[i] + 5, NULL, 16);
    }
    filter[0].ti_Tag = none ? AHIDB_MaxChannels : AHIDB_Stereo;
    filter[0].ti_Data = none ? 999 : FALSE;
    filter[1].ti_Tag = TAG_DONE;
    if (!io)
        return RETURN_FAIL;
    io->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)io, 0)) {
        printf("ahiclient: cannot open ahi.device\n");
    } else {
        AHIBase = (struct Library *)io->ahir_Std.io_Device;
        rq = AHI_AllocAudioRequest(AHIR_TitleText, (ULONG)"ahiclient", AHIR_DoMixFreq, do_freq,
                                   AHIR_DoDefaultMode, do_default, AHIR_InitialAudioID, init,
                                   AHIR_UserData, 77, mono || none ? AHIR_FilterTags : TAG_IGNORE,
                                   (ULONG)filter, TAG_DONE);
        if (rq) {
            printf("ahiclient: requester open\n");
            fflush(stdout);
            if (AHI_AudioRequest(rq, TAG_DONE))
                printf("ahiclient: requester chose %08lx rate %lu user %lu\n",
                       (unsigned long)rq->ahiam_AudioID, (unsigned long)rq->ahiam_MixFreq,
                       (unsigned long)rq->ahiam_UserData);
            else
                printf("ahiclient: requester cancelled, error %ld\n", (long)IoErr());
            fflush(stdout);
            AHI_FreeAudioRequest(rq);
            rc = RETURN_OK;
        }
        CloseDevice((struct IORequest *)io);
    }
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(port);
    return rc;
}

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *cmd = argc >= 2 ? argv[1] : "";
    int mix2 = !strcmp(cmd, "devmix") || !strcmp(cmd, "devstop");
    int dev = !strcmp(cmd, "dev") || !strcmp(cmd, "devmark") || mix2 ||
              !strcmp(cmd, "devabort") || !strcmp(cmd, "devquery");
    int marking = !strcmp(cmd, "mark") || !strcmp(cmd, "devmark");
    int play = !strcmp(cmd, "play");
    struct MsgPort *port;
    struct AHIRequest *io = NULL;
    ULONG id = 0, freq = 0, n = 0, i;
    WORD *sig = NULL, *sig2 = NULL;
    int rc = RETURN_FAIL;

    if (!strcmp(cmd, "tone") || !strcmp(cmd, "player") || !strcmp(cmd, "sfunc") || !strcmp(cmd, "seq") ||
        !strcmp(cmd, "wtone") || !strcmp(cmd, "wtwo"))
        return tone_main(argc, argv);
    if (!strcmp(cmd, "requester"))
        return requester_cmd(argc, argv);
    if (!strcmp(cmd, "leave") || !strcmp(cmd, "devlate"))
        return failure_cmd(argc, argv);
    if (!(argc == 3 && (!strcmp(cmd, "info") || !strcmp(cmd, "devquery"))) &&
        !(argc == 6 && (play || mix2 || !strcmp(cmd, "dev") || !strcmp(cmd, "devabort"))) &&
        !(argc == 5 && marking)) {
        printf("usage: ahiclient info MODEID | play MODEID FREQ SECS SEED |"
               " dev UNIT FREQ SECS SEED | devmix|devstop UNIT FREQ SEEDA SEEDB |"
               " devabort UNIT FREQ SECS SEED | devquery UNIT | mark MODEID FREQ COUNT |"
               " devmark UNIT FREQ COUNT\n");
        return RETURN_FAIL;
    }
    id = strtoul(argv[2], NULL, dev ? 10 : 16);
    if (argc >= 5) {
        freq = strtoul(argv[3], NULL, 10);
        n = strtoul(argv[4], NULL, 10);
        if (mix2) {
            sig = make_signal(freq, strtoul(argv[4], NULL, 10));
            sig2 = make_signal(freq, strtoul(argv[5], NULL, 10));
        } else if (marking) {
            sig = AllocVec(freq * 2, MEMF_PUBLIC);
            if (!sig)
                return RETURN_FAIL;
            for (i = 0; i < freq; i++)
                sig[i] = BURST_LEVEL;
        } else
            sig = make_signal(freq, strtoul(argv[5], NULL, 10));
        if (!sig || (mix2 && !sig2) || (marking && !mark_start())) {
            printf("ahiclient: out of memory\n");
            if (sig)
                FreeVec(sig);
            return RETURN_FAIL;
        }
    }

    port = CreateMsgPort();
    if (port)
        io = (struct AHIRequest *)CreateIORequest(port, sizeof(struct AHIRequest));
    if (io) {
        LONG opened;

        io->ahir_Version = 4;
        /* With no unit, ahi.device offers the low-level interface. */
        STACKPROBE("ahiclient", dev ? "OpenDevice-unit" : "OpenDevice-lowlevel",
                   opened = OpenDevice((STRPTR)AHINAME, dev ? id : AHI_NO_UNIT,
                                       (struct IORequest *)io, 0));
        if (!opened) {
            AHIBase = (struct Library *)io->ahir_Std.io_Device;
            if (!strcmp(cmd, "info"))
                rc = info(id);
            else if (play)
                rc = play_lowlevel(id, freq, n, sig);
            else if (!strcmp(cmd, "mark"))
                rc = mark_lowlevel(id, freq, n, sig);
            else if (!strcmp(cmd, "dev"))
                rc = play_device(io, freq, n, sig);
            else if (mix2)
                rc = mix_device(io, freq, sig, sig2, !strcmp(cmd, "devstop"));
            else if (!strcmp(cmd, "devabort"))
                rc = abort_device(io, freq, n, sig);
            else if (!strcmp(cmd, "devquery"))
                rc = query_device(io);
            else
                rc = mark_device(io, freq, n, sig);
            STACKPROBE("ahiclient", "CloseDevice", CloseDevice((struct IORequest *)io));
        } else
            printf("ahiclient: cannot open ahi.device\n");
        DeleteIORequest((struct IORequest *)io);
    }
    if (port)
        DeleteMsgPort(port);
    if (marking)
        mark_end();
    if (sig)
        FreeVec(sig);
    if (sig2)
        FreeVec(sig2);
    return rc;
}
