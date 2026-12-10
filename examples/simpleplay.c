/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * SimplePlay FREQ/N,SECONDS/N
 *
 * The smallest useful ARI client: it opens a stream, writes a tone into
 * it, waits for it to finish playing and closes it. FREQ is the tone in
 * Hz (default 440), SECONDS how long it plays (default 2). Ctrl-C stops
 * it early. The Developer Guide (Developer-Guide.md) walks through it.
 *
 * Build it with m68k-amigaos-gcc and the ARI headers:
 *   m68k-amigaos-gcc -m68020 -O2 -noixemul -I include simpleplay.c -o SimplePlay
 */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#define TEMPLATE "FREQ/N,SECONDS/N"
enum { ARG_FREQ, ARG_SECONDS, ARG_COUNT };

#define RATE        22050       /* any rate from 4,000 to 96,000 Hz */
#define CHUNK       512         /* frames written per call */
#define AMPLITUDE   8000        /* of 32767: a comfortable level */

/* The library base the proto header's inline calls use. */
struct Library *AriBase;

/* One chunk of a triangle wave, 16-bit stereo, left and right the same.
 * The phase is a 32-bit fraction of a cycle, so it wraps by itself. */
static void make_tone(WORD *buf, ULONG frames, ULONG *phase, ULONG step)
{
    ULONG i;

    for (i = 0; i < frames; i++) {
        ULONG p = *phase >> 16;     /* 0 to 65535 through one cycle */
        LONG v;

        /* Up from -A to A over the first half, back down over the second. */
        v = p < 32768 ? (LONG)p : (LONG)(65535 - p);
        v = v * (2 * AMPLITUDE) / 32768 - AMPLITUDE;
        buf[2 * i] = buf[2 * i + 1] = (WORD)v;
        *phase += step;
    }
}

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    struct AriStream *s = NULL;
    static WORD buf[CHUNK * 2];
    ULONG freq = 440, left, phase = 0, step;
    LONG err = 0, n;
    int rc = RETURN_FAIL;

    rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"SimplePlay");
        return RETURN_FAIL;
    }
    if (args[ARG_FREQ])
        freq = *(ULONG *)args[ARG_FREQ];
    left = args[ARG_SECONDS] ? *(ULONG *)args[ARG_SECONDS] : 2;
    if (freq < 20 || freq > RATE / 2 || left > 3600) {
        PutStr((STRPTR)"SimplePlay: FREQ must be from 20 to 11025, SECONDS at most 3600\n");
        goto done;
    }
    left *= RATE;
    /* The phase steps by freq/RATE of a cycle per frame: worked out to 16
     * bits, so freq << 16 stays within 32 bits, then moved up to 32. */
    step = (freq << 16) / RATE << 16;

    /* Version 2 adds Ctrl-C breaking a waiting write; version 1 would do
     * for the rest. */
    AriBase = OpenLibrary((STRPTR)ARINAME, 2);
    if (!AriBase) {
        PutStr((STRPTR)"SimplePlay: needs ari.library version 2\n");
        goto done;
    }

    /* Format and rate are required. The name is what AriCtl and AriMixer
     * show, and what a saved gain in ENV:ARI/Streams is found by. This
     * starts the server if it is not running yet. */
    s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO,
                      ARIA_Rate, RATE,
                      ARIA_Name, (ULONG)"SimplePlay",
                      ARIA_Error, (ULONG)&err,
                      TAG_DONE);
    if (!s) {
        Printf((STRPTR)"SimplePlay: cannot open a stream: %s\n", (ULONG)AriErrorText(err));
        goto done;
    }

    /* Write the tone a chunk at a time. With ARIWF_WAIT each call waits
     * for room in the stream's ring, so this loop runs only as fast as the
     * server plays. A negative result is an error code. */
    while (left) {
        ULONG frames = left < CHUNK ? left : CHUNK;

        make_tone(buf, frames, &phase, step);
        n = AriWriteStream(s, buf, frames, ARIWF_WAIT);
        if (n < 0) {
            if (n == -ARIERR_BREAK)
                PrintFault(ERROR_BREAK, (STRPTR)"SimplePlay");
            else
                Printf((STRPTR)"SimplePlay: write: %s\n", (ULONG)AriErrorText(-n));
            rc = n == -ARIERR_BREAK ? RETURN_WARN : RETURN_FAIL;
            goto done;
        }
        if ((ULONG)n < frames) {
            /* A write broken by Ctrl-C after it took some frames. */
            PrintFault(ERROR_BREAK, (STRPTR)"SimplePlay");
            rc = RETURN_WARN;
            goto done;
        }
        left -= frames;
    }

    /* Wait until the last frame has been heard; closing now would cut off
     * what is still in the ring. */
    err = AriDrainStream(s, 0);
    if (err == ARIERR_BREAK) {
        PrintFault(ERROR_BREAK, (STRPTR)"SimplePlay");
        rc = RETURN_WARN;
    } else if (err) {
        Printf((STRPTR)"SimplePlay: drain: %s\n", (ULONG)AriErrorText(err));
    } else {
        rc = RETURN_OK;
    }

done:
    if (s)
        AriCloseStream(s);
    if (AriBase)
        CloseLibrary(AriBase);
    FreeArgs(rda);
    return rc;
}
