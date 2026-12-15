/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * ari.library: the client side of ARI (docs/api.md). Control calls go to
 * the server as AriCommand messages; ring writes and drains run in the
 * caller's task with no server round trip.
 *
 * Built without startup code: the ROMTag and function table are here, in
 * SFD order (sfd/ari_lib.sfd), so the vector does not depend on link
 * order. One data segment serves every opener; nothing in it changes after
 * init, so no locking is needed.
 */

#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/execbase.h>
#include <exec/initializers.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>

#include <libraries/ari.h>
#include <ari/core/version.h>
#include <ari/private/protocol.h>

#define REG(r, arg) arg __asm(#r)

/* Returning -1 if run as a program. Must be the first code in the file:
 * the file is compiled with -fno-toplevel-reorder and linked first. */
__asm__(".text\n\tmoveq #-1,d0\n\trts\n");

#define LIB_REVISION 0
#define STR_(x) #x
#define STR(x) STR_(x)
#define LIB_VERSTR STR(ARI_VERSION) "." STR(LIB_REVISION)

struct AriBase {
    struct Library lib;
    UWORD pad;
    BPTR seglist;
};

struct ExecBase *SysBase;
struct Library *UtilityBase;

static const char lib_name[] = ARINAME;
static const char lib_id[] = "ari.library " LIB_VERSTR " (" ARI_BUILD_DATE ")";
static const char lib_ver[] __attribute__((used)) =
    "$VER: ari.library " LIB_VERSTR " (" ARI_BUILD_DATE ")";

/* The library's view of a stream. struct AriStream comes first; clients
 * see only that part. */
struct Stream {
    struct AriStream pub;
    struct AriRing *ring;
    struct Task *task;          /* the opener, which owns the signal bit */
    BYTE sigbit;
};

/* ---- talking to the server --------------------------------------------- */

static void set_error(struct TagItem *tags, ULONG tag, LONG err)
{
    struct TagItem *t = FindTagItem(tag, tags);

    if (t && t->ti_Data)
        *(LONG *)t->ti_Data = err;
}

/* Starts the server, C:ARI, if it is not running, and waits up to 2 s for
 * its port. A task that is not a process cannot start a program. The
 * server starts in SYS:, not the caller's directory, which it would keep
 * locked for as long as it runs (a floppy, say). */
static int server_running(void);

static LONG start_server(void)
{
    struct Library *DOSBase;
    struct Task *me = FindTask(NULL);
    struct TagItem tags[6];
    BPTR in, out, dir;
    LONG err = ARIERR_NOSERVER, i;

    if (server_running())
        return ARIERR_OK;
    if (me->tc_Node.ln_Type != NT_PROCESS)
        return ARIERR_NOSERVER;
    DOSBase = OpenLibrary((STRPTR)"dos.library", 37);
    if (!DOSBase)
        return ARIERR_NOSERVER;
    in = Open((STRPTR)"NIL:", MODE_OLDFILE);
    out = Open((STRPTR)"NIL:", MODE_NEWFILE);
    /* SystemTagList, not the varargs SystemTags: that is a function using
     * a global DOSBase, which this library does not have. */
    tags[0].ti_Tag = SYS_Input;
    tags[0].ti_Data = (ULONG)in;
    tags[1].ti_Tag = SYS_Output;
    tags[1].ti_Data = (ULONG)out;
    tags[2].ti_Tag = SYS_Asynch;
    tags[2].ti_Data = TRUE;
    dir = Lock((STRPTR)"SYS:", SHARED_LOCK);
    tags[3].ti_Tag = dir ? NP_CurrentDir : TAG_IGNORE;
    tags[3].ti_Data = (ULONG)dir;
    /* A request for the shell that runs the command; whether System()
     * passes it on is not tested. What protects the server is its own
     * stack swap (its __stack, server/main.c), which happens anyway if
     * what it gets is smaller. */
    tags[4].ti_Tag = NP_StackSize;
    tags[4].ti_Data = 16384;
    tags[5].ti_Tag = TAG_DONE;
    if (in && out && SystemTagList((STRPTR)"C:ARI", tags) != -1) {
        in = out = dir = 0;     /* the new process has them */
        for (i = 0; i < 50 && !server_running(); i++)
            Delay(TICKS_PER_SECOND / 25);
        if (server_running())
            err = ARIERR_OK;
    }
    if (in)
        Close(in);
    if (out)
        Close(out);
    if (dir)
        UnLock(dir);
    CloseLibrary(DOSBase);
    return err;
}

static int server_running(void)
{
    int found;

    Forbid();
    found = FindPort((STRPTR)ARI_PORTNAME) != NULL;
    Permit();
    return found;
}

static LONG LibStartServer(REG(a6, struct AriBase *base))
{
    (void)base;
    return start_server();
}

/* ---- streams ------------------------------------------------------------ */

static struct AriStream *LibOpenStreamA(REG(a0, struct TagItem *tags),
                                        REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;
    struct Stream *s;
    LONG err;

    (void)base;
    s = AllocVec(sizeof(*s), MEMF_PUBLIC | MEMF_CLEAR);
    if (!s) {
        set_error(tags, ARIA_Error, ARIERR_NOMEM);
        return NULL;
    }
    s->task = FindTask(NULL);
    s->sigbit = AllocSignal(-1);
    if (s->sigbit < 0) {
        FreeVec(s);
        set_error(tags, ARIA_Error, ARIERR_NOSIGNAL);
        return NULL;
    }
    ari_init_command(&cmd);
    cmd.ac_Tags = tags;
    cmd.ac_Arg[0] = 1UL << s->sigbit;
    err = start_server();
    if (!err)
        err = ari_send_command(&cmd, ARICMD_OPEN_STREAM);
    set_error(tags, ARIA_Error, err);
    if (err) {
        FreeSignal(s->sigbit);
        FreeVec(s);
        return NULL;
    }
    s->ring = cmd.ac_Result;
    s->pub.as_Version = ARI_STREAM_VERSION;
    s->pub.as_FrameSize = (UWORD)s->ring->ar_FrameSize;
    s->pub.as_ID = cmd.ac_Arg[0];
    s->pub.as_SignalMask = 1UL << s->sigbit;
    return &s->pub;
}

/* A ring the server has closed is the client's to free (docs/api.md). */
static VOID LibCloseStream(REG(a0, struct AriStream *stream), REG(a6, struct AriBase *base))
{
    struct Stream *s = (struct Stream *)stream;
    struct AriCommand cmd;

    (void)base;
    if (!s)
        return;
    if (s->ring->ar_ServerFlags & ARIRF_CLOSED) {
        FreeVec(s->ring);
    } else {
        ari_init_command(&cmd);
        cmd.ac_Arg[0] = s->pub.as_ID;
        cmd.ac_Task = s->task;      /* the server checks the opener */
        /* A server quitting by force marks the rings closed before it
         * stops answering, so a refused close finds the flag set. */
        if (ari_send_command(&cmd, ARICMD_CLOSE_STREAM) &&
            (s->ring->ar_ServerFlags & ARIRF_CLOSED))
            FreeVec(s->ring);
    }
    /* The bit belongs to the opener; from another task it is left. */
    if (FindTask(NULL) == s->task)
        FreeSignal(s->sigbit);
    FreeVec(s);
}

/* Waits for the stream's signal. 1 if Ctrl-C came instead; the break is
 * consumed, and the caller hears of it by ARIERR_BREAK. */
static int wait_or_break(struct Stream *s)
{
    return (Wait(s->pub.as_SignalMask | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) != 0;
}

static LONG LibWriteStream(REG(a0, struct AriStream *stream), REG(a1, CONST_APTR buffer),
                           REG(d0, ULONG frames), REG(d1, ULONG flags),
                           REG(a6, struct AriBase *base))
{
    struct Stream *s = (struct Stream *)stream;
    struct AriRing *r = s->ring;
    const UBYTE *src = buffer;
    UBYTE *data = (UBYTE *)r + r->ar_HeaderSize;
    ULONG fs = r->ar_FrameSize, done = 0;

    (void)base;
    for (;;) {
        ULONG space, n, off, run;

        if (r->ar_ServerFlags & ARIRF_CLOSED)
            return done ? (LONG)done : -ARIERR_CLOSED;
        space = r->ar_Size - (r->ar_Write - r->ar_Read);
        n = space / fs;
        if (n > frames - done)
            n = frames - done;
        if (n) {
            off = r->ar_Write & (r->ar_Size - 1);
            run = r->ar_Size - off;
            if (run > n * fs)
                run = n * fs;
            CopyMem((APTR)(src + done * fs), data + off, run);
            if (run < n * fs)
                CopyMem((APTR)(src + done * fs + run), data, n * fs - run);
            r->ar_Write += n * fs;      /* after the data: the server may read it now */
            done += n;
        }
        if (done == frames || !(flags & ARIWF_WAIT))
            return (LONG)done;
        if (wait_or_break(s))
            return done ? (LONG)done : -ARIERR_BREAK;
    }
}

static LONG LibGetWriteBuffer(REG(a0, struct AriStream *stream), REG(a1, APTR *buffer),
                              REG(a2, ULONG *frames), REG(a6, struct AriBase *base))
{
    struct Stream *s = (struct Stream *)stream;
    struct AriRing *r = s->ring;
    ULONG off = r->ar_Write & (r->ar_Size - 1);
    ULONG space = r->ar_Size - (r->ar_Write - r->ar_Read);
    ULONG run = r->ar_Size - off;

    (void)base;
    *buffer = (UBYTE *)r + r->ar_HeaderSize + off;
    *frames = 0;
    if (r->ar_ServerFlags & ARIRF_CLOSED)
        return ARIERR_CLOSED;
    *frames = (space < run ? space : run) / r->ar_FrameSize;
    return ARIERR_OK;
}

static VOID LibCommitWrite(REG(a0, struct AriStream *stream), REG(d0, ULONG frames),
                           REG(a6, struct AriBase *base))
{
    struct Stream *s = (struct Stream *)stream;
    struct AriRing *r = s->ring;
    ULONG space = r->ar_Size - (r->ar_Write - r->ar_Read);

    (void)base;
    if (frames * r->ar_FrameSize > space)
        frames = space / r->ar_FrameSize;
    r->ar_Write += frames * r->ar_FrameSize;
}

static LONG LibDrainStream(REG(a0, struct AriStream *stream), REG(d0, ULONG flags),
                           REG(a6, struct AriBase *base))
{
    struct Stream *s = (struct Stream *)stream;
    struct AriRing *r = s->ring;

    (void)base;
    if (r->ar_ServerFlags & ARIRF_CLOSED)
        return ARIERR_CLOSED;
    r->ar_ClientFlags |= ARICF_DRAIN;
    if (flags & ARIDF_NOWAIT)
        return ARIERR_OK;
    for (;;) {
        if (r->ar_ServerFlags & ARIRF_DRAINED)
            return ARIERR_OK;
        if (r->ar_ServerFlags & ARIRF_CLOSED)
            return ARIERR_CLOSED;
        if (wait_or_break(s))
            return ARIERR_BREAK;
    }
}

/* ---- objects ------------------------------------------------------------ */

static ULONG LibNextObject(REG(d0, ULONG type), REG(d1, ULONG previd), REG(a0, LONG *error),
                           REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;
    LONG err;

    (void)base;
    ari_init_command(&cmd);
    cmd.ac_Arg[0] = type;
    cmd.ac_Arg[1] = previd;
    err = ari_send_command(&cmd, ARICMD_NEXT_OBJECT);
    if (error)
        *error = err;
    return err ? 0 : cmd.ac_Arg[0];
}

static ULONG LibGetAttrsA(REG(d0, ULONG id), REG(a0, struct TagItem *tags),
                          REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;
    LONG err;

    (void)base;
    ari_init_command(&cmd);
    cmd.ac_Arg[0] = id;
    cmd.ac_Tags = tags;
    err = ari_send_command(&cmd, ARICMD_GET_ATTRS);
    set_error(tags, ARIA_Error, err);
    return err ? 0 : cmd.ac_Arg[0];
}

static LONG LibSetAttrsA(REG(d0, ULONG id), REG(a0, struct TagItem *tags),
                         REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;
    LONG err;

    (void)base;
    ari_init_command(&cmd);
    cmd.ac_Arg[0] = id;
    cmd.ac_Tags = tags;
    err = ari_send_command(&cmd, ARICMD_SET_ATTRS);
    set_error(tags, ARIA_Error, err);
    return err;
}

/* ---- notification ------------------------------------------------------- */

/* The handle is the server's notify ID, which is never 0. */
static APTR LibAddNotifyA(REG(a0, struct TagItem *tags), REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;
    LONG err;

    (void)base;
    ari_init_command(&cmd);
    cmd.ac_Tags = tags;
    err = ari_send_command(&cmd, ARICMD_ADD_NOTIFY);
    set_error(tags, ARIN_Error, err);
    return err ? NULL : (APTR)cmd.ac_Arg[0];
}

static VOID LibRemNotify(REG(a0, APTR handle), REG(a6, struct AriBase *base))
{
    struct AriCommand cmd;

    (void)base;
    if (!handle)
        return;
    ari_init_command(&cmd);
    cmd.ac_Arg[0] = (ULONG)handle;
    ari_send_command(&cmd, ARICMD_REM_NOTIFY);
}

static CONST_STRPTR LibErrorText(REG(d0, LONG error), REG(a6, struct AriBase *base))
{
    static const char *const text[] = {
        "no error",
        "the ARI server is not running",
        "out of memory",
        "a tag value is out of range",
        "format or rate not supported",
        "no such object",
        "attribute cannot be set",
        "busy",
        "no free signal bit",
        "the stream was closed by the server",
        "server and library versions disagree",
        "no such output, or it is not active",
        "interrupted by Ctrl-C",
    };

    (void)base;
    if (error < 0)
        error = -error;
    if (error >= (LONG)(sizeof(text) / sizeof(text[0])))
        return (CONST_STRPTR)"unknown error";
    return (CONST_STRPTR)text[error];
}

/* ---- library housekeeping ----------------------------------------------- */

static BPTR LibExpunge(REG(a6, struct AriBase *base))
{
    BPTR seglist;

    if (base->lib.lib_OpenCnt) {
        base->lib.lib_Flags |= LIBF_DELEXP;
        return 0;
    }
    seglist = base->seglist;
    Remove(&base->lib.lib_Node);
    CloseLibrary(UtilityBase);
    FreeMem((UBYTE *)base - base->lib.lib_NegSize,
            base->lib.lib_NegSize + base->lib.lib_PosSize);
    return seglist;
}

static struct AriBase *LibOpen(REG(a6, struct AriBase *base))
{
    base->lib.lib_OpenCnt++;
    base->lib.lib_Flags &= ~LIBF_DELEXP;
    return base;
}

static BPTR LibClose(REG(a6, struct AriBase *base))
{
    if (--base->lib.lib_OpenCnt == 0 && (base->lib.lib_Flags & LIBF_DELEXP))
        return LibExpunge(base);
    return 0;
}

static ULONG LibReserved(void)
{
    return 0;
}

static struct AriBase *LibInit(REG(d0, struct AriBase *base), REG(a0, BPTR seglist),
                               REG(a6, struct ExecBase *sysbase))
{
    SysBase = sysbase;
    base->lib.lib_Node.ln_Type = NT_LIBRARY;
    base->lib.lib_Node.ln_Name = (char *)lib_name;
    base->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    base->lib.lib_Version = ARI_VERSION;
    base->lib.lib_Revision = LIB_REVISION;
    base->lib.lib_IdString = (APTR)lib_id;
    base->seglist = seglist;
    UtilityBase = OpenLibrary((STRPTR)"utility.library", 37);
    if (!UtilityBase) {
        FreeMem((UBYTE *)base - base->lib.lib_NegSize,
                base->lib.lib_NegSize + base->lib.lib_PosSize);
        return NULL;
    }
    return base;
}

/* In SFD order after the four standard vectors. FROZEN from 1.0. */
static const APTR functions[] = {
    (APTR)LibOpen,
    (APTR)LibClose,
    (APTR)LibExpunge,
    (APTR)LibReserved,
    (APTR)LibOpenStreamA,
    (APTR)LibCloseStream,
    (APTR)LibWriteStream,
    (APTR)LibGetWriteBuffer,
    (APTR)LibCommitWrite,
    (APTR)LibDrainStream,
    (APTR)LibNextObject,
    (APTR)LibGetAttrsA,
    (APTR)LibSetAttrsA,
    (APTR)LibAddNotifyA,
    (APTR)LibRemNotify,
    (APTR)LibErrorText,
    (APTR)LibStartServer,
    (APTR)-1
};

static const ULONG init_table[] = {
    sizeof(struct AriBase),
    (ULONG)functions,
    0,
    (ULONG)LibInit
};

static const struct Resident romtag __attribute__((used)) = {
    RTC_MATCHWORD,
    (struct Resident *)&romtag,
    (APTR)(&romtag + 1),
    RTF_AUTOINIT,
    ARI_VERSION,
    NT_LIBRARY,
    0,
    (char *)lib_name,
    (char *)lib_id,
    (APTR)init_table
};
