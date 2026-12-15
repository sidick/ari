/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriPlay FILE/A,GAIN/N,NAME/K,OUTPUT/N,LOOP/S
 *
 * Plays a WAV, IFF 8SVX or AIFF file through the ARI server. GAIN is a
 * percentage (100 = as recorded, with an 8SVX file's own volume applied);
 * OUTPUT is an output ID (AriCtl LIST), default the default output. Writes
 * straight into the stream's ring, then drains; Ctrl-C stops at once.
 */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <ari/core/audiofile.h>
#include <ari/core/version.h>
#include <ari/private/stackprobe.h>

static const char version[] __attribute__((used)) =
    "$VER: AriPlay " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

/* The command's own stack, swapped in by libnix if the Shell's is smaller
 * (tools/CMakeLists.txt pulls the swap code in; docs/stack.md). */
unsigned long __stack = 8192;

#define TEMPLATE "FILE/A,GAIN/N,NAME/K,OUTPUT/N,LOOP/S"
enum { ARG_FILE, ARG_GAIN, ARG_NAME, ARG_OUTPUT, ARG_LOOP, ARG_COUNT };

/* A file player can afford latency: a deep ring rides out slow reads. */
#define BUFFER_MS 250

struct Library *AriBase;

static int32_t f_read(void *ctx, void *buf, uint32_t n)
{
    return Read((BPTR)ctx, buf, n);
}

static int32_t f_seek(void *ctx, uint32_t offset)
{
    return Seek((BPTR)ctx, offset, OFFSET_BEGINNING) < 0 ? -1 : 0;
}

static void ari_fault(const char *what, LONG err)
{
    Printf((STRPTR)"AriPlay: %s: %s\n", (ULONG)what, (ULONG)AriErrorText(err));
}

/* Signalled when any stream's state changes; checked against ours, to say
 * when the output loses Paula and gets it back (ARIS_SILENCED). */
static ULONG state_mask;
static BOOL silenced;

static void check_silenced(struct AriStream *s)
{
    ULONG state = 0, out = 0;
    char reason[64] = "";

    AriGetAttrs(s->as_ID, ARIA_State, (ULONG)&state, ARIA_Output, (ULONG)&out, TAG_DONE);
    if ((state == ARIS_SILENCED) == silenced)
        return;
    silenced = !silenced;
    if (silenced) {
        AriGetAttrs(out, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason, TAG_DONE);
        Printf((STRPTR)"AriPlay: not heard: %s\n", (ULONG)reason);
    } else {
        PutStr((STRPTR)"AriPlay: heard again\n");
    }
    Flush(Output());
}

static int play(struct AriStream *s, const struct ari_reader *rd,
                const struct ari_audio_info *info, BOOL loop)
{
    ULONG pos = 0, sigs;
    LONG err;

    /* Fill the ring whenever there is room, until the file ends. */
    for (;;) {
        APTR buf;
        ULONG frames;
        int32_t got;

        err = AriGetWriteBuffer(s, &buf, &frames);
        if (err) {
            ari_fault("write", err);
            return RETURN_FAIL;
        }
        if (frames) {
            got = ari_audio_read(rd, info, pos, buf, frames);
            if (got < 0) {
                PrintFault(IoErr(), (STRPTR)"AriPlay");
                return RETURN_FAIL;
            }
            AriCommitWrite(s, got);
            pos += got;
            if ((ULONG)got < frames) {
                if (!loop || pos == 0)
                    break;
                pos = 0;
            }
            /* A ring that never fills (the program cannot keep up) never
             * gets to the Wait below: look at its signals here too. */
            sigs = SetSignal(0, state_mask | SIGBREAKF_CTRL_C);
            if (sigs & state_mask)
                check_silenced(s);
            if (sigs & SIGBREAKF_CTRL_C)
                return RETURN_WARN;
            continue;
        }
        sigs = Wait(s->as_SignalMask | state_mask | SIGBREAKF_CTRL_C);
        if (sigs & state_mask)
            check_silenced(s);
        if (sigs & SIGBREAKF_CTRL_C)
            return RETURN_WARN;
    }

    STACKPROBE("AriPlay", "AriDrainStream", err = AriDrainStream(s, ARIDF_NOWAIT));
    if (err) {
        ari_fault("drain", err);
        return RETURN_FAIL;
    }
    for (;;) {
        ULONG state = ARIS_PLAYING;

        AriGetAttrs(s->as_ID, ARIA_State, (ULONG)&state, ARIA_Error, (ULONG)&err, TAG_DONE);
        if (err) {
            ari_fault("drain", err);
            return RETURN_FAIL;
        }
        if (state == ARIS_DRAINED)
            return RETURN_OK;
        sigs = Wait(s->as_SignalMask | state_mask | SIGBREAKF_CTRL_C);
        if (sigs & state_mask)
            check_silenced(s);
        if (sigs & SIGBREAKF_CTRL_C)
            return RETURN_WARN;
    }
}

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    struct ari_reader rd;
    struct ari_audio_info info;
    struct AriStream *s = NULL;
    BPTR fh = 0;
    LONG err = 0;
    int32_t ferr;
    ULONG gain;
    int rc = RETURN_FAIL;
    APTR notify = NULL;
    BYTE state_bit = -1;

    stackprobe_paint();
    rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"AriPlay");
        return RETURN_FAIL;
    }
    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        PutStr((STRPTR)"AriPlay: cannot open ari.library\n");
        goto done;
    }
    fh = Open((STRPTR)args[ARG_FILE], MODE_OLDFILE);
    if (!fh) {
        PrintFault(IoErr(), (STRPTR)args[ARG_FILE]);
        goto done;
    }
    rd.ctx = (void *)fh;
    rd.read = f_read;
    rd.seek = f_seek;
    ferr = ari_audio_open(&rd, &info);
    if (ferr) {
        Printf((STRPTR)"AriPlay: %s: %s\n", args[ARG_FILE],
               (ULONG)(ferr == ARI_AF_EUNKNOWN ? "not a WAV, 8SVX or AIFF file"
                       : ferr == ARI_AF_EFORMAT ? "a format AriPlay does not play"
                       : "read error or file cut short"));
        goto done;
    }

    if (args[ARG_GAIN] && *(LONG *)args[ARG_GAIN] < 0) {
        PutStr((STRPTR)"AriPlay: GAIN must be 0 or more\n");
        goto done;
    }
    gain = args[ARG_GAIN] ? *(ULONG *)args[ARG_GAIN] : 100;
    /* Percent of the file's own gain, at most 32767 (about 8x). */
    if (gain > 800)
        gain = 800;
    gain = gain * info.gain / 100;
    if (gain > 32767)
        gain = 32767;
    /* Without GAIN, and at the file's unity gain, the server may apply a
     * gain saved for the stream's name (ENV:ARI/Streams). */
    STACKPROBE("AriPlay", "AriOpenStream",
    s = AriOpenStream(ARIA_Format, info.format,
                      ARIA_Rate, info.rate,
                      args[ARG_GAIN] || gain != ARI_GAIN_UNITY ? ARIA_Gain : TAG_IGNORE, gain,
                      ARIA_BufferMs, BUFFER_MS,
                      ARIA_Name, args[ARG_NAME] ? args[ARG_NAME]
                                                : (LONG)FilePart((STRPTR)args[ARG_FILE]),
                      ARIA_Output, args[ARG_OUTPUT] ? *(ULONG *)args[ARG_OUTPUT] : 0,
                      ARIA_Error, (ULONG)&err,
                      TAG_DONE));
    if (!s) {
        ari_fault("cannot open a stream", err);
        goto done;
    }
    /* Not fatal without it: the player only stays quiet about Paula. */
    state_bit = AllocSignal(-1);
    if (state_bit >= 0)
        STACKPROBE("AriPlay", "AriAddNotify",
        notify = AriAddNotify(ARIN_Task, (ULONG)FindTask(NULL), ARIN_SignalBit, state_bit,
                              ARIN_Events, ARINF_STATE, ARIN_Types, 1UL << ARIOT_STREAM,
                              TAG_DONE));
    if (notify) {
        state_mask = 1UL << state_bit;
        check_silenced(s);
    }
    rc = play(s, &rd, &info, args[ARG_LOOP] != 0);
    if (rc == RETURN_WARN)
        PrintFault(ERROR_BREAK, (STRPTR)"AriPlay");

done:
    if (notify)
        AriRemNotify(notify);
    if (state_bit >= 0)
        FreeSignal(state_bit);
    if (s)
        STACKPROBE("AriPlay", "AriCloseStream", AriCloseStream(s));
    if (fh)
        Close(fh);
    if (AriBase)
        CloseLibrary(AriBase);
    FreeArgs(rda);
    stackprobe_report("AriPlay", "command");
    return rc;
}
