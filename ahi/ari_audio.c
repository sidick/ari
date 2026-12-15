/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * DEVS:AHI/ari.audio: an AHI driver that plays through the ARI server
 * (docs/proposal.md, "ari.audio"; docs/phase4.md).
 *
 * Each AHI allocation becomes one ARI stream: low-level AHI programs each
 * get their own, and an AHI device unit gets one for all its users. AHI
 * mixes (AHISF_MIXING) and the driver paces it (AHISF_TIMING): a puller
 * process per allocation calls AHI's player and mixer hooks whenever the
 * stream has room for another pass, and writes the result to the stream.
 *
 * Built without startup code, like ari.library. lib_Version is 4, which
 * AHI 4 requires (it refuses drivers newer than itself); AHI 6 accepts it
 * too. Only the v4 interface is used: the raw PreTimer/PostTimer function
 * pointers, which both generations fill in. The library opens without
 * the server, so AHI prefs lists the modes; allocation needs the server.
 */

#include <string.h>

#include <devices/ahi.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/execbase.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <libraries/ahi_sub.h>
#include <utility/hooks.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <ari/core/version.h>
#include <ari/private/stackprobe.h>

#define REG(r, arg) arg __asm(#r)

/* Returning -1 if run as a program. Must be the first code in the file:
 * the file is compiled with -fno-toplevel-reorder and linked first. */
__asm__(".text\n\tmoveq #-1,d0\n\trts\n");

#define LIB_VERSION   4         /* AHI 4 refuses drivers above its own version */
#define LIB_REVISION  1
#define STR_(x) #x
#define STR(x) STR_(x)
#define LIB_VERSTR STR(LIB_VERSION) "." STR(LIB_REVISION)

/* Above ahi.device's unit process (50): AHI 4.18's unit busy-waits after
 * starting a write until the mixer has begun it, so a puller below it
 * would never mix. Real drivers mix in an interrupt or at 127. */
#define PULLER_PRI    60
#define SERVER_PRI    10        /* the ARI server's (server/server.h) */
#define PULLER_STACK  16384     /* AHI's player hook runs on it */
#define WATERMARK_MS  20        /* mix another pass below this much in the stream */
#define NAME_LEN      32

struct DriverBase {
    struct Library lib;
    UWORD pad;
    BPTR seglist;
};

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *AriBase;        /* opened by each puller; the same base for all */

static const char lib_name[] = "ari.audio";
static const char lib_id[] = "ari.audio " LIB_VERSTR " (" ARI_BUILD_DATE ")";
static const char lib_ver[] __attribute__((used)) =
    "$VER: ari.audio " LIB_VERSTR " (" ARI_BUILD_DATE ")";

/* The rates offered; AllocAudio rounds to the nearest. */
static const ULONG freqs[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000 };
#define NFREQS (sizeof(freqs) / sizeof(freqs[0]))

/* One AHI allocation, on ahiac_DriverData. */
struct alloc {
    struct AHIAudioCtrlDrv *ac;
    char name[NAME_LEN];        /* for the stream: the allocating program */
    struct Process *puller;
    struct Message start;       /* to the puller; replied once it runs */
    struct Message stop;        /* to the puller; replied as it exits */
    LONG started;               /* the puller's answer to start */
    struct Task *kick_task;     /* the puller, while kick_mask is set */
    ULONG kick_mask;            /* asks the puller for a pass ahead (kick()) */
    UBYTE *mix;                 /* ahiac_BuffSize bytes */
    ULONG mix_frame;            /* bytes per frame from AHI's mixer */
    ULONG out_frame;            /* bytes per frame to the stream */
    ULONG max_frames;
    UBYTE hifi, stereo;
};

/* ---- calling AHI -------------------------------------------------------
 *
 * Hooks are entered with a0 = hook, a2 = the AHIAudioCtrlDrv, a1 = the
 * message; AHI's player hook keeps only d2-d7/a2-a6. The v4 timer
 * functions take a2 and return a BOOL in d0. These calls save what C
 * needs kept. */

ULONG call_hook(struct Hook *h, struct AHIAudioCtrlDrv *ac, APTR msg);
ULONG call_timer(APTR fn, struct AHIAudioCtrlDrv *ac);

__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _call_hook\n"
    "_call_hook:\n"
    "       movem.l d2-d7/a2-a6,-(sp)\n"
    "       move.l  48(sp),a0\n"
    "       move.l  52(sp),a2\n"
    "       move.l  56(sp),a1\n"
    "       move.l  8(a0),a5\n"             /* h_Entry */
    "       jsr     (a5)\n"
    "       movem.l (sp)+,d2-d7/a2-a6\n"
    "       rts\n"
    "       .globl  _call_timer\n"
    "_call_timer:\n"
    "       movem.l d2-d7/a2-a6,-(sp)\n"
    "       move.l  48(sp),a0\n"
    "       move.l  52(sp),a2\n"
    "       jsr     (a0)\n"
    "       movem.l (sp)+,d2-d7/a2-a6\n"
    "       rts\n");

/* AHIsub_Disable/Enable: AHI changes channel data between them, from any
 * task and from inside the player hook, and a v4 host expects every
 * register kept. The puller mixes under Forbid(), so Forbid() here keeps
 * other tasks out of a pass.
 *
 * Enable also lets the puller mix one pass ahead of the server when the
 * caller is above the server's priority. AHI 4.18's device unit (priority
 * 50) starts a write between Disable and Enable and then busy-waits until
 * the mixer has begun it, which starves the server; without a pass that
 * does not wait for the server, nothing would run again. */
void drv_disable(void);
void drv_enable(void);

void kick(REG(a2, struct AHIAudioCtrlDrv *ac))
{
    struct alloc *a = ac->ahiac_DriverData;
    struct Task *me = SysBase->ThisTask;

    if (!a || me->tc_Node.ln_Pri <= SERVER_PRI)
        return;
    Disable();                  /* the puller clears kick_mask as it exits */
    if (a->kick_mask && me != a->kick_task)
        Signal(a->kick_task, a->kick_mask);
    Enable();
}

__asm__(
    "       .text\n"
    "       .even\n"
    "       .globl  _drv_disable\n"
    "_drv_disable:\n"
    "       move.l  a6,-(sp)\n"
    "       move.l  4.w,a6\n"
    "       jsr     -132(a6)\n"             /* Forbid */
    "       move.l  (sp)+,a6\n"
    "       rts\n"
    "       .globl  _drv_enable\n"
    "_drv_enable:\n"
    "       movem.l d0-d1/a0-a1/a6,-(sp)\n"
    "       move.l  4.w,a6\n"
    "       jsr     -138(a6)\n"             /* Permit */
    "       jsr     _kick\n"                /* a2 is still the AHIAudioCtrlDrv */
    "       movem.l (sp)+,d0-d1/a0-a1/a6\n"
    "       rts\n");

/* One pass of AHI's mixer into a->mix, converted to 16-bit; returns the
 * bytes to write. Order as the autodoc gives it: player, pre-timer,
 * mixer (unless the pre-timer says skip), post-timer. */
static ULONG mix_pass(struct alloc *a)
{
    struct AHIAudioCtrlDrv *ac = a->ac;
    ULONG frames, i, skip = 0;

    Forbid();
    call_hook(ac->ahiac_PlayerFunc, ac, NULL);
    if (ac->ahiac_PreTimer)
        skip = (UWORD)call_timer((APTR)ac->ahiac_PreTimer, ac) != 0;
    /* Read after the player hook: it may change the player rate, and with
     * it the pass length. */
    frames = ac->ahiac_BuffSamples;
    if (frames > a->max_frames) {
        frames = a->max_frames;     /* more than ahiac_BuffSize holds: not mixed */
        skip = 1;
    }
    if (skip)
        memset(a->mix, 0, frames * a->mix_frame);
    else
        call_hook(ac->ahiac_MixerFunc, ac, a->mix);
    if (ac->ahiac_PostTimer)
        call_timer((APTR)ac->ahiac_PostTimer, ac);
    Permit();

    if (a->hifi) {              /* 32-bit to 16-bit, in place */
        const LONG *src = (const LONG *)a->mix;
        WORD *dst = (WORD *)a->mix;
        ULONG n = frames * (a->stereo ? 2 : 1);

        for (i = 0; i < n; i++)
            dst[i] = (WORD)(src[i] >> 16);
    }
    return frames * a->out_frame;
}

/* ---- the puller ---------------------------------------------------------- */

/* Waits up to us microseconds for any of mask; returns those that came. */
static ULONG timed_wait(struct timerequest *tr, ULONG us, ULONG mask)
{
    ULONG tmask = 1UL << tr->tr_node.io_Message.mn_ReplyPort->mp_SigBit, sigs;

    tr->tr_node.io_Command = TR_ADDREQUEST;
    tr->tr_time.tv_secs = us / 1000000;
    tr->tr_time.tv_micro = us % 1000000;
    SendIO(&tr->tr_node);
    sigs = Wait(mask | tmask) & mask;
    if (!CheckIO(&tr->tr_node))
        AbortIO(&tr->tr_node);
    WaitIO(&tr->tr_node);
    SetSignal(0, tmask);
    return sigs;
}

static void puller_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct Message *m;
    struct alloc *a;
    struct AriStream *s = NULL;
    struct Library *ari;
    ULONG pmask = 1UL << me->pr_MsgPort.mp_SigBit, smask, kmask, pend = 0, off = 0;
    ULONG produced = 0, wm_frames = 0, empty = 0;
    LONG err;
    BYTE kbit = AllocSignal(-1);
    int want = 1, closed = 0, ahead = 0;
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
    int timer = tr && OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, &tr->tr_node, 0) == 0;

    stackprobe_paint();
    WaitPort(&me->pr_MsgPort);
    m = GetMsg(&me->pr_MsgPort);
    a = (struct alloc *)((UBYTE *)m - offsetof(struct alloc, start));
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (ari && timer && kbit >= 0) {
        AriBase = ari;
        s = AriOpenStream(ARIA_Format, a->stereo ? ARIFMT_S16_STEREO : ARIFMT_S16_MONO,
                          ARIA_Rate, a->ac->ahiac_MixFreq,
                          ARIA_BufferMs, WATERMARK_MS + 2 * (a->max_frames * 1000 /
                                                             a->ac->ahiac_MixFreq) + 20,
                          ARIA_WatermarkMs, WATERMARK_MS,
                          ARIA_Name, (ULONG)a->name,
                          ARIA_Error, (ULONG)&err,
                          TAG_DONE);
    }
    a->started = s != NULL;
    if (!s)
        goto out;               /* m is the start message */
    smask = s->as_SignalMask;
    wm_frames = WATERMARK_MS * a->ac->ahiac_MixFreq / 1000;
    kmask = 1UL << kbit;
    a->kick_task = &me->pr_Task;
    a->kick_mask = kmask;
    ReplyMsg(m);

    for (;;) {
        ULONG sigs;

        if (closed) {
            /* The server has gone. AHI's player keeps running in time,
             * unheard: AHI 4.18's device units wait for the mixer. */
            ULONG n = mix_pass(a) / a->out_frame;

            if (timed_wait(tr, n * 1000 / a->ac->ahiac_MixFreq * 1000, pmask) &&
                (m = GetMsg(&me->pr_MsgPort)) != NULL)
                break;
            continue;
        }
        /* A pass each time the server asks, and more of them while they
         * are shorter than its watermark: a player above 50 Hz mixes less
         * than a quantum per pass and would starve the stream. */
        if (!pend && (want || produced < wm_frames)) {
            pend = mix_pass(a);
            produced += pend / a->out_frame;
            /* AHI's HiFi mode sometimes makes a pass of no frames; many in
             * a row must not keep the loop from waiting. */
            empty = pend ? 0 : empty + 1;
            if (empty >= 16)
                produced = wm_frames;
            off = 0;
        }
        if (pend) {
            LONG n = AriWriteStream(s, a->mix + off, pend / a->out_frame, 0);

            if (n < 0) {
                closed = 1;
                pend = 0;
                continue;
            }
            off += n * a->out_frame;
            pend -= n * a->out_frame;
        }
        /* Another pass each time the server finds the stream below its
         * watermark; it says so every quantum until it is above. A kick
         * gets a pass ahead (kick()). Another kick before the server next
         * asks waits for the server for a pass and 40 ms: a server that
         * is only ahead asks by then, and the pass is its own; one that is
         * starved does not, and the puller mixes anyway. The wait is on a
         * timer, so the server's signal is heard at once. */
        want = 0;
        if (!pend && produced < wm_frames)
            continue;
        if (!pend)
            SetSignal(0, smask);    /* a signal from before this write is stale */
        sigs = Wait(smask | pmask | kmask);
        if (!(sigs & smask) && (sigs & kmask) && ahead)
            sigs |= timed_wait(tr, a->ac->ahiac_BuffSamples * 1000 / a->ac->ahiac_MixFreq * 1000 +
                               40000, smask | pmask);
        if (sigs & smask) {
            want = 1;
            ahead = 0;
            produced = 0;
        } else if (sigs & kmask) {
            want = 1;
            ahead = 1;
        }
        if ((sigs & pmask) && (m = GetMsg(&me->pr_MsgPort)) != NULL)
            break;              /* the stop message */
    }
    Disable();
    a->kick_mask = 0;
    Enable();
    AriCloseStream(s);

out:
    if (timer)
        CloseDevice(&tr->tr_node);
    DeleteIORequest(&tr->tr_node);
    DeleteMsgPort(tport);
    if (kbit >= 0)
        FreeSignal(kbit);
    if (ari)
        CloseLibrary(ari);
    stackprobe_report("ari.audio", "puller");
    Forbid();                   /* gone before the code can be unloaded */
    ReplyMsg(m);
}

/* Sends msg to the puller and waits for the reply, on a port that needs
 * no allocation, so starting and stopping cannot fail: it uses exec's
 * SIGB_SINGLE, which is free between such waits. */
static void ask_puller(struct alloc *a, struct Message *msg)
{
    struct MsgPort port;

    memset(&port, 0, sizeof(port));
    port.mp_Node.ln_Type = NT_MSGPORT;
    port.mp_Flags = PA_SIGNAL;
    port.mp_SigBit = SIGB_SINGLE;
    port.mp_SigTask = FindTask(NULL);
    port.mp_MsgList.lh_Head = (struct Node *)&port.mp_MsgList.lh_Tail;
    port.mp_MsgList.lh_TailPred = (struct Node *)&port.mp_MsgList.lh_Head;
    SetSignal(0, SIGF_SINGLE);
    msg->mn_Node.ln_Type = NT_MESSAGE;
    msg->mn_ReplyPort = &port;
    msg->mn_Length = sizeof(*msg);
    PutMsg(&a->puller->pr_MsgPort, msg);
    WaitPort(&port);
    GetMsg(&port);
}

static void stop_puller(struct alloc *a)
{
    if (!a->puller)
        return;
    ask_puller(a, &a->stop);
    a->puller = NULL;
}

/* ---- the driver interface ----------------------------------------------- */

static ULONG nearest_freq(ULONG f)
{
    ULONG i, best = 0;

    for (i = 1; i < NFREQS; i++)
        if ((f > freqs[i] ? f - freqs[i] : freqs[i] - f) <
            (f > freqs[best] ? f - freqs[best] : freqs[best] - f))
            best = i;
    return best;
}

static ULONG DrvAllocAudio(REG(a1, struct TagItem *tags), REG(a2, struct AHIAudioCtrlDrv *ac),
                           REG(a6, struct DriverBase *base))
{
    struct alloc *a;
    struct Process *me = (struct Process *)FindTask(NULL);
    const char *task_name = me->pr_Task.tc_Node.ln_Name;

    (void)tags;
    (void)base;
    a = AllocVec(sizeof(*a), MEMF_PUBLIC | MEMF_CLEAR);
    ac->ahiac_DriverData = a;
    if (!a)
        return AHISF_ERROR;
    a->ac = ac;
    /* Device units allocate from ahi.device's own process ("ahi.device"
     * in AHI 4, "ahi.device Unit Process" in 6). */
    if (task_name && !strncmp(task_name, "ahi.device", 10))
        strcpy(a->name, "AHI device unit");
    else if (me->pr_Task.tc_Node.ln_Type == NT_PROCESS && me->pr_CLI &&
             ((struct CommandLineInterface *)BADDR(me->pr_CLI))->cli_CommandName) {
        /* A Shell command: its own name, not the Shell's. */
        const UBYTE *b = BADDR(((struct CommandLineInterface *)
                                BADDR(me->pr_CLI))->cli_CommandName);
        ULONG n = b[0] < NAME_LEN - 1 ? b[0] : NAME_LEN - 1;
        const char *file;

        memcpy(a->name, b + 1, n);
        file = (const char *)FilePart((STRPTR)a->name);
        memmove(a->name, file, strlen(file) + 1);
    } else if (task_name)
        strncpy(a->name, task_name, NAME_LEN - 1);
    if (!a->name[0])
        strcpy(a->name, "AHI");
    ac->ahiac_MixFreq = freqs[nearest_freq(ac->ahiac_MixFreq)];

    /* Start the server if it is not running; without one, nothing to play
     * to. (The base is the same for every opener; pullers set it too.) */
    {
        struct Library *ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
        LONG err = ARIERR_NOSERVER;

        if (ari) {
            AriBase = ari;
            err = AriStartServer();
            CloseLibrary(ari);
        }
        if (err)
            return AHISF_ERROR;
    }
    return AHISF_MIXING | AHISF_TIMING | AHISF_KNOWSTEREO | AHISF_KNOWHIFI;
}

static void DrvStop(REG(d0, ULONG flags), REG(a2, struct AHIAudioCtrlDrv *ac),
                    REG(a6, struct DriverBase *base));

static void DrvFreeAudio(REG(a2, struct AHIAudioCtrlDrv *ac), REG(a6, struct DriverBase *base))
{
    if (ac->ahiac_DriverData) {
        DrvStop(AHISF_PLAY | AHISF_RECORD, ac, base);
        FreeVec(ac->ahiac_DriverData);
        ac->ahiac_DriverData = NULL;
    }
}

static ULONG DrvStart(REG(d0, ULONG flags), REG(a2, struct AHIAudioCtrlDrv *ac),
                      REG(a6, struct DriverBase *base))
{
    struct alloc *a = ac->ahiac_DriverData;

    if (flags & AHISF_RECORD)
        return AHIE_UNKNOWN;    /* playback only */
    if (!(flags & AHISF_PLAY))
        return AHIE_OK;
    DrvStop(AHISF_PLAY, ac, base);
    switch (ac->ahiac_BuffType) {
    case AHIST_M16S: a->mix_frame = 2; a->stereo = 0; a->hifi = 0; break;
    case AHIST_S16S: a->mix_frame = 4; a->stereo = 1; a->hifi = 0; break;
    case AHIST_M32S: a->mix_frame = 4; a->stereo = 0; a->hifi = 1; break;
    case AHIST_S32S: a->mix_frame = 8; a->stereo = 1; a->hifi = 1; break;
    default:
        return AHIE_BADSAMPLETYPE;
    }
    a->out_frame = a->stereo ? 4 : 2;
    a->max_frames = ac->ahiac_BuffSize / a->mix_frame;
    a->mix = AllocVec(ac->ahiac_BuffSize, MEMF_PUBLIC);
    if (a->mix)
        a->puller = CreateNewProcTags(NP_Entry, (ULONG)puller_main, NP_Name, (ULONG)"ari.audio",
                                      NP_Priority, PULLER_PRI, NP_StackSize, PULLER_STACK,
                                      TAG_DONE);
    if (!a->puller) {
        if (a->mix)
            FreeVec(a->mix);
        a->mix = NULL;
        return AHIE_NOMEM;
    }
    ask_puller(a, &a->start);
    if (!a->started) {          /* no stream (no server), or no timer or signal */
        a->puller = NULL;
        FreeVec(a->mix);
        a->mix = NULL;
        return AHIE_UNKNOWN;
    }
    return AHIE_OK;
}

static void DrvStop(REG(d0, ULONG flags), REG(a2, struct AHIAudioCtrlDrv *ac),
                    REG(a6, struct DriverBase *base))
{
    struct alloc *a = ac->ahiac_DriverData;

    (void)base;
    if (!a || !(flags & AHISF_PLAY))
        return;
    stop_puller(a);
    if (!a->puller && a->mix) {
        FreeVec(a->mix);
        a->mix = NULL;
    }
}

/* The puller reads ahiac_BuffSamples and the hooks on every pass. */
static void DrvUpdate(REG(d0, ULONG flags), REG(a2, struct AHIAudioCtrlDrv *ac),
                      REG(a6, struct DriverBase *base))
{
    (void)flags;
    (void)ac;
    (void)base;
}

/* SetVol, SetFreq, SetSound, SetEffect, LoadSound, UnloadSound: AHI's own
 * mixer does these. */
static ULONG DrvUnknown(void)
{
    return AHIS_UNKNOWN;
}

static LONG DrvGetAttr(REG(d0, ULONG attr), REG(d1, LONG arg), REG(d2, LONG def),
                       REG(a1, struct TagItem *tags), REG(a2, struct AHIAudioCtrlDrv *ac),
                       REG(a6, struct DriverBase *base))
{
    (void)tags;
    (void)ac;
    (void)base;
    switch (attr) {
    case AHIDB_Bits:
        return 16;
    case AHIDB_Frequencies:
        return NFREQS;
    case AHIDB_Frequency:
        return arg >= 0 && (ULONG)arg < NFREQS ? (LONG)freqs[arg] : def;
    case AHIDB_Index:
        return (LONG)nearest_freq((ULONG)arg);
    case AHIDB_Author:
        return (LONG)"The ARI authors";
    case AHIDB_Copyright:
        return (LONG)"MPL-2.0";
    case AHIDB_Version:
        return (LONG)lib_id;
    case AHIDB_Annotation:
        return (LONG)"Plays through the ARI audio server, one stream per program.";
    case AHIDB_Record:
    case AHIDB_FullDuplex:
        return FALSE;
    case AHIDB_Realtime:
        return TRUE;
    case AHIDB_Outputs:
        return 1;
    case AHIDB_Output:
        return (LONG)"ARI";
    default:
        return def;
    }
}

static LONG DrvHardwareControl(REG(d0, ULONG attr), REG(d1, LONG arg),
                               REG(a2, struct AHIAudioCtrlDrv *ac),
                               REG(a6, struct DriverBase *base))
{
    (void)attr;
    (void)arg;
    (void)ac;
    (void)base;
    return 0;                   /* gain and mute belong to ARI's stream */
}

/* ---- library housekeeping ----------------------------------------------- */

static BPTR LibExpunge(REG(a6, struct DriverBase *base))
{
    BPTR seglist;

    if (base->lib.lib_OpenCnt) {
        base->lib.lib_Flags |= LIBF_DELEXP;
        return 0;
    }
    seglist = base->seglist;
    Remove(&base->lib.lib_Node);
    CloseLibrary((struct Library *)DOSBase);
    FreeMem((UBYTE *)base - base->lib.lib_NegSize,
            base->lib.lib_NegSize + base->lib.lib_PosSize);
    return seglist;
}

static struct DriverBase *LibOpen(REG(a6, struct DriverBase *base))
{
    base->lib.lib_OpenCnt++;
    base->lib.lib_Flags &= ~LIBF_DELEXP;
    return base;
}

static BPTR LibClose(REG(a6, struct DriverBase *base))
{
    if (--base->lib.lib_OpenCnt == 0 && (base->lib.lib_Flags & LIBF_DELEXP))
        return LibExpunge(base);
    return 0;
}

static ULONG LibReserved(void)
{
    return 0;
}

static struct DriverBase *LibInit(REG(d0, struct DriverBase *base), REG(a0, BPTR seglist),
                                  REG(a6, struct ExecBase *sysbase))
{
    SysBase = sysbase;
    base->lib.lib_Node.ln_Type = NT_LIBRARY;
    base->lib.lib_Node.ln_Name = (char *)lib_name;
    base->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    base->lib.lib_Version = LIB_VERSION;
    base->lib.lib_Revision = LIB_REVISION;
    base->lib.lib_IdString = (APTR)lib_id;
    base->seglist = seglist;
    DOSBase = (struct DosLibrary *)OpenLibrary((STRPTR)"dos.library", 37);
    if (!DOSBase) {
        FreeMem((UBYTE *)base - base->lib.lib_NegSize,
                base->lib.lib_NegSize + base->lib.lib_PosSize);
        return NULL;
    }
    return base;
}

/* The four standard vectors, then AHI's driver functions in ahi_sub_lib.sfd
 * order. */
static const APTR functions[] = {
    (APTR)LibOpen,
    (APTR)LibClose,
    (APTR)LibExpunge,
    (APTR)LibReserved,
    (APTR)DrvAllocAudio,
    (APTR)DrvFreeAudio,
    (APTR)drv_disable,
    (APTR)drv_enable,
    (APTR)DrvStart,
    (APTR)DrvUpdate,
    (APTR)DrvStop,
    (APTR)DrvUnknown,           /* SetVol */
    (APTR)DrvUnknown,           /* SetFreq */
    (APTR)DrvUnknown,           /* SetSound */
    (APTR)DrvUnknown,           /* SetEffect */
    (APTR)DrvUnknown,           /* LoadSound */
    (APTR)DrvUnknown,           /* UnloadSound */
    (APTR)DrvGetAttr,
    (APTR)DrvHardwareControl,
    (APTR)-1
};

static const ULONG init_table[] = {
    sizeof(struct DriverBase),
    (ULONG)functions,
    0,
    (ULONG)LibInit
};

static const struct Resident romtag __attribute__((used)) = {
    RTC_MATCHWORD,
    (struct Resident *)&romtag,
    (APTR)(&romtag + 1),
    RTF_AUTOINIT,
    LIB_VERSION,
    NT_LIBRARY,
    0,
    (char *)lib_name,
    (char *)lib_id,
    (APTR)init_table
};
