/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The launcher for scripts/volamostest: volamos runs one program, so this
 * one starts ARI's server on volamos's built-in AHI driver (OUTPUT=ahi:
 * 0x00490001), writes a half-second 441 Hz square wave (44100 Hz mono, so
 * the server resamples it), plays it with AriPlay, then quits the server.
 * The waits are Delay()s, which follow emulated time under --clock-mhz,
 * so a run is the same every time.
 */

#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

unsigned long __stack = 8192;

#define TONE_FRAMES 22050       /* 0.5 s at 44100 Hz */
#define TONE_HALF 50            /* frames per half period: 441 Hz */
#define TONE_AMP 12000

static void wr32(UBYTE *p, ULONG v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static void wr16(UBYTE *p, UWORD v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static int make_wav(const char *path)
{
    static UBYTE body[TONE_FRAMES * 2];
    UBYTE hdr[44];
    ULONG i;
    BPTR fh = Open((STRPTR)path, MODE_NEWFILE);

    if (!fh)
        return 0;
    memcpy(hdr, "RIFF", 4);
    wr32(hdr + 4, 36 + sizeof(body));
    memcpy(hdr + 8, "WAVEfmt ", 8);
    wr32(hdr + 16, 16);
    wr16(hdr + 20, 1);
    wr16(hdr + 22, 1);
    wr32(hdr + 24, 44100);
    wr32(hdr + 28, 88200);
    wr16(hdr + 32, 2);
    wr16(hdr + 34, 16);
    memcpy(hdr + 36, "data", 4);
    wr32(hdr + 40, sizeof(body));
    for (i = 0; i < TONE_FRAMES; i++)
        wr16(body + i * 2, (i / TONE_HALF) & 1 ? TONE_AMP : (UWORD)-TONE_AMP);
    Write(fh, hdr, sizeof(hdr));
    Write(fh, body, sizeof(body));
    Close(fh);
    return 1;
}

/* No redirection in the command: volamos does not parse it (volamos #637). */
static LONG start(const char *cmd)
{
    struct TagItem tags[] = { { SYS_Asynch, TRUE }, { TAG_DONE, 0 } };

    return SystemTagList((STRPTR)cmd, tags);
}

int main(void)
{
    int i;

    if (!make_wav("RAM:tone.wav")) {
        printf("launch: no wav\n");
        return RETURN_FAIL;
    }
    if (start("ARI OUTPUT=ahi:0x00490001")) {
        printf("launch: the server did not start\n");
        return RETURN_FAIL;
    }
    for (i = 0; i < 100; i++) {
        struct MsgPort *p;

        Forbid();
        p = FindPort("ARI");
        Permit();
        if (p) {
            printf("launch: server up after %d polls\n", i);
            break;
        }
        Delay(5);
    }
    if (i == 100) {
        printf("launch: server never appeared\n");
        return RETURN_FAIL;
    }
    Delay(25);
    if (start("AriPlay RAM:tone.wav")) {
        printf("launch: AriPlay did not start\n");
        return RETURN_FAIL;
    }
    Delay(150);                 /* the tone is 0.5 s: this is ample */
    if (start("AriCtl QUIT")) {
        printf("launch: AriCtl did not start\n");
        return RETURN_FAIL;
    }
    Delay(100);
    printf("launch: done\n");
    return RETURN_OK;
}
