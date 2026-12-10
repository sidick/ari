/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * A client that exits without closing anything, for scripts/failtest.
 *
 *   leaver [WAIT/S]
 *
 * Opens a stream with a 500 ms ring and a notification to a port of its
 * own, writes a second of tone into the ring (as much as fits), and
 * returns without closing the stream, removing the notification, closing
 * the library or freeing the port. The server must notice the task has
 * gone, close what it held and never send to the port again. With WAIT
 * it writes the tone over and over, waiting for room, until a Ctrl-C
 * breaks the write.
 */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#define RATE    22050

struct Library *AriBase;

static WORD tone[RATE * 2];

int main(void)
{
    LONG args[1] = { 0 }, err = 0;
    struct RDArgs *rda = ReadArgs((STRPTR)"WAIT/S", args, NULL);
    struct AriStream *s;
    struct MsgPort *port;
    ULONG i;

    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"leaver");
        return RETURN_FAIL;
    }
    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        PutStr((STRPTR)"leaver: cannot open ari.library 2\n");
        return RETURN_FAIL;
    }
    for (i = 0; i < RATE; i++)
        tone[2 * i] = tone[2 * i + 1] = (i & 64) ? 4000 : -4000;
    s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO, ARIA_Rate, RATE, ARIA_BufferMs, 500,
                      ARIA_Name, (ULONG)"leaver", ARIA_Error, (ULONG)&err, TAG_DONE);
    if (!s) {
        Printf((STRPTR)"leaver: %s\n", (ULONG)AriErrorText(err));
        return RETURN_FAIL;
    }
    port = CreateMsgPort();
    if (!port || !AriAddNotify(ARIN_Port, (ULONG)port,
                               ARIN_Events, ARINF_ADDED | ARINF_REMOVED | ARINF_CHANGED,
                               TAG_DONE)) {
        PutStr((STRPTR)"leaver: no notification\n");
        return RETURN_FAIL;
    }
    if (args[0])        /* a short write is a break (docs/api.md) */
        while (AriWriteStream(s, tone, RATE, ARIWF_WAIT) == RATE)
            ;
    else
        AriWriteStream(s, tone, RATE, 0);
    FreeArgs(rda);
    PutStr((STRPTR)"leaver: gone\n");
    return RETURN_OK;
}
