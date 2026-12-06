/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Output latency probe, for use under Copperline with audio stems.
 *
 *   latprobe [OUTPUT=id] [COUNT=n]
 *
 * Opens a 16-bit stereo stream at the output's rate and lets it run dry,
 * so nothing is queued ahead in its ring. Then, COUNT times, half a second
 * apart, it writes a 20 ms burst and in the same instant starts a mark on
 * Paula channel 3 (mark.h). In the stems, the mark's edge on paula-3 and
 * the burst's start on the output are the write and the moment it is
 * heard: the difference is the latency of the server and the output.
 */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "mark.h"

#define TEMPLATE "OUTPUT/N,COUNT/N"
enum { ARG_OUTPUT, ARG_COUNT, ARG_N };

#define MAX_RATE 96000

struct Library *AriBase;

static WORD burst[MAX_RATE / 50 * 2];

int main(void)
{
    LONG args[ARG_N] = { 0 };
    struct RDArgs *rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    struct AriStream *s = NULL;
    ULONG out, rate = 0, count, i, n, err = 0;
    int marking = 0, rc = RETURN_FAIL;

    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"latprobe");
        return RETURN_FAIL;
    }
    out = args[ARG_OUTPUT] ? *(ULONG *)args[ARG_OUTPUT] : 0;
    count = args[ARG_COUNT] ? *(ULONG *)args[ARG_COUNT] : 5;
    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        PutStr((STRPTR)"latprobe: cannot open ari.library\n");
        goto done;
    }
    while (!out) {                      /* the default output */
        ULONG id = 0, dflt = 0;

        while ((id = AriNextObject(ARIOT_OUTPUT, id, NULL)) != 0) {
            AriGetAttrs(id, ARIA_Default, (ULONG)&dflt, TAG_DONE);
            if (dflt)
                break;
        }
        if (!id) {
            PutStr((STRPTR)"latprobe: no default output\n");
            goto done;
        }
        out = id;
    }
    AriGetAttrs(out, ARIA_Rate, (ULONG)&rate, TAG_DONE);
    if (rate > MAX_RATE) {
        PutStr((STRPTR)"latprobe: output rate too high\n");
        goto done;
    }
    s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO, ARIA_Rate, rate, ARIA_Output, out,
                      ARIA_BufferMs, 100, ARIA_Name, (ULONG)"latprobe",
                      ARIA_Error, (ULONG)&err, TAG_DONE);
    if (!s) {
        Printf((STRPTR)"latprobe: cannot open a stream (%ld)\n", err);
        goto done;
    }
    if (!mark_start()) {
        PutStr((STRPTR)"latprobe: no chip RAM\n");
        goto done;
    }
    marking = 1;
    n = rate / 50;                      /* 20 ms: a whole quantum or more */
    for (i = 0; i < 2 * n; i++)
        burst[i] = 16000;
    Delay(25);                          /* the output is taken; the ring runs dry */

    for (i = 0; i < count; i++) {
        LONG done;

        Disable();                      /* write and mark at one instant */
        done = AriWriteStream(s, burst, n, 0);
        mark(1);
        Enable();
        if (done != (LONG)n) {
            PutStr((STRPTR)"latprobe: no room in the ring\n");
            goto done;
        }
        Delay(10);
        mark(0);
        Delay(15);
    }
    Printf((STRPTR)"latprobe: %lu bursts at %lu Hz on output %lu\n", count, rate, out);
    rc = RETURN_OK;

done:
    if (marking)
        mark_end();
    if (s)
        AriCloseStream(s);
    if (AriBase)
        CloseLibrary(AriBase);
    FreeArgs(rda);
    return rc;
}
