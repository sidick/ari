/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Phase 0 AHI mixer cost probe (throwaway). See docs/phase0/ahi-mixer-cost.md.
 *
 *   ahicost list
 *       Print every AHI audio mode ID and name.
 *   ahicost ahi MODEID FREQ VOICES SECS
 *       Low-level AHI client: AHI_AllocAudio() on MODEID (hex) at mixing
 *       rate FREQ, VOICES channels each looping a 1 s 16-bit stereo 44.1 kHz
 *       noise sample at 44.1 kHz, volume 1/VOICES, centre pan.
 *   ahicost mix SECS
 *       ARI's stop-condition mix (2 x s16 stereo 44.1 kHz into 22,050 Hz s16,
 *       core/ C loops) in 20 ms quanta paced by timer.device, at priority 5.
 *
 * CPU use is measured with an idle counter: a process at priority -128 counts
 * loop passes. Each run counts for BASE_SECS with nothing extra running, then
 * for SECS under load; the CPU share taken by the load is 1 - loaded/idle.
 */
#include <exec/exec.h>
#include <devices/ahi.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <utility/hooks.h>
#include <proto/ahi.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <clib/alib_protos.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ari/core/mix.h"

#define BASE_SECS   3
#define SETTLE_SECS 1
#define QUANTUM_MS  20
#define SAMPLE_FRAMES 44100

struct Library *AHIBase;
struct Device *TimerBase;

static struct MsgPort *port;
static struct timerequest *treq;
static ULONG efreq;

/* Idle counter. */
static volatile ULONG idle_count;
static volatile int idle_stop;

/* Sample loops, counted by the AHI sound hook. */
static volatile ULONG sound_calls;

static uint64_t eclock(void)
{
    struct EClockVal ev;

    ReadEClock(&ev);
    return ((uint64_t)ev.ev_hi << 32) | ev.ev_lo;
}

static void idler(void)
{
    while (!idle_stop)
        idle_count++;
    Forbid();
    idle_stop = 2;      /* the segment may be unloaded once Forbid() breaks */
}

static ULONG sound_func(register struct Hook *h __asm("a0"),
                                 register struct AHIAudioCtrl *a __asm("a2"),
                                 register struct AHISoundMessage *m __asm("a1"))
{
    (void)h;
    (void)a;
    (void)m;
    sound_calls++;
    return 0;
}

static struct Hook sound_hook = { { NULL, NULL }, (ULONG (*)())sound_func, NULL, NULL };

static void sleep_us(ULONG us)
{
    treq->tr_node.io_Command = TR_ADDREQUEST;
    treq->tr_time.tv_secs = us / 1000000;
    treq->tr_time.tv_micro = us % 1000000;
    DoIO(&treq->tr_node);
}

/* Idle passes per second over SECS, starting now. */
static ULONG idle_rate(ULONG secs)
{
    uint64_t t0, t1;
    ULONG c0, c1;

    c0 = idle_count;
    t0 = eclock();
    sleep_us(secs * 1000000);
    c1 = idle_count;
    t1 = eclock();
    return (ULONG)((uint64_t)(c1 - c0) * efreq / (t1 - t0));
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

static int list_modes(void)
{
    ULONG id = AHI_INVALID_ID;
    char name[80];

    while ((id = AHI_NextAudioID(id)) != AHI_INVALID_ID) {
        name[0] = 0;
        AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(name), AHIDB_Name, (ULONG)name,
                          TAG_DONE);
        printf("%08lx %s\n", (unsigned long)id, name);
    }
    return 0;
}

/* Start a low-level AHI client playing; NULL on failure. */
static struct AHIAudioCtrl *start_ahi(ULONG id, ULONG freq, int voices, void *sample)
{
    struct AHIAudioCtrl *actrl;
    struct AHISampleInfo si;
    ULONG mixfreq = 0, err;
    char name[80];
    int ch;

    actrl = AHI_AllocAudio(AHIA_AudioID, id, AHIA_MixFreq, freq, AHIA_Channels, voices,
                           AHIA_Sounds, 1, AHIA_SoundFunc, (ULONG)&sound_hook, TAG_DONE);
    if (!actrl) {
        printf("ahicost: AHI_AllocAudio failed\n");
        return NULL;
    }
    si.ahisi_Type = AHIST_S16S;
    si.ahisi_Address = sample;
    si.ahisi_Length = SAMPLE_FRAMES;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, actrl);
    if (err != AHIE_OK) {
        printf("ahicost: AHI_LoadSound failed (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(actrl);
        return NULL;
    }
    for (ch = 0; ch < voices; ch++) {
        AHI_SetVol(ch, 0x10000 / voices, 0x8000, actrl, AHISF_IMM);
        AHI_SetFreq(ch, 44100, actrl, AHISF_IMM);
        AHI_SetSound(ch, 0, 0, 0, actrl, AHISF_IMM);
    }
    err = AHI_ControlAudio(actrl, AHIC_Play, TRUE, TAG_DONE);
    if (err != AHIE_OK) {
        printf("ahicost: AHIC_Play failed (%lu)\n", (unsigned long)err);
        AHI_FreeAudio(actrl);
        return NULL;
    }
    AHI_ControlAudio(actrl, AHIC_MixFreq_Query, (ULONG)&mixfreq, TAG_DONE);
    name[0] = 0;
    AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(name), AHIDB_Name, (ULONG)name,
                      TAG_DONE);
    printf("ahi %08lx \"%s\", mix %lu Hz, %d voices\n", (unsigned long)id, name,
           (unsigned long)mixfreq, voices);
    return actrl;
}

/* ARI's stop-condition mix, paced by the timer, for SECS. 0 if out of memory. */
static int run_mix(ULONG secs, void *src0, void *src1)
{
    const struct ari_mix_ops *ops = &ari_mix_ops_c;
    struct ari_mix_src src[2];
    ULONG quantum = 22050 * QUANTUM_MS / 1000, q, quanta = secs * 1000 / QUANTUM_MS;
    int32_t *acc = malloc(quantum * 2 * sizeof(int32_t));
    int16_t *out = malloc(quantum * 2 * sizeof(int16_t));
    uint64_t next, now;
    int s;

    if (!acc || !out) {
        printf("ahicost: out of memory\n");
        free(out);
        free(acc);
        return 0;
    }
    src[0].data = src0;
    src[1].data = src1;
    for (s = 0; s < 2; s++) {
        src[s].pos = 0;
        src[s].step = (uint32_t)((44100ULL << 16) / 22050);
        src[s].gain_l = (int16_t)(3000 + s * 100);
        src[s].gain_r = (int16_t)(2800 - s * 100);
    }

    /* Absolute deadlines, so the pacing does not drift with the mix time. */
    next = eclock();
    for (q = 0; q < quanta; q++) {
        memset(acc, 0, quantum * 2 * sizeof(int32_t));
        for (s = 0; s < 2; s++) {
            if ((src[s].pos >> 16) + ari_mix_frames_needed(&src[s], quantum) + 1 > SAMPLE_FRAMES)
                src[s].pos &= 0xffff;
            ops->mix_s16_stereo_linear(acc, &src[s], quantum);
        }
        ops->out_s16(out, acc, quantum);

        next += (uint64_t)efreq * QUANTUM_MS / 1000;
        now = eclock();
        if (next > now)
            sleep_us((ULONG)((next - now) * 1000000 / efreq));
    }
    free(out);
    free(acc);
    return 1;
}

int main(int argc, char **argv)
{
    struct AHIRequest *ahio = NULL;
    struct AHIAudioCtrl *actrl = NULL;
    struct Process *iproc = NULL;
    struct EClockVal ev;
    void *sample = NULL, *sample2 = NULL;
    ULONG id = 0, freq = 0, secs, base, loaded, busy;
    int voices = 0, mode, rc = 20, ahi_open = 0, timer_open = 0, ok;
    BYTE old_pri = -128;

    if (argc >= 2 && !strcmp(argv[1], "list"))
        mode = 0;
    else if (argc >= 6 && !strcmp(argv[1], "ahi"))
        mode = 1;
    else if (argc >= 3 && !strcmp(argv[1], "mix"))
        mode = 2;
    else {
        printf("usage: ahicost list | ahi MODEID FREQ VOICES SECS | mix SECS\n");
        return 20;
    }
    if (mode == 1) {
        id = strtoul(argv[2], NULL, 16);
        freq = strtoul(argv[3], NULL, 10);
        voices = atoi(argv[4]);
        secs = strtoul(argv[5], NULL, 10);
    } else {
        secs = mode == 2 ? strtoul(argv[2], NULL, 10) : 1;
    }
    if (secs < 1 || secs > 600 || (mode == 1 && (voices < 1 || voices > 32 || freq < 4000))) {
        printf("ahicost: argument out of range\n");
        return 20;
    }

    port = CreateMsgPort();
    treq = (struct timerequest *)CreateIORequest(port, sizeof(*treq));
    if (!port || !treq || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &treq->tr_node, 0))
        goto done;
    timer_open = 1;
    TimerBase = treq->tr_node.io_Device;
    efreq = ReadEClock(&ev);

    if (mode != 2) {
        ahio = (struct AHIRequest *)CreateIORequest(port, sizeof(*ahio));
        if (!ahio)
            goto done;
        ahio->ahir_Version = 4;
        if (OpenDevice((CONST_STRPTR)AHINAME, AHI_NO_UNIT, &ahio->ahir_Std, 0)) {
            printf("ahicost: cannot open ahi.device v4\n");
            goto done;
        }
        ahi_open = 1;
        AHIBase = (struct Library *)ahio->ahir_Std.io_Device;
    }
    if (mode == 0) {
        rc = list_modes();
        goto done;
    }

    sample = AllocVec(SAMPLE_FRAMES * 4, MEMF_PUBLIC);
    sample2 = AllocVec(SAMPLE_FRAMES * 4, MEMF_PUBLIC);
    if (!sample || !sample2) {
        printf("ahicost: out of memory\n");
        goto done;
    }
    fill_noise(sample, SAMPLE_FRAMES * 4, 1);
    fill_noise(sample2, SAMPLE_FRAMES * 4, 2);

    iproc = CreateNewProcTags(NP_Entry, (ULONG)idler, NP_Name, (ULONG)"ari idler",
                              NP_Priority, -128, TAG_END);
    if (!iproc) {
        printf("ahicost: cannot start the idle counter\n");
        goto done;
    }

    sleep_us(SETTLE_SECS * 1000000);
    base = idle_rate(BASE_SECS);

    if (mode == 1) {
        actrl = start_ahi(id, freq, voices, sample);
        if (!actrl)
            goto done;
        sleep_us(SETTLE_SECS * 1000000);
        sound_calls = 0;
        loaded = idle_rate(secs);
        printf("  sample loops %lu in %lu s (expect about %lu)\n", (unsigned long)sound_calls,
               (unsigned long)secs, (unsigned long)(secs * voices));
    } else {
        /* The mix runs in this process; count the idler alongside it. */
        uint64_t t0, t1;
        ULONG c0, c1;

        printf("mix: 2 x s16 stereo 44100 -> 22050 s16, %d ms quanta, priority 5\n", QUANTUM_MS);
        old_pri = SetTaskPri(FindTask(NULL), 5);
        c0 = idle_count;
        t0 = eclock();
        ok = run_mix(secs, sample, sample2);
        c1 = idle_count;
        t1 = eclock();
        SetTaskPri(FindTask(NULL), old_pri);
        old_pri = -128;
        if (!ok)
            goto done;
        loaded = (ULONG)((uint64_t)(c1 - c0) * efreq / (t1 - t0));
    }

    /* Noise can put a light load's rate above the baseline: report 0. */
    busy = loaded < base ? base - loaded : 0;
    printf("  idle passes/s: base %lu, loaded %lu; load takes %lu.%lu%% CPU\n",
           (unsigned long)base, (unsigned long)loaded,
           (unsigned long)((uint64_t)busy * 100 / base),
           (unsigned long)((uint64_t)busy * 1000 / base % 10));
    rc = 0;

done:
    if (actrl)
        AHI_FreeAudio(actrl);
    if (iproc) {
        idle_stop = 1;
        while (idle_stop != 2)
            Delay(1);
    }
    if (old_pri != -128)
        SetTaskPri(FindTask(NULL), old_pri);
    FreeVec(sample2);
    FreeVec(sample);
    if (ahi_open)
        CloseDevice(&ahio->ahir_Std);
    DeleteIORequest((struct IORequest *)ahio);
    if (timer_open)
        CloseDevice(&treq->tr_node);
    DeleteIORequest((struct IORequest *)treq);
    DeleteMsgPort(port);
    return rc;
}
