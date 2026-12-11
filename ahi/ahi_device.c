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

#include <ari/core/chmix.h>
#include <ari/core/clip.h>
#include <ari/core/version.h>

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

static const char dev_name[] = "ahi.device";
static const char dev_id[] = "ahi.device " DEV_VERSTR " (" ARI_BUILD_DATE ")";
static const char dev_ver[] __attribute__((used)) =
    "$VER: ahi.device " DEV_VERSTR " (" ARI_BUILD_DATE ")";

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

static const struct mode *find_mode(ULONG id)
{
    ULONG i;

    if (id == AHI_DEFAULT_ID)
        return &modes[0];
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
    struct Process *puller;
    struct Message start;       /* to the puller; replied once it runs */
    struct Message stop;        /* to the puller; replied as it exits */
    LONG started;               /* the puller's answer to start */
    /* The puller's: */
    ULONG tick_carry;
    int32_t acc[BLOCK * 2];
    WORD out[BLOCK * 2];
};

/* The channel and sound arrays follow the structure. */
#define CHANNELS(a) ((struct ari_channel *)((UBYTE *)(a) + sizeof(struct alloc)))
#define SOUNDS(a) ((struct ari_ch_sound *)(CHANNELS(a) + (a)->nchannels))

/* ---- calling a program's hook -------------------------------------------
 *
 * Entered with a0 = hook, a2 = the AHIAudioCtrl, a1 = the message; the
 * program's function keeps only d2-d7/a2-a6. */

ULONG call_hook(struct Hook *h, APTR ctrl, APTR msg);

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

/* Mixes n frames into the output buffer, in the stream's format; returns
 * the bytes. */
static ULONG mix_block(struct alloc *a, ULONG n)
{
    ULONG i;

    memset(a->acc, 0, n * 2 * sizeof(int32_t));
    ari_chmix_mix(&a->cm, a->acc, n);
    if (a->mode->stereo) {
        for (i = 0; i < n * 2; i++)
            a->out[i] = ari_clip16(a->acc[i] >> ARI_MIX_SHIFT);
        return n * 4;
    }
    for (i = 0; i < n; i++)
        a->out[i] = ari_clip16((a->acc[2 * i] + a->acc[2 * i + 1]) >> ARI_MIX_SHIFT);
    return n * 2;
}

static void puller_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct Message *m;
    struct alloc *a;
    struct AriStream *s = NULL;
    struct Library *ari;
    ULONG pmask = 1UL << me->pr_MsgPort.mp_SigBit, smask, tick_left = 0, pend = 0, off = 0;
    ULONG fsize, wm_frames, produced = 0;
    LONG err;
    int want = 1, closed = 0;
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
    int timer = tr && OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, &tr->tr_node, 0) == 0;

    WaitPort(&me->pr_MsgPort);
    m = GetMsg(&me->pr_MsgPort);
    a = (struct alloc *)((UBYTE *)m - offsetof(struct alloc, start));
    fsize = a->mode->stereo ? 4 : 2;
    wm_frames = WATERMARK_MS * a->mixfreq / 1000;
    ari = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (ari && timer) {
        AriBase = ari;
        s = AriOpenStream(ARIA_Format, a->mode->stereo ? ARIFMT_S16_STEREO : ARIFMT_S16_MONO,
                          ARIA_Rate, a->mixfreq,
                          ARIA_BufferMs, WATERMARK_MS + 2 * (BLOCK * 1000 / a->mixfreq) + 20,
                          ARIA_WatermarkMs, WATERMARK_MS,
                          ARIA_Name, (ULONG)a->name,
                          ARIA_Error, (ULONG)&err,
                          TAG_DONE);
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
            pend = mix_block(a, n);
            ReleaseSemaphore(&a->lock);
            tick_left -= n;
            produced += n;
            off = 0;
        }
        if (closed) {
            /* The server has gone. The program's player keeps running in
             * time, unheard. */
            ULONG frames = pend / fsize;

            pend = 0;
            if (timed_wait(tr, frames * 1000000 / a->mixfreq, pmask) &&
                (m = GetMsg(&me->pr_MsgPort)) != NULL)
                break;
            want = 1;
            continue;
        }
        if (pend) {
            LONG n = AriWriteStream(s, (UBYTE *)a->out + off, pend / fsize, 0);

            if (n < 0) {
                closed = 1;
                continue;
            }
            off += n * fsize;
            pend -= n * fsize;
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

static ULONG start_puller(struct alloc *a)
{
    if (a->puller)
        return AHIE_OK;
    a->puller = CreateNewProcTags(NP_Entry, (ULONG)puller_main, NP_Name, (ULONG)"ahi.device",
                                  NP_Priority, PULLER_PRI, NP_StackSize, PULLER_STACK,
                                  TAG_DONE);
    if (!a->puller)
        return AHIE_NOMEM;
    ask_puller(a, &a->start);
    if (!a->started) {          /* no stream (no server), or no timer */
        a->puller = NULL;
        return AHIE_UNKNOWN;
    }
    return AHIE_OK;
}

/* ---- the low-level calls ------------------------------------------------ */

static void set_name(struct alloc *a)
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

        memcpy(a->name, b + 1, n);
        file = (const char *)FilePart((STRPTR)a->name);
        memmove(a->name, file, strlen(file) + 1);
    } else if (task_name)
        strncpy(a->name, task_name, NAME_LEN - 1);
    if (!a->name[0])
        strcpy(a->name, "AHI");
}

static struct AHIAudioCtrl *DevAllocAudioA(REG(a1, struct TagItem *tags),
                                           REG(a6, struct DevBase *base))
{
    struct TagItem *ti;
    struct alloc *a;
    const struct mode *mode;
    ULONG id = AHI_DEFAULT_ID, freq = AHI_DEFAULT_FREQ, channels = 0, sounds = 0, size;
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
    mode = find_mode(id);
    if (!mode || !have_ch || !have_snd || !channels || channels > MAX_CHANNELS ||
        sounds > MAX_SOUNDS)
        return NULL;
    if (player_func && !pfreq)
        return NULL;            /* AHIA_PlayerFreq must go with the hook */

    size = sizeof(struct alloc) + channels * sizeof(struct ari_channel) +
           sounds * sizeof(struct ari_ch_sound);
    a = AllocVec(size, MEMF_PUBLIC | MEMF_CLEAR);
    if (!a)
        return NULL;
    a->mode = mode;
    a->mixfreq = freq ? freqs[nearest_freq(freq)] : DEFAULT_FREQ;
    a->nchannels = (UWORD)channels;
    a->nsounds = (UWORD)sounds;
    a->sound_func = sound_func;
    a->player_func = player_func;
    a->player_freq = pfreq;
    a->master = 0x10000;
    a->pub.ahiac_UserData = user;
    InitSemaphore(&a->lock);
    set_name(a);
    if (ari_chmix_init(&a->cm, &ari_mix_ops_c, a->mixfreq, 4096, CHANNELS(a), a->nchannels,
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
        FreeVec(a);
        return NULL;
    }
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
            if (ti->ti_Data)
                err = start_puller(a);
            else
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
    if (type != AHIST_SAMPLE && type != AHIST_DYNAMICSAMPLE)
        return AHIE_BADSOUNDTYPE;
    st = sample_type(si->ahisi_Type);
    if (st == ~0UL)
        return AHIE_BADSAMPLETYPE;
    /* A dynamic sample at address 0 with length ~0 plays from whatever
     * address SetSound() is given: not supported. */
    if (!si->ahisi_Address || si->ahisi_Length == 0xffffffffUL)
        return AHIE_BADSOUNDTYPE;
    ObtainSemaphore(&a->lock);
    if (ari_chmix_load(&a->cm, (UWORD)sound, (UBYTE)st, si->ahisi_Address, si->ahisi_Length))
        err = AHIE_BADSOUNDTYPE;
    ReleaseSemaphore(&a->lock);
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

/* ---- the requester: not built yet ----------------------------------------- */

static struct AHIAudioModeRequester *DevAllocAudioRequestA(REG(a0, struct TagItem *tags),
                                                           REG(a6, struct DevBase *base))
{
    (void)tags;
    (void)base;
    return AllocVec(sizeof(struct AHIAudioModeRequester), MEMF_PUBLIC | MEMF_CLEAR);
}

/* Cancelled, as far as the program can tell. */
static BOOL DevAudioRequestA(REG(a0, struct AHIAudioModeRequester *req),
                             REG(a1, struct TagItem *tags), REG(a6, struct DevBase *base))
{
    (void)tags;
    (void)base;
    SetIoErr(req ? 0 : ERROR_NO_FREE_STORE);
    return FALSE;
}

static void DevFreeAudioRequest(REG(a0, struct AHIAudioModeRequester *req),
                                REG(a6, struct DevBase *base))
{
    (void)base;
    if (req)
        FreeVec(req);
}

/* AHI's own tools' private calls. */
static ULONG DevPrivate(void)
{
    return 0;
}

/* ---- the device interface: not built yet ---------------------------------- */

static void DevBeginIO(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
    (void)base;
    io->io_Error = IOERR_NOCMD;
    if (!(io->io_Flags & IOF_QUICK))
        ReplyMsg(&io->io_Message);
}

static LONG DevAbortIO(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
    (void)io;
    (void)base;
    return IOERR_NOCMD;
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
    CloseLibrary(UtilityBase);
    CloseLibrary((struct Library *)DOSBase);
    FreeMem((UBYTE *)base - base->lib.lib_NegSize,
            base->lib.lib_NegSize + base->lib.lib_PosSize);
    return seglist;
}

static void DevOpen(REG(d0, ULONG unit), REG(a1, struct IORequest *io), REG(d1, ULONG flags),
                    REG(a6, struct DevBase *base))
{
    (void)flags;
    if (unit == AHI_NO_UNIT &&
        (io->io_Message.mn_Length < sizeof(struct AHIRequest) ||
         ((struct AHIRequest *)io)->ahir_Version <= DEV_VERSION)) {
        base->lib.lib_OpenCnt++;
        base->lib.lib_Flags &= ~LIBF_DELEXP;
        io->io_Device = (struct Device *)base;
        io->io_Error = 0;
        return;
    }
    /* The device interface (units 0 to 3) is not built yet. */
    io->io_Error = IOERR_OPENFAIL;
    io->io_Device = NULL;
}

static BPTR DevClose(REG(a1, struct IORequest *io), REG(a6, struct DevBase *base))
{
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
    DOSBase = (struct DosLibrary *)OpenLibrary((STRPTR)"dos.library", 37);
    UtilityBase = OpenLibrary((STRPTR)"utility.library", 37);
    if (!DOSBase || !UtilityBase) {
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
