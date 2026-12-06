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
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/ahi.h>
#include <exec/exec.h>
#include <proto/ahi.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "mark.h"

#define BURST_LEVEL 16000

struct Library *AHIBase;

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

    if (!AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(name), AHIDB_Name, (ULONG)name,
                           AHIDB_Driver, (ULONG)driver, AHIDB_Realtime, (ULONG)&realtime,
                           AHIDB_Frequencies, (ULONG)&freqs, AHIDB_Bits, (ULONG)&bits,
                           AHIDB_Record, (ULONG)&record, TAG_DONE)) {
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

    ac = AHI_AllocAudio(AHIA_AudioID, id ? id : AHI_DEFAULT_ID, AHIA_MixFreq, freq,
                        AHIA_Channels, 1, AHIA_Sounds, 1, TAG_DONE);
    if (!ac) {
        printf("ahiclient: AHI_AllocAudio failed\n");
        return NULL;
    }
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = sound;
    si.ahisi_Length = frames;
    err = AHI_LoadSound(0, AHIST_SAMPLE, &si, ac);
    if (err == AHIE_OK) {
        AHI_SetVol(0, 0x10000, 0x8000, ac, AHISF_IMM);
        AHI_SetFreq(0, freq, ac, AHISF_IMM);
        err = AHI_ControlAudio(ac, AHIC_Play, TRUE, TAG_DONE);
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
    AHI_FreeAudio(ac);
}

static int play_lowlevel(ULONG id, ULONG freq, ULONG secs, WORD *sig)
{
    struct AHIAudioCtrl *ac = alloc_lowlevel(id, freq, sig, freq);

    if (!ac)
        return RETURN_FAIL;
    AHI_SetSound(0, 0, 0, 0, ac, AHISF_IMM);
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
        SendIO((struct IORequest *)r);
        prev = r;
    }
    for (i = secs > 2 ? secs - 2 : 0; i < secs; i++)
        WaitIO((struct IORequest *)io[i & 1]);
    FreeVec(io[1]);
    return RETURN_OK;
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

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *cmd = argc >= 2 ? argv[1] : "";
    int dev = !strcmp(cmd, "dev") || !strcmp(cmd, "devmark");
    int marking = !strcmp(cmd, "mark") || !strcmp(cmd, "devmark");
    int play = !strcmp(cmd, "play");
    struct MsgPort *port;
    struct AHIRequest *io = NULL;
    ULONG id = 0, freq = 0, n = 0, i;
    WORD *sig = NULL;
    int rc = RETURN_FAIL;

    if (!(argc == 3 && !strcmp(cmd, "info")) &&
        !(argc == 6 && (play || !strcmp(cmd, "dev"))) && !(argc == 5 && marking)) {
        printf("usage: ahiclient info MODEID | play MODEID FREQ SECS SEED |"
               " dev UNIT FREQ SECS SEED | mark MODEID FREQ COUNT | devmark UNIT FREQ COUNT\n");
        return RETURN_FAIL;
    }
    id = strtoul(argv[2], NULL, dev ? 10 : 16);
    if (argc >= 5) {
        freq = strtoul(argv[3], NULL, 10);
        n = strtoul(argv[4], NULL, 10);
        if (marking) {
            sig = AllocVec(freq * 2, MEMF_PUBLIC);
            if (!sig)
                return RETURN_FAIL;
            for (i = 0; i < freq; i++)
                sig[i] = BURST_LEVEL;
        } else
            sig = make_signal(freq, strtoul(argv[5], NULL, 10));
        if (!sig || (marking && !mark_start())) {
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
        io->ahir_Version = 4;
        /* With no unit, ahi.device offers the low-level interface. */
        if (!OpenDevice((STRPTR)AHINAME, dev ? id : AHI_NO_UNIT, (struct IORequest *)io, 0)) {
            AHIBase = (struct Library *)io->ahir_Std.io_Device;
            if (!strcmp(cmd, "info"))
                rc = info(id);
            else if (play)
                rc = play_lowlevel(id, freq, n, sig);
            else if (!strcmp(cmd, "mark"))
                rc = mark_lowlevel(id, freq, n, sig);
            else if (!strcmp(cmd, "dev"))
                rc = play_device(io, freq, n, sig);
            else
                rc = mark_device(io, freq, n, sig);
            CloseDevice((struct IORequest *)io);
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
    return rc;
}
