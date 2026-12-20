/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * DEVS:ahi.device: ARI's own AHI device (docs/proposal.md, "ahi.device";
 * docs/phase6.md). Written from AHI's published interface (the autodocs,
 * the developer guide and the FD), not from AHI's source.
 *
 * It reports version 4. A low-level program (AHI_NO_UNIT) gets one ARI
 * stream per AHI_AllocAudio(): a puller process calls the program's
 * player hook at the player frequency, mixes the channels with the core's
 * channel mixer (core/src/chmix.c) and writes the result to the stream.
 * No audio driver is involved.
 *
 * Not built yet: the device interface (units 0 to 3), the mode requester,
 * the mode file reader. See docs/phase6.md.
 *
 * Built without startup code, like ari.library and ari.audio: this file
 * holds the ROMTag and the function table, and its first code returns -1
 * if it is run as a program.
 */

#include <stddef.h>
#include <string.h>

#include <devices/ahi.h>
#include <devices/newstyle.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/execbase.h>
#include <exec/errors.h>
#include <exec/io.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <exec/semaphores.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>

#include <stdarg.h>

#include <ari/core/chmix.h>
#include <ari/core/clip.h>
#include <ari/core/fmt.h>
#include <ari/core/log.h>
#include <ari/core/prefs.h>
#include <ari/core/version.h>
#include <ari/private/stackprobe.h>

#include "ahi_internal.h"

#define REG(r, arg) arg __asm(#r)

/* Returning -1 if run as a program. Must be the first code in the file:
 * the file is compiled with -fno-toplevel-reorder and linked first. */
__asm__(".text\n\tmoveq #-1,d0\n\trts\n");

#define DEV_VERSION   4         /* what we say we are: the AHI 4 interface */
#define DEV_REVISION  1
#define STR_(x) #x
#define STR(x) STR_(x)
#define DEV_VERSTR STR(DEV_VERSION) "." STR(DEV_REVISION)

#define PULLER_PRI    60        /* above the unit processes of stock AHI, as ari.audio */
#define PULLER_STACK  16384     /* the program's player and sound hooks run on it */
#define WATERMARK_MS  20        /* mix another block below this much in the stream */
#define NAME_LEN      32
#define MAX_CHANNELS  32
#define MAX_SOUNDS    1024
#define BLOCK         1024      /* frames mixed at once */
#define DEFAULT_FREQ  22050
#define DEFAULT_TICK_HZ 50      /* block length when the program has no player hook */

struct DevBase {
    struct Library lib;
    UWORD pad;
    BPTR seglist;
};

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *UtilityBase;
struct Library *AriBase;        /* opened by each puller; the same base for all */
struct Device *TimerBase;       /* for the event log's clock (ReadEClock) */
static struct timerequest timer_io;

static const char dev_name[] = "ahi.device";
static const char dev_id[] = "ahi.device " DEV_VERSTR " (" ARI_BUILD_DATE ")";
static const char dev_ver[] __attribute__((used)) =
    "$VER: ahi.device " DEV_VERSTR " (" ARI_BUILD_DATE ")";

/* ---- the event log --------------------------------------------------------
 * While the server's log is on (include/ari/private/logfile.h: one switch
 * for both), a line into its shared ring, on its clock, from whatever
 * context the call comes in; the server's logger process writes the
 * file. Nothing here does I/O, so a caller under a semaphore or in an
 * interrupt is fine. The lines are prefixed "ahi.device:". */

#include <ari/private/logfile.h>

/* Errors handed to programs are logged three a second, then counted; the
 * count goes out with the next line of any kind, or at a close. The
 * counters are kept under Forbid(), as any task may come here. */
static ULONG err_sec, err_count;

/* The count over the budget of a past second, if any, under Forbid(). */
static ULONG errors_over(struct ari_logshare *s)
{
    ULONG now = (ULONG)(ari_logshare_now_ms(s) / 1000), over = 0;

    if (now != err_sec) {
        over = err_count > 3 ? err_count - 3 : 0;
        err_sec = now;
        err_count = 0;
    }
    return over;
}

static void dev_log_flush(void)
{
    struct ari_logshare *s;
    ULONG over;

    if (!TimerBase)
        return;
    Forbid();
    s = ari_logshare_find();
    over = s ? errors_over(s) : 0;
    Permit();
    if (over)
        ari_logshare_line("ahi.device: (%lu similar errors in that second not logged)", over);
}

static void dev_log(const char *fmt, ...)
{
    va_list ap;

    dev_log_flush();
    va_start(ap, fmt);
    ari_logshare_vlinep("ahi.device: ", fmt, ap);
    va_end(ap);
}

static void dev_log_error(const char *fmt, ...)
{
    struct ari_logshare *s;
    ULONG over = 0;
    int ok;
    va_list ap;

    if (!TimerBase)
        return;
    Forbid();
    s = ari_logshare_find();
    if (!s) {
        Permit();
        return;
    }
    over = errors_over(s);
    ok = ++err_count <= 3;
    Permit();
    if (over)
        ari_logshare_line("ahi.device: (%lu similar errors in that second not logged)", over);
    if (!ok)
        return;
    va_start(ap, fmt);
    ari_logshare_vlinep("ahi.device: ", fmt, ap);
    va_end(ap);
}

/* ---- the modes ---------------------------------------------------------- */

/* The same IDs as ari.audio's, so that a mode saved for one is a mode of
 * the other (hardware ID 0x48; docs/phase4.md). The default is the first. */
struct mode {
    ULONG id;
    const char *name;
    UBYTE stereo, hifi;
};

static const struct mode modes[] = {
    { 0x00480001, "ARI:16 bit stereo++", 1, 0 },
    { 0x00480002, "ARI:16 bit mono", 0, 0 },
    { 0x00480003, "ARI:HiFi 16 bit stereo++", 1, 1 },
    { 0x00480004, "ARI:HiFi 16 bit mono", 0, 1 },
};
#define NMODES (sizeof(modes) / sizeof(modes[0]))

/* The rates offered; AllocAudio rounds to the nearest. */
static const ULONG freqs[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000 };
#define NFREQS (sizeof(freqs) / sizeof(freqs[0]))

static const struct mode *mode_by_id(ULONG id)
{
    ULONG i;

    for (i = 0; i < NMODES; i++)
        if (modes[i].id == id)
            return &modes[i];
    return NULL;
}

static ULONG nearest_freq(ULONG f)
{
    ULONG i, best = 0;

    for (i = 1; i < NFREQS; i++)
        if ((f > freqs[i] ? f - freqs[i] : freqs[i] - f) <
            (f > freqs[best] ? f - freqs[best] : freqs[best] - f))
            best = i;
    return best;
}

/* ---- the unit settings ---------------------------------------------------
 *
 * ENV:ARI/Units (core/prefs.h): per unit, and for the low-level interface
 * (the defaults for AHI_DEFAULT_ID and AHI_DEFAULT_FREQ), the mode, the
 * rate, the channels a write is scaled by, and the output. Read each time
 * a unit is opened or an allocation made; what a file does not give is
 * AHI's own default. */

#define UNITS_FILE    "ENV:ARI/Units"
#define UNITS_MAX     2048      /* bytes of the file read */
#define DEF_CHANNELS  4

static void read_unit_prefs(ULONG unit, struct ari_prefs_unit *out)
{
    struct ari_prefs *p;
    BPTR fh;

    memset(out, 0, sizeof(*out));
    out->mode = modes[0].id;
    out->rate = DEFAULT_FREQ;
    out->channels = DEF_CHANNELS;
    if (unit >= ARI_PREFS_UNITS)
        return;
    p = AllocVec(sizeof(*p) + UNITS_MAX, MEMF_PUBLIC);
    if (!p)
        return;
    ari_prefs_init(p);
    fh = Open((STRPTR)UNITS_FILE, MODE_OLDFILE);
    if (fh) {
        char err[64];
        LONG n = Read(fh, p + 1, UNITS_MAX);

        Close(fh);
        if (n == UNITS_MAX) {           /* cut short: drop the line it cut */
            while (n > 0 && ((const char *)(p + 1))[n - 1] != '\n')
                n--;
        }
        if (n > 0)
            ari_prefs_parse_units(p, (const char *)(p + 1), (ULONG)n, err);
    }
    if ((p->unit[unit].have & ARI_UNIT_MODE) && mode_by_id(p->unit[unit].mode))
        out->mode = p->unit[unit].mode;
    if (p->unit[unit].have & ARI_UNIT_RATE)
        out->rate = freqs[nearest_freq(p->unit[unit].rate)];
    if (p->unit[unit].have & ARI_UNIT_CHANNELS)
        out->channels = p->unit[unit].channels;
    if (p->unit[unit].have & ARI_UNIT_OUTPUT)
        memcpy(out->output, p->unit[unit].output, sizeof(out->output));
    out->output[sizeof(out->output) - 1] = 0;
    FreeVec(p);
}

/* AHI_DEFAULT_ID is the low-level entry's mode. */
static const struct mode *find_mode(ULONG id)
{
    if (id == AHI_DEFAULT_ID) {
        struct ari_prefs_unit u;

        read_unit_prefs(ARI_UNIT_LOWLEVEL, &u);
        return mode_by_id(u.mode);
    }
    return mode_by_id(id);
}

/* The ID of the output of that name, 0 (the default output) if there is
 * none or no name. Needs AriBase. */
static ULONG resolve_output(const char *want)
{
    char name[ARI_NAME_LEN];
    ULONG id = 0;
    LONG err = 0;

    if (!want[0])
        return 0;
    while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        name[0] = 0;
        AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name, TAG_DONE);
        if (ari_prefs_same_name(name, want))
            return id;
    }
    return 0;
}

/* What the requester needs of the device (ahi_internal.h). */
ULONG ahi_mode_count(void)
{
    return NMODES;
}

void ahi_mode_info(ULONG index, struct ahi_mode_info *out)
{
    out->id = modes[index].id;
    out->name = modes[index].name;
}

ULONG ahi_freq_count(void)
{
    return NFREQS;
}

ULONG ahi_freq(ULONG index)
{
    return freqs[index < NFREQS ? index : NFREQS - 1];
}

ULONG ahi_freq_index(ULONG freq)
{
    return nearest_freq(freq);
}

/* ---- programs that go, and servers that go ---------------------------------
 *
 * AmigaOS closes nothing for a program that exits: a program that never
 * freed its audio or closed its unit leaves our puller task running, mixing
 * for nobody, with a stream in the server. Each puller notices when the
 * task that allocated or opened has gone, closes its stream and ends. The
 * memory stays as it is: another task may still hold the unit and close it
 * later. */

/* A program: its task, and something that tells the program from the next
 * thing the task runs. A Shell runs each command in its own process, so
 * the task outlives the command; the command's seglist, which changes
 * when another is loaded, tells them apart. (Not its name, which a
 * program may change with SetProgramName(): taken for gone, its music
 * would stop. A command followed by one loaded at the same address looks
 * alive, which only means the leak stays.) */
struct program {
    struct Task *task;
    APTR ident;
    APTR lower, upper;
};

static APTR task_ident(const struct Task *t)
{
    if (t->tc_Node.ln_Type == NT_PROCESS) {
        const struct Process *pr = (const struct Process *)t;

        if (pr->pr_CLI)
            return (APTR)((struct CommandLineInterface *)BADDR(pr->pr_CLI))->cli_Module;
        return (APTR)pr->pr_SegList;
    }
    return NULL;
}

static void program_here(struct program *p)
{
    struct Task *t = FindTask(NULL);

    p->task = t;
    p->ident = task_ident(t);
    p->lower = t->tc_SPLower;
    p->upper = t->tc_SPUpper;
}

/* Is the program still there? Exec's ready and waiting lists, under
 * Disable(): an interrupt's Signal() moves a task from one list to the
 * other, and a walk under Forbid() alone can miss a live one
 * (docs/phase5.md). */
static int program_alive(const struct program *p)
{
    const struct Node *n;
    int found;

    Forbid();
    found = (p->task == SysBase->ThisTask);
    Disable();
    for (n = SysBase->TaskReady.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
        found = (n == (const struct Node *)p->task);
    for (n = SysBase->TaskWait.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
        found = (n == (const struct Node *)p->task);
    Enable();
    if (found)
        found = task_ident(p->task) == p->ident &&
                (p->ident || (p->task->tc_SPLower == p->lower && p->task->tc_SPUpper == p->upper));
    Permit();
    return found;
}

#define OWNER_CHECK_WAKES 64    /* wake-ups of a puller between looks */

/* AriOpenStream() with the server started first if it is not running: a
 * program may keep a unit open for hours, and the server may have quit. */
static struct AriStream *open_stream(ULONG format, ULONG rate, ULONG buffer_ms, const char *name,
                                     const char *output, LONG *err)
{
    struct TagItem tags[9];
    struct AriStream *s;
    int tries;

    tags[0].ti_Tag = ARIA_Format;       tags[0].ti_Data = format;
    tags[1].ti_Tag = ARIA_Rate;         tags[1].ti_Data = rate;
    tags[2].ti_Tag = ARIA_BufferMs;     tags[2].ti_Data = buffer_ms;
    tags[3].ti_Tag = ARIA_WatermarkMs;  tags[3].ti_Data = WATERMARK_MS;
    tags[4].ti_Tag = ARIA_Name;         tags[4].ti_Data = (ULONG)name;
    tags[5].ti_Tag = ARIA_Output;       tags[5].ti_Data = 0;
    tags[6].ti_Tag = ARIA_Error;        tags[6].ti_Data = (ULONG)err;
    tags[7].ti_Tag = TAG_DONE;
    for (tries = 0; tries < 2; tries++) {
        *err = 0;
        tags[5].ti_Data = resolve_output(output);       /* the server may be new */
        s = AriOpenStreamA(tags);
        if (s || *err != ARIERR_NOSERVER || AriStartServer() != 0)
            break;
    }
    return s;
}

/* ---- one allocation ----------------------------------------------------- */

struct alloc {
    struct AHIAudioCtrl pub;    /* what the program holds: must be first */
    struct SignalSemaphore lock;    /* the puller's passes and every call that changes channels */
    struct ari_chmix cm;
    const struct mode *mode;
    struct Hook *sound_func, *player_func;
    Fixed player_freq;          /* Hz; the player hook's rate */
    Fixed master;               /* AHIEffMasterVolume, Fixed */
    ULONG mixfreq;
    UWORD nchannels, nsounds;
    char name[NAME_LEN];        /* for the stream: the allocating program */
    char output[NAME_LEN];      /* the output to play on; empty is the default */
    struct program owner;       /* who allocated: when it is gone so is the program */
    struct Process *puller;
    struct Message start;       /* to the puller; replied once it runs */
    struct Message stop;        /* to the puller; replied as it exits */
    LONG started;               /* the puller's answer to start */
    /* The puller's: */
    ULONG tick_carry;
    int32_t acc[BLOCK * 2];
};

/* The channel and sound arrays follow the structure. */
#define CHANNELS(a) ((struct ari_channel *)((UBYTE *)(a) + sizeof(struct alloc)))
#define SOUNDS(a) ((struct ari_ch_sound *)(CHANNELS(a) + (a)->nchannels))

/* ---- calling a program's hook -------------------------------------------
 *
 * Entered with a0 = hook, a2 = the AHIAudioCtrl, a1 = the message; the
 * program's function keeps only d2-d7/a2-a6. */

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
    "       rts\n");

static void apply_master(struct alloc *a)
{
    /* Each channel is scaled to 1/channels so that they cannot clip, then
     * by the program's master volume (Q12 gain from a Fixed). */
    LONG vol = a->master < 0 ? 0 : a->master;
    ULONG base = 4096 / (a->nchannels ? a->nchannels : 1);

    if (vol > 0x7ffff)
        vol = 0x7ffff;
    a->cm.master = (LONG)((base * (ULONG)(vol >> 4)) >> 12);
}

static void sound_started(void *ctx, uint16_t channel)
{
    struct alloc *a = ctx;
    struct AHISoundMessage msg;

    if (a->sound_func) {
        msg.ahism_Channel = channel;
        call_hook(a->sound_func, &a->pub, &msg);
    }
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

/* Frames to mix before the player hook is called again: the mixing rate
 * over the player rate, carrying the remainder so the average is exact.
 * AHI reads a value under 0x10000 as whole hertz (a kludge for old
 * programs, docs: AHI_AllocAudioA BUGS). */
static ULONG tick_frames(struct alloc *a)
{
    ULONG pf = (ULONG)a->player_freq, num, whole;

    if (!a->player_func || !pf)
        return a->mixfreq / DEFAULT_TICK_HZ;
    if (pf < 0x10000)
        pf <<= 16;
    num = a->mixfreq << 16;             /* mixfreq is at most 48000 */
    whole = num / pf;
    a->tick_carry += num % pf;
    if (a->tick_carry >= pf) {
        a->tick_carry -= pf;
        whole++;
    }
    return whole ? whole : 1;
}

/* Writes frames of a mixed block to the stream, in its format, as far as
 * its ring has room: converted straight into the ring, with no buffer and
 * no copy between; silence for a block that is NULL. Returns the frames
 * written (0 when the ring is full), or under 0 once the server has closed
 * the stream, as AriWriteStream(). */
static LONG put_block(struct AriStream *s, const int32_t *acc, int stereo, ULONG frames)
{
    ULONG done = 0;

    while (done < frames) {             /* twice where the ring's free space wraps */
        APTR buf;
        ULONG room, n, i;

        if (AriGetWriteBuffer(s, &buf, &room) != ARIERR_OK)
            return -1;
        if (!room)
            break;
        n = frames - done < room ? frames - done : room;
        if (!acc) {
            memset(buf, 0, n * (stereo ? 4 : 2));
        } else if (stereo) {                   /* the engine's own 16-bit stage: the same samples */
            ARI_MIX_OPS_BEST->out_s16(buf, acc + 2 * done, n);
        } else {
            const int32_t *in = acc + 2 * done;
            WORD *out = buf;

            for (i = 0; i < n; i++)
                out[i] = ari_clip16((in[2 * i] + in[2 * i + 1]) >> ARI_MIX_SHIFT);
        }
        AriCommitWrite(s, n);
        done += n;
    }
    return (LONG)done;
}

static void puller_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct Message *m;
    struct alloc *a;
    struct AriStream *s = NULL;
    struct Library *ari;
    ULONG pmask = 1UL << me->pr_MsgPort.mp_SigBit, smask, tick_left = 0, pend = 0, off = 0;
    ULONG wm_frames, produced = 0, wakes = 0;
    LONG err;
    int want = 1, closed = 0, orphan = 0;
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
    int timer = tr && OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, &tr->tr_node, 0) == 0;

    stackprobe_paint();
    WaitPort(&me->pr_MsgPort);
    m = GetMsg(&me->pr_MsgPort);
    a = (struct alloc *)((UBYTE *)m - offsetof(struct alloc, start));
    wm_frames = WATERMARK_MS * a->mixfreq / 1000;
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (ari && timer) {
        AriBase = ari;
        s = open_stream(a->mode->stereo ? ARIFMT_S16_STEREO : ARIFMT_S16_MONO, a->mixfreq,
                        WATERMARK_MS + 2 * (BLOCK * 1000 / a->mixfreq) + 20, a->name, a->output,
                        &err);
    }
    a->started = s != NULL;
    if (!s)
        goto out;               /* m is the start message */
    smask = s->as_SignalMask;
    ReplyMsg(m);

    for (;;) {
        ULONG sigs;

        /* A block each time the server asks, and more of them while they
         * are shorter than the watermark: the player's tick can be much
         * shorter than the server's quantum. */
        if (!pend && (want || produced < wm_frames)) {
            ULONG n;

            ObtainSemaphore(&a->lock);
            if (!tick_left) {
                if (a->player_func)
                    call_hook(a->player_func, &a->pub, NULL);
                tick_left = tick_frames(a);
            }
            n = tick_left < BLOCK ? tick_left : BLOCK;
            ari_chmix_fill(&a->cm, a->acc, n);
            pend = n;
            ReleaseSemaphore(&a->lock);
            tick_left -= n;
            produced += n;
            off = 0;
        }
        if (closed) {
            /* The server has gone. The program's player keeps running in
             * time, unheard. */
            ULONG frames = pend;

            pend = 0;
            if (timed_wait(tr, frames * 1000000 / a->mixfreq, pmask) &&
                (m = GetMsg(&me->pr_MsgPort)) != NULL)
                break;
            want = 1;
            if (++wakes >= OWNER_CHECK_WAKES) {
                wakes = 0;
                if (!program_alive(&a->owner)) {
                    orphan = 1;
                    break;
                }
            }
            continue;
        }
        if (pend) {
            LONG n = put_block(s, a->acc + 2 * off, a->mode->stereo, pend);

            if (n < 0) {
                closed = 1;
                continue;
            }
            off += n;
            pend -= n;
        }
        /* Another block each time the server finds the stream below its
         * watermark; it says so every quantum until it is above. */
        want = 0;
        if (!pend && produced < wm_frames)
            continue;
        if (!pend)
            SetSignal(0, smask);    /* a signal from before this write is stale */
        sigs = Wait(smask | pmask);
        if (sigs & smask) {
            want = 1;
            produced = 0;
        }
        if ((sigs & pmask) && (m = GetMsg(&me->pr_MsgPort)) != NULL)
            break;              /* the stop message */
        if (++wakes >= OWNER_CHECK_WAKES) {
            wakes = 0;
            if (!program_alive(&a->owner)) {
                orphan = 1;
                break;
            }
        }
    }
    AriCloseStream(s);

out:
    if (timer)
        CloseDevice(&tr->tr_node);
    if (tr)
        DeleteIORequest(&tr->tr_node);
    if (tport)
        DeleteMsgPort(tport);
    if (ari)
        CloseLibrary(ari);
    stackprobe_report("ahi.device", "puller");
    Forbid();                   /* gone before the code can be unloaded */
    if (orphan) {
        struct Message *late;

        a->puller = NULL;       /* nobody is waiting: FreeAudio() finds it ended */
        /* A stop message sent as the puller ended is answered, not lost. */
        while ((late = GetMsg(&me->pr_MsgPort)) != NULL)
            ReplyMsg(late);
    } else {
        ReplyMsg(m);
    }
}

/* Sends msg to the puller and waits for the reply, on a port that needs
 * no allocation, so starting and stopping cannot fail: it uses exec's
 * SIGB_SINGLE, which is free between such waits. */
static void ask_process(struct Process *p, struct Message *msg)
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
    PutMsg(&p->pr_MsgPort, msg);
    WaitPort(&port);
    GetMsg(&port);
}

static void stop_puller(struct alloc *a)
{
    if (!a->puller)
        return;
    ask_process(a->puller, &a->stop);
    a->puller = NULL;
}

static ULONG start_puller(struct alloc *a)
{
    if (a->puller)
        return AHIE_OK;
    a->puller = CreateNewProcTags(NP_Entry, (ULONG)puller_main, NP_Name, (ULONG)"ahi.device",
                                  NP_Priority, PULLER_PRI, NP_StackSize, PULLER_STACK,
                                  TAG_DONE);
    if (!a->puller)
        return AHIE_NOMEM;
    ask_process(a->puller, &a->start);
    if (!a->started) {          /* no stream (no server), or no timer */
        a->puller = NULL;
        return AHIE_UNKNOWN;
    }
    return AHIE_OK;
}

/* ---- the low-level calls ------------------------------------------------ */

static void set_name(char *name)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    const char *task_name = me->pr_Task.tc_Node.ln_Name;

    if (me->pr_Task.tc_Node.ln_Type == NT_PROCESS && me->pr_CLI &&
        ((struct CommandLineInterface *)BADDR(me->pr_CLI))->cli_CommandName) {
        /* A Shell command: its own name, not the Shell's. */
        const UBYTE *b = BADDR(((struct CommandLineInterface *)
                                BADDR(me->pr_CLI))->cli_CommandName);
        ULONG n = b[0] < NAME_LEN - 1 ? b[0] : NAME_LEN - 1;
        const char *file;

        memcpy(name, b + 1, n);
        file = (const char *)FilePart((STRPTR)name);
        memmove(name, file, strlen(file) + 1);
    } else if (task_name)
        strncpy(name, task_name, NAME_LEN - 1);
    if (!name[0])
        strcpy(name, "AHI");
}

static struct AHIAudioCtrl *DevAllocAudioA(REG(a1, struct TagItem *tags),
                                           REG(a6, struct DevBase *base))
{
    struct TagItem *ti;
    struct alloc *a;
    const struct mode *mode;
    ULONG id = AHI_DEFAULT_ID, freq = AHI_DEFAULT_FREQ, channels = 0, sounds = 0, size;
    struct ari_prefs_unit lp;
    BOOL have_ch = FALSE, have_snd = FALSE;
    struct Hook *sound_func = NULL, *player_func = NULL;
    Fixed pfreq = 0;
    APTR user = NULL;
    struct Library *ari;
    LONG err = ARIERR_NOSERVER;

    (void)base;
    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        switch (ti->ti_Tag) {
        case AHIA_AudioID: id = ti->ti_Data; break;
        case AHIA_MixFreq: freq = ti->ti_Data; break;
        case AHIA_Channels: channels = ti->ti_Data; have_ch = TRUE; break;
        case AHIA_Sounds: sounds = ti->ti_Data; have_snd = TRUE; break;
        case AHIA_SoundFunc: sound_func = (struct Hook *)ti->ti_Data; break;
        case AHIA_PlayerFunc: player_func = (struct Hook *)ti->ti_Data; break;
        case AHIA_PlayerFreq: pfreq = (Fixed)ti->ti_Data; break;
        case AHIA_UserData: user = (APTR)ti->ti_Data; break;
        default: break;         /* the min and max player rates, the record hook... */
        }
    }
    read_unit_prefs(ARI_UNIT_LOWLEVEL, &lp);
    /* A mode ID of ours, or the default; any other (one saved for a sound
     * card under real AHI, say) plays as the default rather than failing. */
    if (id == AHI_INVALID_ID) {
        dev_log("AllocAudio: AHI_INVALID_ID refused");
        return NULL;
    }
    mode = id == AHI_DEFAULT_ID ? NULL : mode_by_id(id);
    if (!mode)
        mode = mode_by_id(lp.mode);
    {
        const char *why = !mode ? "no such mode"
                        : !have_ch || !have_snd ? "AHIA_Channels and AHIA_Sounds are needed"
                        : !channels || channels > MAX_CHANNELS ? "too many channels, or none"
                        : sounds > MAX_SOUNDS ? "too many sounds"
                        : player_func && !pfreq ? "AHIA_PlayerFreq must go with the hook"
                        : NULL;

        if (why) {
            dev_log("AllocAudio: mode %08lx, %lu Hz, %lu channels, %lu sounds, player %s: "
                    "refused, %s", id, freq, channels, sounds, player_func ? "yes" : "no", why);
            return NULL;
        }
    }

    size = sizeof(struct alloc) + channels * sizeof(struct ari_channel) +
           sounds * sizeof(struct ari_ch_sound);
    a = AllocVec(size, MEMF_PUBLIC | MEMF_CLEAR);
    if (!a)
        return NULL;
    program_here(&a->owner);
    a->mode = mode;
    a->mixfreq = freqs[nearest_freq(freq ? freq : lp.rate)];
    memcpy(a->output, lp.output, sizeof(a->output));    /* both end in a NUL */
    a->nchannels = (UWORD)channels;
    a->nsounds = (UWORD)sounds;
    a->sound_func = sound_func;
    a->player_func = player_func;
    a->player_freq = pfreq;
    a->master = 0x10000;
    a->pub.ahiac_UserData = user;
    InitSemaphore(&a->lock);
    set_name(a->name);
    if (ari_chmix_init(&a->cm, ARI_MIX_OPS_BEST, a->mixfreq, 4096, CHANNELS(a), a->nchannels,
                       SOUNDS(a), a->nsounds)) {
        FreeVec(a);
        return NULL;
    }
    a->cm.hifi = mode->hifi;
    a->cm.started = sound_started;
    a->cm.ctx = a;
    apply_master(a);

    /* Start the server if it is not running; without one, nothing to play
     * to. */
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (ari) {
        AriBase = ari;
        err = AriStartServer();
        CloseLibrary(ari);
    }
    if (err) {
        dev_log("AllocAudio: no server (error %ld)", err);
        FreeVec(a);
        return NULL;
    }
    /* Said once the server is up, so the line has somewhere to go. */
    dev_log("AllocAudio for \"%s\": %s at %lu Hz, %lu channels, %lu sounds, player %s",
            a->name, mode->name, a->mixfreq, channels, sounds, player_func ? "yes" : "no");
    return &a->pub;
}

static void DevFreeAudio(REG(a2, struct AHIAudioCtrl *ctrl), REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;

    (void)base;
    if (!a)
        return;
    stop_puller(a);
    FreeVec(a);
}

static ULONG DevControlAudioA(REG(a2, struct AHIAudioCtrl *ctrl), REG(a1, struct TagItem *tags),
                              REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;
    struct TagItem *ti;
    ULONG err = AHIE_OK;

    (void)base;
    if (!a)
        return AHIE_UNKNOWN;
    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        switch (ti->ti_Tag) {
        case AHIC_Play:
            if (ti->ti_Data) {
                err = start_puller(a);
                if (err)
                    dev_log("ControlAudio AHIC_Play for \"%s\": error %lu", a->name, err);
            } else
                stop_puller(a);
            break;
        case AHIC_MixFreq_Query:
            *(ULONG *)ti->ti_Data = a->mixfreq;
            break;
        case AHIC_OutputVolume_Query:
            *(Fixed *)ti->ti_Data = a->master;
            break;
        case AHIC_OutputVolume:
            ObtainSemaphore(&a->lock);
            a->master = (Fixed)ti->ti_Data;
            apply_master(a);
            ReleaseSemaphore(&a->lock);
            break;
        case AHIC_MonitorVolume_Query:
        case AHIC_InputGain_Query:
            *(Fixed *)ti->ti_Data = 0;
            break;
        case AHIC_Input_Query:
        case AHIC_Output_Query:
            *(ULONG *)ti->ti_Data = 0;
            break;
        case AHIA_SoundFunc:
        case AHIA_PlayerFunc:
        case AHIA_PlayerFreq:
        case AHIA_UserData:
            /* The puller reads these under the lock. */
            ObtainSemaphore(&a->lock);
            if (ti->ti_Tag == AHIA_SoundFunc)
                a->sound_func = (struct Hook *)ti->ti_Data;
            else if (ti->ti_Tag == AHIA_PlayerFunc)
                a->player_func = (struct Hook *)ti->ti_Data;
            else if (ti->ti_Tag == AHIA_PlayerFreq) {
                a->player_freq = (Fixed)ti->ti_Data;
                a->tick_carry = 0;
            } else
                a->pub.ahiac_UserData = (APTR)ti->ti_Data;
            ReleaseSemaphore(&a->lock);
            break;
        case AHIC_Record:
            if (ti->ti_Data)
                err = AHIE_UNKNOWN;     /* playback only */
            break;
        default:                /* monitor, input gain, input, output, record hook */
            break;
        }
    }
    return err;
}

static void DevSetVol(REG(d0, ULONG channel), REG(d1, LONG vol), REG(d2, LONG pan),
                      REG(a2, struct AHIAudioCtrl *ctrl), REG(d3, ULONG flags),
                      REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;

    (void)base;
    ObtainSemaphore(&a->lock);
    ari_chmix_set_vol(&a->cm, (UWORD)channel, vol, pan, flags);
    ReleaseSemaphore(&a->lock);
}

static void DevSetFreq(REG(d0, ULONG channel), REG(d1, ULONG freq),
                       REG(a2, struct AHIAudioCtrl *ctrl), REG(d2, ULONG flags),
                       REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;

    (void)base;
    if (freq == AHI_MIXFREQ)
        freq = a->mixfreq;
    ObtainSemaphore(&a->lock);
    ari_chmix_set_freq(&a->cm, (UWORD)channel, freq, flags);
    ReleaseSemaphore(&a->lock);
}

static void DevSetSound(REG(d0, ULONG channel), REG(d1, ULONG sound), REG(d2, ULONG offset),
                        REG(d3, LONG length), REG(a2, struct AHIAudioCtrl *ctrl),
                        REG(d4, ULONG flags), REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;

    (void)base;
    ObtainSemaphore(&a->lock);
    if (sound < a->cm.nsounds && a->cm.snd[sound].dynamic)
        ari_chmix_set_sound_at(&a->cm, (UWORD)channel, (UWORD)sound, (const void *)offset,
                               length < 0 ? 0 : (ULONG)length, flags);
    else
        ari_chmix_set_sound(&a->cm, (UWORD)channel, (UWORD)sound, offset, length, flags);
    ReleaseSemaphore(&a->lock);
}

static ULONG DevSetEffect(REG(a0, ULONG *effect), REG(a2, struct AHIAudioCtrl *ctrl),
                          REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;
    ULONG type = *effect;

    (void)base;
    if ((type & ~AHIET_CANCEL) == AHIET_MASTERVOLUME) {
        ObtainSemaphore(&a->lock);
        a->master = (type & AHIET_CANCEL) ? 0x10000
                                          : ((struct AHIEffMasterVolume *)effect)->ahiemv_Volume;
        apply_master(a);
        ReleaseSemaphore(&a->lock);
        return AHIE_OK;
    }
    return AHIE_UNKNOWN;        /* echo, DSP mask, channel info, output buffer: not yet */
}

static ULONG sample_type(ULONG t)
{
    switch (t) {
    case AHIST_M8S:  return ARI_CHS_M8;
    case AHIST_S8S:  return ARI_CHS_S8;
    case AHIST_M16S: return ARI_CHS_M16;
    case AHIST_S16S: return ARI_CHS_S16;
    default:         return ~0UL;
    }
}

static ULONG frame_bytes(ULONG t)
{
    switch (t) {
    case AHIST_M8S:  return 1;
    case AHIST_M16S:
    case AHIST_S8S:  return 2;
    case AHIST_S16S:
    case AHIST_M32S: return 4;
    case AHIST_S32S: return 8;
    case AHIST_L7_1: return 32;
    default:         return 0;
    }
}

static ULONG DevLoadSound(REG(d0, ULONG sound), REG(d1, ULONG type), REG(a0, APTR info),
                          REG(a2, struct AHIAudioCtrl *ctrl), REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;
    const struct AHISampleInfo *si = info;
    ULONG st, err = AHIE_OK;

    (void)base;
    if (type != AHIST_SAMPLE && type != AHIST_DYNAMICSAMPLE) {
        dev_log("LoadSound %lu type %lu for \"%s\": error %lu", sound, type, a->name,
                (ULONG)AHIE_BADSOUNDTYPE);
        return AHIE_BADSOUNDTYPE;
    }
    st = sample_type(si->ahisi_Type);
    if (st == ~0UL) {
        dev_log("LoadSound %lu sample type %lu for \"%s\": error %lu", sound,
                (ULONG)si->ahisi_Type, a->name, (ULONG)AHIE_BADSAMPLETYPE);
        return AHIE_BADSAMPLETYPE;
    }
    ObtainSemaphore(&a->lock);
    if (type == AHIST_DYNAMICSAMPLE && !si->ahisi_Address && si->ahisi_Length == 0xffffffffUL) {
        /* A dynamic sample with no address: each SetSound() gives the
         * address as the offset and the length in frames (DeliTracker's
         * AHI-NotePlayer loads its one sound so). */
        if (ari_chmix_load_dynamic(&a->cm, (UWORD)sound, (UBYTE)st))
            err = AHIE_BADSOUNDTYPE;
    } else if (!si->ahisi_Address || si->ahisi_Length == 0xffffffffUL ||
               ari_chmix_load(&a->cm, (UWORD)sound, (UBYTE)st, si->ahisi_Address,
                              si->ahisi_Length)) {
        err = AHIE_BADSOUNDTYPE;
    }
    ReleaseSemaphore(&a->lock);
    if (err)
        dev_log("LoadSound %lu type %lu sample type %lu for \"%s\": error %lu", sound, type,
                (ULONG)si->ahisi_Type, a->name, err);
    return err;
}

static void DevUnloadSound(REG(d0, ULONG sound), REG(a2, struct AHIAudioCtrl *ctrl),
                           REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;

    (void)base;
    ObtainSemaphore(&a->lock);
    ari_chmix_unload(&a->cm, (UWORD)sound);
    ReleaseSemaphore(&a->lock);
}

/* AHI_PlayA(): a program of tags, one block per channel between
 * AHIP_BeginChannel and AHIP_EndChannel. What is given for the channel is
 * set now; the Loop tags default to their sisters and are queued for the
 * end of the sound. */
struct play {
    UWORD channel;
    BOOL have_freq, have_vol, have_pan, have_sound, have_offset, have_length;
    BOOL loop_freq, loop_vol, loop_pan, loop_sound, loop_offset, loop_length;
    ULONG freq, lfreq;
    Fixed vol, pan, lvol, lpan;
    UWORD sound, lsound;
    ULONG offset, loffset;
    LONG length, llength;
};

static void play_apply(struct alloc *a, struct play *p)
{
    struct ari_chmix *cm = &a->cm;
    ULONG freq;

    if (p->have_freq) {
        freq = p->freq == AHI_MIXFREQ ? a->mixfreq : p->freq;
        ari_chmix_set_freq(cm, p->channel, freq, ARI_CH_IMM);
    }
    if (p->have_vol || p->have_pan)
        ari_chmix_set_vol(cm, p->channel, p->have_vol ? p->vol : 0, p->have_pan ? p->pan : 0,
                          ARI_CH_IMM);
    if (p->have_sound) {
        ULONG len = p->have_length ? (ULONG)p->length
                  : p->sound < cm->nsounds ? cm->snd[p->sound].length : 0;

        ari_chmix_set_sound(cm, p->channel, p->sound, p->have_offset ? p->offset : 0,
                            (LONG)len, ARI_CH_IMM);
    }
    if (p->loop_freq || p->loop_vol || p->loop_pan || p->loop_sound || p->loop_offset ||
        p->loop_length) {
        UWORD sound = p->loop_sound ? p->lsound : p->sound;
        ULONG off = p->loop_offset ? p->loffset : p->have_offset ? p->offset : 0;
        LONG len = p->loop_length ? p->llength : p->have_length ? p->length : 0;
        /* Length 0 is the rest of the sound. */

        /* Only what the program gave, for the loop or for the sound: the
         * rest of the channel stays as it is. */
        if (p->loop_freq || p->have_freq) {
            freq = p->loop_freq ? p->lfreq : p->freq;
            if (freq == AHI_MIXFREQ)
                freq = a->mixfreq;
            ari_chmix_set_freq(cm, p->channel, freq, 0);
        }
        if (p->loop_vol || p->loop_pan || p->have_vol || p->have_pan)
            ari_chmix_set_vol(cm, p->channel, p->loop_vol ? p->lvol : p->have_vol ? p->vol : 0,
                              p->loop_pan ? p->lpan : p->have_pan ? p->pan : 0, 0);
        ari_chmix_set_sound(cm, p->channel, sound, off, len, 0);
    }
}

static void DevPlayA(REG(a2, struct AHIAudioCtrl *ctrl), REG(a1, struct TagItem *tags),
                     REG(a6, struct DevBase *base))
{
    struct alloc *a = (struct alloc *)ctrl;
    struct TagItem *ti;
    struct play p;
    int open = 0;

    (void)base;
    memset(&p, 0, sizeof(p));
    ObtainSemaphore(&a->lock);
    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        switch (ti->ti_Tag) {
        case AHIP_BeginChannel:
            memset(&p, 0, sizeof(p));
            p.channel = (UWORD)ti->ti_Data;
            open = 1;
            break;
        case AHIP_EndChannel:
            if (open)
                play_apply(a, &p);
            open = 0;
            break;
        case AHIP_Freq: p.freq = ti->ti_Data; p.have_freq = TRUE; break;
        case AHIP_Vol: p.vol = (Fixed)ti->ti_Data; p.have_vol = TRUE; break;
        case AHIP_Pan: p.pan = (Fixed)ti->ti_Data; p.have_pan = TRUE; break;
        case AHIP_Sound: p.sound = (UWORD)ti->ti_Data; p.have_sound = TRUE; break;
        case AHIP_Offset: p.offset = ti->ti_Data; p.have_offset = TRUE; break;
        case AHIP_Length: p.length = (LONG)ti->ti_Data; p.have_length = TRUE; break;
        case AHIP_LoopFreq: p.lfreq = ti->ti_Data; p.loop_freq = TRUE; break;
        case AHIP_LoopVol: p.lvol = (Fixed)ti->ti_Data; p.loop_vol = TRUE; break;
        case AHIP_LoopPan: p.lpan = (Fixed)ti->ti_Data; p.loop_pan = TRUE; break;
        case AHIP_LoopSound: p.lsound = (UWORD)ti->ti_Data; p.loop_sound = TRUE; break;
        case AHIP_LoopOffset: p.loffset = ti->ti_Data; p.loop_offset = TRUE; break;
        case AHIP_LoopLength: p.llength = (LONG)ti->ti_Data; p.loop_length = TRUE; break;
        default: break;
        }
    }
    ReleaseSemaphore(&a->lock);
}

static ULONG DevSampleFrameSize(REG(d0, ULONG type), REG(a6, struct DevBase *base))
{
    (void)base;
    return frame_bytes(type);
}

/* ---- the mode database --------------------------------------------------- */

static ULONG DevNextAudioID(REG(d0, ULONG last), REG(a6, struct DevBase *base))
{
    ULONG i;

    (void)base;
    if (last == AHI_INVALID_ID)
        return modes[0].id;
    for (i = 0; i + 1 < NMODES; i++)
        if (modes[i].id == last)
            return modes[i + 1].id;
    return AHI_INVALID_ID;
}

static void copy_string(STRPTR dst, const char *src, ULONG len)
{
    if (!len)
        return;
    strncpy((char *)dst, src, len - 1);
    dst[len - 1] = 0;
}

static BOOL DevGetAudioAttrsA(REG(d0, ULONG id), REG(a2, struct AHIAudioCtrl *ctrl),
                              REG(a1, struct TagItem *tags), REG(a6, struct DevBase *base))
{
    const struct mode *mode;
    struct TagItem *ti, *list = tags;
    ULONG buflen = 0, farg = 0, iarg = 0, oarg = 0;

    (void)base;
    if (id == AHI_INVALID_ID) {
        if (!ctrl)
            return FALSE;
        mode = ((struct alloc *)ctrl)->mode;
    } else {
        mode = find_mode(id);
        if (!mode)
            return FALSE;
    }
    for (ti = list; (ti = NextTagItem(&list)) != NULL;)
        if (ti->ti_Tag == AHIDB_BufferLen)
            buflen = ti->ti_Data;
    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        ULONG *r = (ULONG *)ti->ti_Data;

        switch (ti->ti_Tag) {
        case AHIDB_Volume: *r = TRUE; break;
        case AHIDB_Stereo: *r = mode->stereo; break;
        case AHIDB_Panning: *r = mode->stereo; break;
        case AHIDB_HiFi: *r = mode->hifi; break;
        case AHIDB_PingPong: *r = FALSE; break;
        case AHIDB_MultiChannel: *r = FALSE; break;
        case AHIDB_Record: *r = FALSE; break;
        case AHIDB_FullDuplex: *r = FALSE; break;
        case AHIDB_Realtime: *r = TRUE; break;
        case AHIDB_Bits: *r = 16; break;
        case AHIDB_MaxChannels: *r = MAX_CHANNELS; break;
        case AHIDB_MinMixFreq: *r = freqs[0]; break;
        case AHIDB_MaxMixFreq: *r = freqs[NFREQS - 1]; break;
        case AHIDB_Frequencies: *r = NFREQS; break;
        case AHIDB_FrequencyArg: farg = ti->ti_Data; break;
        case AHIDB_Frequency: if (farg < NFREQS) *r = freqs[farg]; break;
        case AHIDB_IndexArg: iarg = ti->ti_Data; break;
        case AHIDB_Index: *r = nearest_freq(iarg); break;
        case AHIDB_MaxPlaySamples: *r = BLOCK; break;
        case AHIDB_MaxRecordSamples: *r = 0; break;
        case AHIDB_BufferLen: break;
        case AHIDB_Driver: copy_string((STRPTR)ti->ti_Data, "ari", buflen); break;
        case AHIDB_Name: copy_string((STRPTR)ti->ti_Data, mode->name, buflen); break;
        case AHIDB_Author: copy_string((STRPTR)ti->ti_Data, "The ARI authors", buflen); break;
        case AHIDB_Copyright: copy_string((STRPTR)ti->ti_Data, "MPL-2.0", buflen); break;
        case AHIDB_Version: copy_string((STRPTR)ti->ti_Data, dev_id, buflen); break;
        case AHIDB_Annotation:
            copy_string((STRPTR)ti->ti_Data,
                        "Plays through the ARI audio server, one stream per program.", buflen);
            break;
        case AHIDB_MinMonitorVolume:
        case AHIDB_MaxMonitorVolume:
        case AHIDB_MinInputGain:
        case AHIDB_MaxInputGain:
            *r = 0;
            break;
        case AHIDB_MinOutputVolume:
        case AHIDB_MaxOutputVolume:
            *r = 0x10000;
            break;
        case AHIDB_Inputs: *r = 0; break;
        case AHIDB_InputArg: break;
        case AHIDB_Input: break;
        case AHIDB_Outputs: *r = 1; break;
        case AHIDB_OutputArg: oarg = ti->ti_Data; break;
        case AHIDB_Output: if (!oarg) copy_string((STRPTR)ti->ti_Data, "ARI", buflen); break;
        case AHIDB_AudioID: *r = mode->id; break;
        default: break;
        }
    }
    return TRUE;
}

/* How well a mode meets a list of requirements: -1 if it fails one. The
 * booleans must match when given; the numbers are minimums, or for the
 * lowest and highest rate, limits the mode must reach. */
static LONG mode_match(const struct mode *m, struct TagItem *tags, int dizzy)
{
    struct TagItem *ti;
    LONG score = 0;

    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        BOOL want = ti->ti_Data != 0;
        int has = -1;

        switch (ti->ti_Tag) {
        case AHIDB_AudioID:
            if (!dizzy && (m->id >> 16) != (ti->ti_Data >> 16))
                return -1;
            continue;
        case AHIDB_Volume: has = 1; break;
        case AHIDB_Stereo:
        case AHIDB_Panning: has = m->stereo; break;
        case AHIDB_HiFi: has = m->hifi; break;
        case AHIDB_Realtime: has = 1; break;
        case AHIDB_PingPong:
        case AHIDB_MultiChannel:
        case AHIDB_Record:
        case AHIDB_FullDuplex: has = 0; break;
        case AHIDB_Bits:
            if (ti->ti_Data > 16) return -1;
            continue;
        case AHIDB_MaxChannels:
            if (ti->ti_Data > MAX_CHANNELS) return -1;
            continue;
        case AHIDB_MinMixFreq:
            if (ti->ti_Data < freqs[0]) return -1;
            continue;
        case AHIDB_MaxMixFreq:
            if (ti->ti_Data > freqs[NFREQS - 1]) return -1;
            continue;
        default:
            continue;
        }
        if (dizzy)
            score += (has == want) ? 1 : -1;     /* the most of what is asked, least of what is not */
        else if (has != want)
            return -1;
    }
    return score;
}

int ahi_mode_fits(ULONG index, struct TagItem *tags)
{
    return mode_match(&modes[index], tags, 0) >= 0;
}

static ULONG DevBestAudioIDA(REG(a1, struct TagItem *tags), REG(a6, struct DevBase *base))
{
    struct TagItem *ti, *list = tags, *dizzy = NULL;
    ULONG i, best = AHI_INVALID_ID;
    LONG best_score = 0;

    (void)base;
    for (ti = list; (ti = NextTagItem(&list)) != NULL;)
        if (ti->ti_Tag == AHIB_Dizzy)
            dizzy = (struct TagItem *)ti->ti_Data;
    for (i = 0; i < NMODES; i++) {
        LONG score;

        if (mode_match(&modes[i], tags, 0) < 0)
            continue;
        score = dizzy ? mode_match(&modes[i], dizzy, 1) : 0;
        if (best == AHI_INVALID_ID || score > best_score) {
            best = modes[i].id;
            best_score = score;
        }
    }
    return best;
}

/* ---- the requester (ahi_requester.c) --------------------------------------- */

static struct AHIAudioModeRequester *DevAllocAudioRequestA(REG(a0, struct TagItem *tags),
                                                           REG(a6, struct DevBase *base))
{
    (void)base;
    return ahi_req_alloc(tags);
}

static BOOL DevAudioRequestA(REG(a0, struct AHIAudioModeRequester *req),
                             REG(a1, struct TagItem *tags), REG(a6, struct DevBase *base))
{
    (void)base;
    return ahi_req_run(req, tags);
}

static void DevFreeAudioRequest(REG(a0, struct AHIAudioModeRequester *req),
                                REG(a6, struct DevBase *base))
{
    (void)base;
    ahi_req_free(req);
}

/* AHI's own tools' private calls. */
static ULONG DevPrivate(void)
{
    return 0;
}

/* ---- the device interface -------------------------------------------------
 *
 * Units 0 to 3. Every OpenDevice() is an opener with a stream of the ARI
 * server of its own, so programs sharing a unit are mixed by the server and
 * each has its own gain. An opener's CMD_WRITE requests (and the copies
 * programs make of its I/O request, which carry the same io_Unit) are
 * sounds on the channels of a channel mixer of the opener's: requests that
 * are not linked play at the same time, and a request linked to another
 * (ahir_Link) is queued behind it on its channel, for gapless double
 * buffering. A request is replied when it has been mixed.
 *
 * CMD_STOP and CMD_START nest, count per unit and hold every opener of the
 * unit; CMD_FLUSH and CMD_RESET abort every request of every opener. */

#define UNITS       4
#define VOICES      16          /* requests playing at once, per opener */
#define IDLE_MS     3000        /* the stream is closed after this much silence */
#define OPEN_GRACE_US 5000      /* for the requests sent with the one that opened the stream */
#define PULLER_STACK_IO 8192

enum { R_NEW, R_WAIT, R_QUEUED, R_ACTIVE };

struct req {
    struct Node node;
    struct IORequest *io;
    struct AHIRequest *link;    /* ahir_Link at the time of the write */
    UBYTE state, chan, slot, begun;
    ULONG frames, fsize;
};

struct unit;

struct opener {
    struct Node node;           /* in the unit's list */
    struct unit *unit;
    struct SignalSemaphore lock;    /* the requests, the mixer and the channels */
    struct List reqs;
    struct req *cur[VOICES], *nxt[VOICES];
    struct Process *puller;
    struct Message start, stop;
    LONG started;
    ULONG rate, pass;           /* the unit's rate, a block's frames */
    UBYTE stereo;
    UBYTE reaped;               /* its program went: no puller, no stream, off the unit */
    struct program owner;       /* who opened it */
    char output[NAME_LEN];      /* the output to play on; empty is the default */
    ULONG stops;                /* CMD_STOPs this opener's program has sent and not undone */
    struct Task *ptask;         /* BeginIO signals this with wake */
    ULONG wake;
    char name[NAME_LEN];
    struct ari_chmix cm;
    struct ari_channel ch[VOICES];
    struct ari_ch_sound snd[2 * VOICES];
    int32_t acc[BLOCK * 2];
};

struct unit {
    struct List openers;
    LONG stopped;               /* CMD_STOP nesting */
    ULONG nopen;
};

static struct unit *units[UNITS];
static struct SignalSemaphore unit_lock;    /* the unit table and the openers' lists */

#define STD(io) ((struct IOStdReq *)(io))

static void new_list(struct List *l)
{
    l->lh_Head = (struct Node *)&l->lh_Tail;
    l->lh_Tail = NULL;
    l->lh_TailPred = (struct Node *)&l->lh_Head;
}

static void io_done(struct IORequest *io, BYTE err)
{
    io->io_Error = err;
    if (err && err != IOERR_ABORTED)
        dev_log_error("command %lu: error %ld", (ULONG)io->io_Command, (LONG)err);
    if (!(io->io_Flags & IOF_QUICK))
        ReplyMsg(&io->io_Message);
}

/* Replies a request and forgets it. bytes is what was played. */
static void req_finish(struct req *r, BYTE err, ULONG bytes)
{
    struct IORequest *io = r->io;

    Remove(&r->node);
    STD(io)->io_Actual = bytes;
    io->io_Error = err;
    if (err && err != IOERR_ABORTED)    /* an abort is the program's own doing */
        dev_log_error("write of %lu bytes: error %ld after %lu bytes",
                      (ULONG)STD(io)->io_Length, (LONG)err, bytes);
    ReplyMsg(&io->io_Message);
    FreeVec(r);
}

static struct req *req_find(struct opener *o, const void *io)
{
    struct req *r;

    for (r = (struct req *)o->reqs.lh_Head; r->node.ln_Succ; r = (struct req *)r->node.ln_Succ)
        if (r->io == io)
            return r;
    return NULL;
}

static void req_load(struct opener *o, struct req *r, UBYTE chan, UBYTE slot)
{
    const struct AHIRequest *ar = (struct AHIRequest *)r->io;

    ari_chmix_load(&o->cm, slot, (UBYTE)sample_type(ar->ahir_Type), STD(r->io)->io_Data, r->frames);
    r->chan = chan;
    r->slot = slot;
}

static void req_play(struct opener *o, struct req *r, ULONG flags)
{
    const struct AHIRequest *ar = (struct AHIRequest *)r->io;

    ari_chmix_set_vol(&o->cm, r->chan, ar->ahir_Volume, ar->ahir_Position, flags);
    ari_chmix_set_freq(&o->cm, r->chan, ar->ahir_Frequency, flags);
    ari_chmix_set_sound(&o->cm, r->chan, r->slot, 0, 0, flags);     /* the whole sound */
}

/* Starts r now on an idle channel. */
static void start_first(struct opener *o, struct req *r, UBYTE chan)
{
    req_load(o, r, chan, (UBYTE)(2 * chan));
    req_play(o, r, ARI_CH_IMM);
    r->state = R_ACTIVE;
    r->begun = 0;
    o->cur[chan] = r;
}

/* Queues the first request waiting behind chan's current one, if the
 * channel has room for another. Returns 1 if it did. */
static int queue_waiting(struct opener *o, UBYTE chan)
{
    struct req *r;

    if (o->nxt[chan] || !o->cur[chan])
        return 0;
    for (r = (struct req *)o->reqs.lh_Head; r->node.ln_Succ; r = (struct req *)r->node.ln_Succ)
        if (r->state == R_WAIT && r->chan == chan) {
            req_load(o, r, chan, (UBYTE)(o->cur[chan]->slot ^ 1));
            req_play(o, r, 0);
            r->state = R_QUEUED;
            o->nxt[chan] = r;
            return 1;
        }
    return 0;
}

/* The channel's segment has started (the core calls it for each). The
 * first time is the request beginning; after that it is the queued request
 * taking over, so the one before it is done. Either way, the one after
 * this must be queued now, or silence, so the sound does not repeat. */
static void opener_started(void *ctx, uint16_t chan)
{
    struct opener *o = ctx;
    struct req *r = o->cur[chan];

    if (!r)
        return;
    if (!r->begun) {
        r->begun = 1;
    } else if (o->nxt[chan]) {
        struct req *n = o->nxt[chan];

        req_finish(r, 0, r->frames * r->fsize);
        o->cur[chan] = n;
        o->nxt[chan] = NULL;
        n->state = R_ACTIVE;
        n->begun = 1;
    }
    if (!queue_waiting(o, (UBYTE)chan) && !o->nxt[chan])
        ari_chmix_set_sound(&o->cm, chan, ARI_CH_NOSOUND, 0, 0, 0);
}

/* Gives each new request a channel, or chains it behind the request it is
 * linked to. Requests are taken in the order they came. */
static void unit_assign(struct opener *o)
{
    struct req *r, *next;

    if (o->unit->stopped)
        return;
    for (r = (struct req *)o->reqs.lh_Head; r->node.ln_Succ; r = next) {
        struct req *l;
        UBYTE c;

        next = (struct req *)r->node.ln_Succ;
        if (r->state != R_NEW)
            continue;
        l = r->link ? req_find(o, r->link) : NULL;
        if (l && l != r) {
            if (l->state == R_NEW)
                continue;                   /* the one it follows is waiting for a channel */
            r->chan = l->chan;
            r->state = R_WAIT;
            queue_waiting(o, r->chan);
            continue;
        }
        for (c = 0; c < VOICES && o->cur[c]; c++)
            ;
        if (c == VOICES)
            continue;                       /* all in use: it waits its turn */
        start_first(o, r, c);
    }
}

/* Requests whose sound has ended with nothing after it. */
static void unit_reap(struct opener *o)
{
    UBYTE c;

    for (c = 0; c < VOICES; c++)
        if (o->cur[c] && o->cur[c]->begun && ari_chmix_idle(&o->cm, c)) {
            struct req *r = o->cur[c];

            o->cur[c] = NULL;
            req_finish(r, 0, r->frames * r->fsize);
        }
}

/* Takes r out, replying it aborted with how much was played. */
static void req_abort(struct opener *o, struct req *r)
{
    ULONG played = 0;
    UBYTE c = r->chan;

    if (r->state == R_ACTIVE) {
        struct req *n = o->nxt[c];

        played = ari_chmix_position(&o->cm, c) * r->fsize;
        ari_chmix_set_sound(&o->cm, c, ARI_CH_NOSOUND, 0, 0, ARI_CH_IMM);
        o->cur[c] = NULL;
        o->nxt[c] = NULL;
        if (n) {
            start_first(o, n, c);           /* the queued one starts now */
            queue_waiting(o, c);
        }
    } else if (r->state == R_QUEUED) {
        o->nxt[c] = NULL;
        ari_chmix_set_sound(&o->cm, c, ARI_CH_NOSOUND, 0, 0, 0);
        queue_waiting(o, c);
    }
    req_finish(r, IOERR_ABORTED, played);
}

static ULONG abort_all(struct opener *o)
{
    struct req *r;
    ULONG n = 0;

    while ((r = (struct req *)o->reqs.lh_Head)->node.ln_Succ) {
        /* Waiting ones first, so aborting a request does not start another. */
        struct req *w = r;

        for (; w->node.ln_Succ; w = (struct req *)w->node.ln_Succ)
            if (w->state == R_NEW || w->state == R_WAIT) {
                r = w;
                break;
            }
        if (r->state == R_QUEUED && o->cur[r->chan] == NULL)
            r->state = R_WAIT;
        req_abort(o, r);
        n++;
    }
    return n;
}

/* Everything the opener is doing is held in the audio for a moment each
 * block: assign, mix (or silence while stopped), reap. The block is left in
 * the opener's accumulator; returns 0 for a block of silence, which is not. */
static int opener_block(struct opener *o, ULONG n, int *busy)
{
    int mixed;

    ObtainSemaphore(&o->lock);
    unit_assign(o);
    mixed = !o->unit->stopped;
    if (mixed)
        ari_chmix_fill(&o->cm, o->acc, n);
    unit_reap(o);
    *busy = o->unit->stopped || o->reqs.lh_Head->ln_Succ != NULL;
    ReleaseSemaphore(&o->lock);
    return mixed;
}

static void fail_all(struct opener *o, BYTE err)
{
    struct req *r;

    ObtainSemaphore(&o->lock);
    while ((r = (struct req *)o->reqs.lh_Head)->node.ln_Succ) {
        UBYTE c = r->chan;

        if (r->state == R_ACTIVE || r->state == R_QUEUED) {
            ari_chmix_set_sound(&o->cm, c, ARI_CH_NOSOUND, 0, 0, ARI_CH_IMM);
            if (o->cur[c] == r)
                o->cur[c] = NULL;
            if (o->nxt[c] == r)
                o->nxt[c] = NULL;
        }
        req_finish(r, err, 0);
    }
    ReleaseSemaphore(&o->lock);
}

static int has_requests(struct opener *o)
{
    int has;

    ObtainSemaphore(&o->lock);
    has = o->reqs.lh_Head->ln_Succ != NULL;
    ReleaseSemaphore(&o->lock);
    return has;
}

static void opener_reap(struct opener *o);

static void opener_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct Message *m;
    struct opener *o;
    struct AriStream *s = NULL;
    struct Library *ari;
    ULONG pmask = 1UL << me->pr_MsgPort.mp_SigBit, smask = 0, wmask, pend = 0, off = 0;
    int mixed = 1;                      /* the pending block is in o->acc, not silence */
    ULONG produced = 0, idle = 0, wm_frames = 0, wakes = 0;
    LONG err;
    BYTE wbit = AllocSignal(-1);
    int want = 1, closed = 0, orphan = 0;

    stackprobe_paint();
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
    int timer = tr && OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, &tr->tr_node, 0) == 0;

    WaitPort(&me->pr_MsgPort);
    m = GetMsg(&me->pr_MsgPort);
    o = (struct opener *)((UBYTE *)m - offsetof(struct opener, start));
    wm_frames = WATERMARK_MS * o->rate / 1000;
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    o->started = ari && timer && wbit >= 0;
    if (!o->started)
        goto out;               /* m is the start message */
    AriBase = ari;
    wmask = 1UL << wbit;
    o->wake = wmask;
    o->ptask = &me->pr_Task;
    ReplyMsg(m);

    for (;;) {
        ULONG sigs;

        if (!s && !closed && has_requests(o)) {
            s = open_stream(o->stereo ? ARIFMT_S16_STEREO : ARIFMT_S16_MONO, o->rate,
                            WATERMARK_MS + 2 * (o->pass * 1000 / o->rate) + 20, o->name,
                            o->output, &err);
            if (!s) {
                fail_all(o, AHIE_UNKNOWN);     /* no server */
            } else {
                /* A program playing sounds together sends their requests
                 * one after the other, and the first opened the stream:
                 * the rest get a moment to arrive, so they all start in
                 * the first block. The signals stay pending. */
                smask = s->as_SignalMask;
                timed_wait(tr, OPEN_GRACE_US, 0);
                want = 1;
                produced = idle = 0;
            }
        }
        if (s && !pend && (want || produced < wm_frames)) {
            int busy;

            mixed = opener_block(o, o->pass, &busy);
            pend = o->pass;
            produced += o->pass;
            off = 0;
            idle = busy ? 0 : idle + o->pass;
        }
        if (s && closed) {
            /* The server has gone: requests are played out in time, unheard. */
            pend = 0;
            if (timed_wait(tr, o->pass * 1000000 / o->rate, pmask | wmask) & pmask) {
                if ((m = GetMsg(&me->pr_MsgPort)) != NULL)
                    break;
            }
            want = 1;
            if (idle > IDLE_MS * o->rate / 1000) {
                AriCloseStream(s);
                s = NULL;
                smask = 0;
                closed = 0;
            }
            if (++wakes >= OWNER_CHECK_WAKES) {
                wakes = 0;
                if (!program_alive(&o->owner)) {
                    orphan = 1;
                    break;
                }
            }
            continue;
        }
        if (s && pend) {
            LONG n = put_block(s, mixed ? o->acc + 2 * off : NULL, o->stereo, pend);

            if (n < 0) {
                closed = 1;
                continue;
            }
            off += n;
            pend -= n;
        }
        if (s && !pend && idle > IDLE_MS * o->rate / 1000 && !has_requests(o)) {
            AriCloseStream(s);              /* nothing to play for a while */
            s = NULL;
            smask = 0;
            pend = 0;
            continue;
        }
        want = 0;
        if (s && !pend && produced < wm_frames)
            continue;
        if (s && !pend)
            SetSignal(0, smask);
        if (s) {
            sigs = Wait(pmask | wmask | smask);
            wakes++;
        } else {
            /* No stream: nothing wakes the puller but a request or the
             * stop message, so look at the program each second. */
            sigs = timed_wait(tr, 1000000, pmask | wmask);
            if (!sigs)
                wakes = OWNER_CHECK_WAKES;
        }
        if (sigs & smask) {
            want = 1;
            produced = 0;
        }
        if ((sigs & pmask) && (m = GetMsg(&me->pr_MsgPort)) != NULL)
            break;              /* the stop message */
        if (wakes >= OWNER_CHECK_WAKES) {
            wakes = 0;
            if (!program_alive(&o->owner)) {
                orphan = 1;
                break;
            }
        }
    }
    if (s) {
        /* A request is replied once mixed, and a program may close at
         * once: what is still in the ring is heard first. A program that
         * has gone has nobody to hear it for. */
        if (!orphan)
            AriDrainStream(s, 0);
        AriCloseStream(s);
    }
    if (orphan) {
        opener_reap(o);
        o->puller = NULL;
    }

out:
    if (timer)
        CloseDevice(&tr->tr_node);
    if (tr)
        DeleteIORequest(&tr->tr_node);
    if (tport)
        DeleteMsgPort(tport);
    if (wbit >= 0)
        FreeSignal(wbit);
    if (ari)
        CloseLibrary(ari);
    stackprobe_report("ahi.device", "opener");
    Forbid();                   /* gone before the code can be unloaded */
    if (orphan) {
        struct Message *late;

        /* A stop message sent as the puller ended is answered, not lost. */
        while ((late = GetMsg(&me->pr_MsgPort)) != NULL)
            ReplyMsg(late);
    } else {
        ReplyMsg(m);
    }
}

static void write_cmd(struct opener *o, struct IORequest *io)
{
    struct AHIRequest *ar = (struct AHIRequest *)io;
    ULONG fs, frames;
    struct req *r;

    if (io->io_Message.mn_Length < sizeof(struct AHIRequest)) {
        io_done(io, IOERR_NOCMD);           /* an AHI 2 request has no format */
        return;
    }
    if (sample_type(ar->ahir_Type) == ~0UL) {
        io_done(io, AHIE_BADSAMPLETYPE);
        return;
    }
    fs = frame_bytes(ar->ahir_Type);
    if (STD(io)->io_Length % fs) {
        io_done(io, IOERR_BADLENGTH);
        return;
    }
    if (!ar->ahir_Frequency) {
        io_done(io, AHIE_UNKNOWN);
        return;
    }
    frames = STD(io)->io_Length / fs;
    if (!frames) {
        STD(io)->io_Actual = 0;
        io_done(io, 0);
        return;
    }
    r = AllocVec(sizeof(*r), MEMF_PUBLIC | MEMF_CLEAR);
    if (!r) {
        io_done(io, AHIE_NOMEM);
        return;
    }
    r->io = io;
    r->link = ar->ahir_Link;
    r->frames = frames;
    r->fsize = fs;
    /* Queued: replied later. SendIO() only clears IOF_QUICK; the type is
     * NT_REPLYMSG from CreateIORequest(), and WaitIO() takes that for a
     * reply that has come and Remove()s the request from nothing. */
    io->io_Flags &= ~IOF_QUICK;
    io->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    STD(io)->io_Actual = 0;
    ObtainSemaphore(&o->lock);
    if (o->reaped) {                        /* the puller has gone: nobody would play it */
        ReleaseSemaphore(&o->lock);
        FreeVec(r);
        io_done(io, IOERR_ABORTED);
        return;
    }
    AddTail(&o->reqs, &r->node);
    ReleaseSemaphore(&o->lock);
    Signal(o->ptask, o->wake);
}

static void unit_wake(struct unit *u)
{
    struct opener *o;

    for (o = (struct opener *)u->openers.lh_Head; o->node.ln_Succ;
         o = (struct opener *)o->node.ln_Succ)
        Signal(o->ptask, o->wake);
}

static const UWORD supported_cmds[] = {
    CMD_WRITE, CMD_STOP, CMD_START, CMD_FLUSH, CMD_RESET, NSCMD_DEVICEQUERY, 0
};

static void DevBeginIO(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
    struct opener *o = (struct opener *)io->io_Unit;

    (void)base;
    if (!o) {
        io_done(io, IOERR_NOCMD);           /* the low-level interface has no commands */
        return;
    }
    if (o->reaped) {                        /* its program went; nothing plays it now */
        io_done(io, IOERR_ABORTED);
        return;
    }
    switch (io->io_Command) {
    case CMD_WRITE:
        write_cmd(o, io);
        return;
    case CMD_STOP:
        ObtainSemaphore(&unit_lock);
        if (o->unit) {
            o->unit->stopped++;
            o->stops++;
        }
        ReleaseSemaphore(&unit_lock);
        break;
    case CMD_START:
        ObtainSemaphore(&unit_lock);
        if (o->unit) {
            if (o->stops)
                o->stops--;
            if (o->unit->stopped > 0 && --o->unit->stopped == 0)
                unit_wake(o->unit);
        }
        ReleaseSemaphore(&unit_lock);
        break;
    case CMD_FLUSH:
    case CMD_RESET: {
        struct opener *p;
        ULONG n = 0;

        ObtainSemaphore(&unit_lock);
        if (o->unit)
            for (p = (struct opener *)o->unit->openers.lh_Head; p->node.ln_Succ;
                 p = (struct opener *)p->node.ln_Succ) {
                ObtainSemaphore(&p->lock);
                n += abort_all(p);
                ReleaseSemaphore(&p->lock);
            }
        ReleaseSemaphore(&unit_lock);
        STD(io)->io_Actual = n;
        break;
    }
    case NSCMD_DEVICEQUERY: {
        struct NSDeviceQueryResult *q = STD(io)->io_Data;

        if (!q || STD(io)->io_Length < sizeof(*q)) {
            io_done(io, IOERR_BADLENGTH);
            return;
        }
        q->nsdqr_DevQueryFormat = 0;
        q->nsdqr_SizeAvailable = sizeof(*q);
        q->nsdqr_DeviceType = NSDEVTYPE_UNKNOWN;
        q->nsdqr_DeviceSubType = 0;
        q->nsdqr_SupportedCommands = (UWORD *)supported_cmds;
        STD(io)->io_Actual = sizeof(*q);
        break;
    }
    default:
        io_done(io, IOERR_NOCMD);           /* CMD_READ: no recording yet */
        return;
    }
    io_done(io, 0);
}

static LONG DevAbortIO(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
    struct opener *o = (struct opener *)io->io_Unit;
    struct req *r;
    LONG res = IOERR_NOCMD;

    (void)base;
    if (!o)
        return res;
    ObtainSemaphore(&o->lock);
    if ((r = req_find(o, io)) != NULL) {
        req_abort(o, r);
        res = 0;
    }
    ReleaseSemaphore(&o->lock);
    return res;
}

/* OpenDevice() on a unit: an opener, its puller, its place in the unit. */
static int unit_open(struct IORequest *io, ULONG unit, const char **why)
{
    struct unit *u;
    struct opener *o;
    struct Library *ari;
    LONG err = ARIERR_NOSERVER;

    /* Without a server there is nothing to play to. */
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (ari) {
        AriBase = ari;
        err = AriStartServer();
        CloseLibrary(ari);
    }
    if (err) {
        *why = ari ? "the server could not be started" : "no ari.library";
        return 0;
    }
    *why = "out of memory";
    o = AllocVec(sizeof(*o), MEMF_PUBLIC | MEMF_CLEAR);
    if (!o)
        return 0;
    InitSemaphore(&o->lock);
    new_list(&o->reqs);
    set_name(o->name);
    program_here(&o->owner);
    {
        struct ari_prefs_unit up;
        const struct mode *mode;

        read_unit_prefs(unit, &up);
        mode = mode_by_id(up.mode);
        o->rate = up.rate;
        o->pass = up.rate / 50;
        o->stereo = mode->stereo;
        memcpy(o->output, up.output, sizeof(o->output));
        /* Each write is scaled by 1/channels of the unit, as stock AHI does. */
        if (ari_chmix_init(&o->cm, ARI_MIX_OPS_BEST, o->rate, 4096 / up.channels, o->ch, VOICES,
                           o->snd, 2 * VOICES)) {
            *why = "the channel mixer could not be set up";
            FreeVec(o);
            return 0;
        }
        o->cm.hifi = mode->hifi;
    }
    o->cm.started = opener_started;
    o->cm.ctx = o;
    o->puller = CreateNewProcTags(NP_Entry, (ULONG)opener_main, NP_Name, (ULONG)"ahi.device",
                                  NP_Priority, PULLER_PRI, NP_StackSize, PULLER_STACK_IO,
                                  TAG_DONE);
    if (!o->puller) {
        *why = "the unit's process could not be started";
        FreeVec(o);
        return 0;
    }
    ask_process(o->puller, &o->start);
    if (!o->started) {
        *why = "the unit's process could not open ari.library, the timer or a signal";
        o->puller = NULL;
        FreeVec(o);
        return 0;
    }
    ObtainSemaphore(&unit_lock);
    u = units[unit];
    if (!u) {
        u = AllocVec(sizeof(*u), MEMF_PUBLIC | MEMF_CLEAR);
        if (!u) {
            ReleaseSemaphore(&unit_lock);
            ask_process(o->puller, &o->stop);
            FreeVec(o);
            return 0;
        }
        new_list(&u->openers);
        units[unit] = u;
    }
    o->unit = u;
    AddTail(&u->openers, &o->node);
    u->nopen++;
    ReleaseSemaphore(&unit_lock);
    io->io_Unit = (struct Unit *)o;
    return 1;
}

/* Takes the opener off its unit, and the unit when it is the last. */
static void unit_detach(struct opener *o)
{
    struct unit *u = o->unit;
    ULONG idx;

    ObtainSemaphore(&unit_lock);
    Remove(&o->node);
    if (o->stops) {                         /* a STOP its program never undid */
        u->stopped = u->stopped > (LONG)o->stops ? u->stopped - (LONG)o->stops : 0;
        if (!u->stopped)
            unit_wake(u);
    }
    if (--u->nopen == 0) {
        for (idx = 0; idx < UNITS; idx++)
            if (units[idx] == u)
                units[idx] = NULL;
        FreeVec(u);
    }
    o->unit = NULL;
    ReleaseSemaphore(&unit_lock);
}

static void unit_close(struct opener *o)
{
    if (o->reaped) {                        /* its puller ended long ago */
        FreeVec(o);
        return;
    }
    ObtainSemaphore(&o->lock);
    abort_all(o);                           /* programs close with nothing outstanding */
    ReleaseSemaphore(&o->lock);
    /* The puller reads o->unit: it goes before the unit can. */
    ask_process(o->puller, &o->stop);
    unit_detach(o);
    FreeVec(o);
}

/* Its program has gone (the puller calls this). The requests are dropped
 * without a reply: their reply ports went with the program. The opener
 * stays as it is, marked, for a close that may still come. */
static void opener_reap(struct opener *o)
{
    struct req *r;

    ObtainSemaphore(&o->lock);
    o->reaped = 1;                  /* first, so that no write is queued from here on */
    while ((r = (struct req *)o->reqs.lh_Head)->node.ln_Succ) {
        Remove(&r->node);
        FreeVec(r);
    }
    ReleaseSemaphore(&o->lock);
    unit_detach(o);
}

/* ---- device housekeeping -------------------------------------------------- */

static BPTR DevExpunge(REG(a6, struct DevBase *base))
{
    BPTR seglist;

    if (base->lib.lib_OpenCnt) {
        base->lib.lib_Flags |= LIBF_DELEXP;
        return 0;
    }
    seglist = base->seglist;
    Remove(&base->lib.lib_Node);
    ahi_req_exit();
    if (TimerBase)
        CloseDevice(&timer_io.tr_node);
    CloseLibrary(UtilityBase);
    CloseLibrary((struct Library *)DOSBase);
    FreeMem((UBYTE *)base - base->lib.lib_NegSize,
            base->lib.lib_NegSize + base->lib.lib_PosSize);
    return seglist;
}

static void DevOpen(REG(d0, ULONG unit), REG(a1, struct IORequest *io), REG(d1, ULONG flags),
                    REG(a6, struct DevBase *base))
{
    int version_ok = io->io_Message.mn_Length < sizeof(struct AHIRequest) ||
                     ((struct AHIRequest *)io)->ahir_Version <= DEV_VERSION;

    (void)flags;
    if (version_ok && unit == AHI_NO_UNIT) {
        base->lib.lib_OpenCnt++;
        base->lib.lib_Flags &= ~LIBF_DELEXP;
        io->io_Unit = NULL;
        io->io_Device = (struct Device *)base;
        io->io_Error = 0;
        return;
    }
    if (version_ok && unit < UNITS) {
        const char *why = "";

        /* unit_open waits for its puller, and exec may expunge the device
         * meanwhile: count the opener first. */
        base->lib.lib_OpenCnt++;
        base->lib.lib_Flags &= ~LIBF_DELEXP;
        if (unit_open(io, unit, &why)) {
            struct opener *o = (struct opener *)io->io_Unit;

            dev_log("open unit %lu for \"%s\": %lu Hz, %s", unit, o->name, o->rate,
                    o->stereo ? "stereo" : "mono");
            io->io_Device = (struct Device *)base;
            io->io_Error = 0;
            return;
        }
        base->lib.lib_OpenCnt--;
        dev_log("open unit %lu: refused (IOERR_OPENFAIL), %s", unit, why);
        io->io_Error = IOERR_OPENFAIL;
        io->io_Device = NULL;
        return;
    }
    dev_log("open unit %lu%s: refused (IOERR_OPENFAIL)", unit,
            !version_ok ? ", a newer version asked for" : unit >= UNITS && unit != AHI_NO_UNIT
                                                              ? ", no such unit" : "");
    io->io_Error = IOERR_OPENFAIL;
    io->io_Device = NULL;
}

static BPTR DevClose(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
    dev_log_flush();                    /* an error count still owed */
    if (io->io_Unit)
        unit_close((struct opener *)io->io_Unit);
    io->io_Unit = NULL;
    io->io_Device = NULL;
    if (--base->lib.lib_OpenCnt == 0 && (base->lib.lib_Flags & LIBF_DELEXP))
        return DevExpunge(base);
    return 0;
}

static ULONG DevReserved(void)
{
    return 0;
}

static struct DevBase *DevInit(REG(d0, struct DevBase *base), REG(a0, BPTR seglist),
                               REG(a6, struct ExecBase *sysbase))
{
    SysBase = sysbase;
    base->lib.lib_Node.ln_Type = NT_DEVICE;
    base->lib.lib_Node.ln_Name = (char *)dev_name;
    base->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    base->lib.lib_Version = DEV_VERSION;
    base->lib.lib_Revision = DEV_REVISION;
    base->lib.lib_IdString = (APTR)dev_id;
    base->seglist = seglist;
    InitSemaphore(&unit_lock);
    DOSBase = (struct DosLibrary *)OpenLibrary((STRPTR)"dos.library", 37);
    UtilityBase = OpenLibrary((STRPTR)"utility.library", 37);
    /* The timer, for the event log's clock alone (ReadEClock; a bare
     * request is enough): without it the device runs and only logs nothing. */
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, &timer_io.tr_node, 0) == 0)
        TimerBase = timer_io.tr_node.io_Device;
    ahi_req_init();             /* the requester says so if one is missing */
    if (!DOSBase || !UtilityBase) {
        if (TimerBase)
            CloseDevice(&timer_io.tr_node);
        ahi_req_exit();
        if (UtilityBase)
            CloseLibrary(UtilityBase);
        if (DOSBase)
            CloseLibrary((struct Library *)DOSBase);
        FreeMem((UBYTE *)base - base->lib.lib_NegSize,
                base->lib.lib_NegSize + base->lib.lib_PosSize);
        return NULL;
    }
    return base;
}

/* The device's six standard vectors, then AHI's functions in ahi_lib.sfd
 * order (the FD's bias is 42). */
static const APTR functions[] = {
    (APTR)DevOpen,
    (APTR)DevClose,
    (APTR)DevExpunge,
    (APTR)DevReserved,
    (APTR)DevBeginIO,
    (APTR)DevAbortIO,
    (APTR)DevAllocAudioA,
    (APTR)DevFreeAudio,
    (APTR)DevPrivate,           /* AHI_KillAudio */
    (APTR)DevControlAudioA,
    (APTR)DevSetVol,
    (APTR)DevSetFreq,
    (APTR)DevSetSound,
    (APTR)DevSetEffect,
    (APTR)DevLoadSound,
    (APTR)DevUnloadSound,
    (APTR)DevNextAudioID,
    (APTR)DevGetAudioAttrsA,
    (APTR)DevBestAudioIDA,
    (APTR)DevAllocAudioRequestA,
    (APTR)DevAudioRequestA,
    (APTR)DevFreeAudioRequest,
    (APTR)DevPlayA,
    (APTR)DevSampleFrameSize,
    (APTR)DevPrivate,           /* AHI_AddAudioMode */
    (APTR)DevPrivate,           /* AHI_RemoveAudioMode */
    (APTR)DevPrivate,           /* AHI_LoadModeFile */
    (APTR)-1
};

static const ULONG init_table[] = {
    sizeof(struct DevBase),
    (ULONG)functions,
    0,
    (ULONG)DevInit
};

static const struct Resident romtag __attribute__((used)) = {
    RTC_MATCHWORD,
    (struct Resident *)&romtag,
    (APTR)(&romtag + 1),
    RTF_AUTOINIT,
    DEV_VERSION,
    NT_DEVICE,
    0,
    (char *)dev_name,
    (char *)dev_id,
    (APTR)init_table
};
