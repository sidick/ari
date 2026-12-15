/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Blocking calls broken with Ctrl-C, for scripts/itest.
 *
 *   blockwrite
 *
 * Writes ten seconds of silence with ARIWF_WAIT into a 100 ms ring, so
 * the write waits; a Break C must end it. Prints what the write returned,
 * and whether the break is still set (it should not be: the error
 * reported it). Then it sets Ctrl-C itself and drains, which the break
 * must end before the ring has played out, and prints that.
 */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <ari/private/stackprobe.h>

#define RATE    22050
#define SECONDS 10

struct Library *AriBase;

static WORD silence[RATE * SECONDS * 2];

int main(void)
{
    struct AriStream *s;
    LONG n, err = 0;
    int rc = RETURN_FAIL;

    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        PutStr((STRPTR)"blockwrite: cannot open ari.library 2\n");
        return RETURN_FAIL;
    }
    s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO, ARIA_Rate, RATE, ARIA_BufferMs, 100,
                      ARIA_Name, (ULONG)"blockwrite", ARIA_Error, (ULONG)&err, TAG_DONE);
    if (!s) {
        Printf((STRPTR)"blockwrite: %s\n", (ULONG)AriErrorText(err));
        goto done;
    }
    PutStr((STRPTR)"blockwrite: writing\n");
    Flush(Output());
    STACKPROBE("blockwrite", "AriWriteStream", n = AriWriteStream(s, silence, RATE * SECONDS, ARIWF_WAIT));
    if (n < 0)
        Printf((STRPTR)"blockwrite: write: %s\n", (ULONG)AriErrorText(-n));
    else
        Printf((STRPTR)"blockwrite: write took %ld of %ld frames\n", n, (LONG)RATE * SECONDS);
    Printf((STRPTR)"blockwrite: break %s set\n",
           (ULONG)(SetSignal(0, 0) & SIGBREAKF_CTRL_C ? "still" : "not"));
    SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    err = AriDrainStream(s, 0);
    Printf((STRPTR)"blockwrite: drain: %s\n", (ULONG)AriErrorText(err));
    AriCloseStream(s);
    rc = RETURN_OK;

done:
    CloseLibrary(AriBase);
    return rc;
}
