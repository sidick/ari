/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriCtl NAME,ID/K/N,GAIN/K,MASTER/K,MUTE/K,PAN/K/N,SET/S,LIST/S,SAVE/S,USE/S,
 *        START/S,WATCH/S,RELEASE/S,RESUME/S,QUIT/S,FORCE/S,OUTPUT/K,REPORT/S
 *
 *   AriCtl [LIST]                outputs, each with its streams
 *   AriCtl AmigaAMP GAIN=-6dB    set the streams of that name (or that output)
 *   AriCtl ID=4 GAIN=80 MUTE=NO PAN=-50
 *   AriCtl AmigaAMP OUTPUT=null  move its streams to that output (name or ID)
 *   AriCtl MASTER=50             the default output's gain (or the named one's)
 *   AriCtl AmigaAMP SAVE         keep its gain and mute for the next time it
 *                                plays: ENVARC:ARI/Streams and ENV:ARI/Streams
 *   AriCtl USE                   the same for every stream, ENV: only
 *   AriCtl START                 start the server (C:ARI) if it is not running
 *   AriCtl WATCH                 print notifications until Ctrl-C
 *   AriCtl RELEASE [paula]       free an output's hardware (default output)
 *   AriCtl RESUME [paula]        take it back when wanted
 *   AriCtl QUIT [FORCE]          stop the server
 *   AriCtl REPORT                everything a bug report needs, to paste
 *
 * NAME is a stream's name (or its owner's, if it has none) or an output's;
 * every stream of that name is set, and NAME alone lists them. Names match
 * ignoring case, by the first 31 characters the server keeps. SAVE and
 * USE rewrite the Streams file: its comments are not kept, and one with a
 * line AriCtl cannot read is left alone. Gains are a percentage (80, 80%, 50.5)
 * or decibels (-6dB); PAN is -100 (left) to 100 (right); MUTE is YES or NO.
 * SET, from the first AriCtl, is still accepted and needs nothing.
 */

#include <dos/dos.h>
#include <dos/dosasl.h>
#include <dos/var.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <string.h>

#include <ari/core/prefs.h>
#include <ari/core/report.h>
#include <ari/core/version.h>
#include <ari/private/logfile.h>
#include <ari/private/protocol.h>
#include <ari/private/stackprobe.h>

#include "keep.h"

static const char version[] __attribute__((used)) =
    "$VER: AriCtl " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

/* The command's own stack, swapped in by libnix if the Shell's is smaller
 * (tools/CMakeLists.txt pulls the swap code in; docs/stack.md). */
unsigned long __stack = 8192;

#define TEMPLATE "NAME,ID/K/N,GAIN/K,MASTER/K,MUTE/K,PAN/K/N,SET/S,LIST/S,SAVE/S,USE/S," \
                 "START/S,WATCH/S,RELEASE/S,RESUME/S,QUIT/S,FORCE/S,OUTPUT/K,REPORT/S"
enum { ARG_NAME, ARG_ID, ARG_GAIN, ARG_MASTER, ARG_MUTE, ARG_PAN, ARG_SET, ARG_LIST,
       ARG_SAVE, ARG_USE, ARG_START, ARG_WATCH, ARG_RELEASE, ARG_RESUME, ARG_QUIT,
       ARG_FORCE, ARG_OUTPUT, ARG_REPORT, ARG_COUNT };

#define MAX_OBJECTS    128

struct Library *AriBase;

static void fault(LONG err)
{
    Printf((STRPTR)"AriCtl: %s\n", (ULONG)AriErrorText(err));
}

/* The state and format names are the core's (ari/core/report.h), shared
 * with the report. */
#define state_name(st)  ari_report_state(st)
#define format_name(f)  ari_report_format(f)

/* A peak, 0..32767, as a whole percentage of full scale. */
static ULONG peak_pc(ULONG p)
{
    ULONG pc = (p * 100 + 16383) / 32767;

    return p && !pc ? 1 : pc;
}

static void list_stream(ULONG id)
{
    char name[ARI_NAME_LEN] = "", owner[ARI_NAME_LEN] = "", g[8], pan[16];
    ULONG fmt = 0, rate = 0, state = 0, gain = 0, mute = 0, pl = 0, pr = 0;
    ULONG under = 0, lat = 0;
    LONG p = 0, pri = 0;

    STACKPROBE("AriCtl", "AriGetAttrs",
    AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, ARIA_Format, (ULONG)&fmt,
                ARIA_Rate, (ULONG)&rate, ARIA_State, (ULONG)&state,
                ARIA_Gain, (ULONG)&gain, ARIA_Pan, (ULONG)&p, ARIA_Mute, (ULONG)&mute,
                ARIA_Priority, (ULONG)&pri, ARIA_PeakLeft, (ULONG)&pl,
                ARIA_PeakRight, (ULONG)&pr, ARIA_Underruns, (ULONG)&under,
                ARIA_Latency, (ULONG)&lat, TAG_DONE));
    ari_prefs_format_gain(gain, g);
    if (p == 0) {
        CopyMem("centre", pan, 7);
    } else {
        ULONG pc = ((ULONG)(p < 0 ? -p : p) * 100 + 2048) / 4096;
        char *s = pan;

        if (pc >= 100)
            *s++ = '1', pc -= 100;
        if (s > pan || pc >= 10)
            *s++ = (char)('0' + pc / 10);
        *s++ = (char)('0' + pc % 10);
        CopyMem(p < 0 ? "% left" : "% right", s, p < 0 ? 7 : 8);
    }
    /* One Printf per line, so another program's output on the same
     * console cannot land in the middle of it. */
    Printf((STRPTR)"  stream %lu \"%s\" (%s): %s, %s %lu Hz, gain %s%%%s, pan %s%s%ld, "
           "peak %lu%%/%lu%%, underruns %lu, latency %lu ms\n",
           id, (ULONG)name, (ULONG)owner, (ULONG)state_name(state), (ULONG)format_name(fmt),
           rate, (ULONG)g, (ULONG)(mute ? " muted" : ""), (ULONG)pan,
           (ULONG)", priority ", pri, peak_pc(pl), peak_pc(pr), under, (lat + 500) / 1000);
}

static void list_output(ULONG id)
{
    char name[ARI_NAME_LEN] = "", reason[64] = "", g[8];
    ULONG rate = 0, state = 0, gain = 0, mute = 0, pl = 0, pr = 0, q = 0, deg = 0;
    ULONG def = 0;

    AriGetAttrs(id, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                    ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_Rate, (ULONG)&rate, ARIA_State, (ULONG)&state,
                    ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute,
                    ARIA_PeakLeft, (ULONG)&pl, ARIA_PeakRight, (ULONG)&pr,
                    ARIA_Quantum, (ULONG)&q, ARIA_Degraded, (ULONG)&deg,
                ARIA_Default, (ULONG)&def, TAG_DONE);
    Printf((STRPTR)"output %lu %s%s: %s", id, (ULONG)name,
           (ULONG)(def ? " (default)" : ""), (ULONG)state_name(state));
    if (state == ARIS_FAILED || state == ARIS_REFUSED) {
        Printf((STRPTR)": %s\n", (ULONG)(reason[0] ? reason : "no reason given"));
        return;
    }
    ari_prefs_format_gain(gain, g);
    Printf((STRPTR)", %lu Hz, %lu ms quantum, gain %s%%%s, peak %lu%%/%lu%%", rate,
           rate ? (q * 1000 + rate / 2) / rate : 0, (ULONG)g,
           (ULONG)(mute ? " muted" : ""), peak_pc(pl), peak_pc(pr));
    if (deg)
        Printf((STRPTR)", degraded %lu", deg);
    PutStr((STRPTR)"\n");
}

/* Every output with its streams beneath it; streams on no listed output
 * (one gone since) last. */
static int list(void)
{
    static ULONG sid[MAX_OBJECTS], sout[MAX_OBJECTS];
    ULONG n = 0, id = 0, i;
    LONG err = 0;

    for (;;) {
        STACKPROBE("AriCtl", "AriNextObject", id = AriNextObject(ARIOT_STREAM, id, &err));
        if (!id)
            break;
        if (n == MAX_OBJECTS) {
            Printf((STRPTR)"AriCtl: only the first %ld streams are listed\n",
                   (LONG)MAX_OBJECTS);
            break;
        }
        sid[n] = id;
        sout[n] = 0;
        AriGetAttrs(id, ARIA_Output, (ULONG)&sout[n], TAG_DONE);
        n++;
    }
    id = 0;
    while (!err && (id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        list_output(id);
        for (i = 0; i < n; i++)
            if (sout[i] == id) {
                list_stream(sid[i]);
                sid[i] = 0;
            }
    }
    for (i = 0; !err && i < n; i++)
        if (sid[i])
            list_stream(sid[i]);
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

/* The output of that name, or 0 (with *err set if the server failed). */
static ULONG output_named(const char *want, LONG *err)
{
    char name[ARI_NAME_LEN];
    ULONG id = 0;

    while ((id = AriNextObject(ARIOT_OUTPUT, id, err))) {
        name[0] = 0;
        AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name, TAG_DONE);
        if (ari_prefs_same_name(name, want))
            return id;
    }
    return 0;
}

/* The objects NAME and ID pick: every stream of that name, else the
 * output of that name. 0 found is an error. With neither, nothing. */
static ULONG targets(LONG *args, ULONG *ids, ULONG max, int *outputs)
{
    const char *want = (const char *)args[ARG_NAME];
    char name[ARI_NAME_LEN];
    ULONG n = 0, id = 0;
    LONG err = 0;

    *outputs = 0;
    if (args[ARG_ID]) {
        ULONG type = 0;

        id = *(ULONG *)args[ARG_ID];
        AriGetAttrs(id, ARIA_Type, (ULONG)&type, ARIA_Error, (ULONG)&err, TAG_DONE);
        if (err) {
            Printf((STRPTR)"AriCtl: object %lu: %s\n", id, (ULONG)AriErrorText(err));
            return 0;
        }
        ids[0] = id;
        *outputs = type == ARIOT_OUTPUT;
        return 1;
    }
    if (!want)
        return 0;
    while ((id = AriNextObject(ARIOT_STREAM, id, &err))) {
        keep_stream_name(id, name);
        if (!ari_prefs_same_name(name, want))
            continue;
        if (n == max) {
            Printf((STRPTR)"AriCtl: only the first %lu streams named \"%s\" are used\n", max,
                   (ULONG)want);
            break;
        }
        ids[n++] = id;
    }
    if (!n && !err && (id = output_named(want, &err))) {
        ids[n++] = id;
        *outputs = 1;
    }
    if (err)
        fault(err);
    else if (!n)
        Printf((STRPTR)"AriCtl: no stream or output named \"%s\"\n", (ULONG)want);
    return n;
}

static ULONG default_output(void)
{
    ULONG id = 0, def = 0;
    LONG err = 0;

    while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        AriGetAttrs(id, ARIA_Default, (ULONG)&def, TAG_DONE);
        if (def)
            return id;
    }
    fault(err ? err : ARIERR_NOOUTPUT);
    return 0;
}

/* OUTPUT's value: an output's ID if it is a number (0 the default),
 * else its name. The output must be able to play. 0 if it cannot, with rc
 * set to RETURN_ERROR for a bad value, RETURN_FAIL if the server failed. */
static ULONG output_arg(const char *want, int *rc)
{
    ULONG id = 0, state = 0, type = 0;
    LONG num, used = StrToLong((STRPTR)want, &num), err = 0;

    *rc = RETURN_ERROR;
    if (used > 0 && !want[used] && num >= 0) {
        if (!num) {
            id = default_output();
            if (!id)
                *rc = RETURN_FAIL;
            return id;
        }
        id = (ULONG)num;
        AriGetAttrs(id, ARIA_Type, (ULONG)&type, ARIA_Error, (ULONG)&err, TAG_DONE);
        if (!err && type != ARIOT_OUTPUT)
            id = 0;
    } else {
        id = output_named(want, &err);
    }
    if (err == ARIERR_NOOBJECT) {
        err = 0;
        id = 0;
    }
    if (err) {
        fault(err);
        *rc = RETURN_FAIL;
        return 0;
    }
    if (!id) {
        Printf((STRPTR)"AriCtl: OUTPUT: no output \"%s\"\n", (ULONG)want);
        return 0;
    }
    AriGetAttrs(id, ARIA_State, (ULONG)&state, TAG_DONE);
    if (state == ARIS_FAILED || state == ARIS_REFUSED) {
        Printf((STRPTR)"AriCtl: OUTPUT: output %lu is %s\n", id, (ULONG)state_name(state));
        return 0;
    }
    return id;
}

static int yes_no(const char *s, ULONG *v)
{
    uint32_t b;

    if (!ari_prefs_parse_bool(s, &b))
        return 0;
    *v = b;
    return 1;
}

static int gain_arg(LONG arg, const char *what, ULONG *q12)
{
    if (!ari_prefs_parse_gain((const char *)arg, q12)) {
        Printf((STRPTR)"AriCtl: %s: \"%s\" is not a gain (80, 80%%, -6dB; at most 800%%)\n",
               (ULONG)what, (ULONG)arg);
        return 0;
    }
    return 1;
}

/* GAIN, MUTE, PAN, OUTPUT and MASTER on the objects picked. A stream is
 * moved first, so one that cannot move keeps its other settings too. */
static int set(LONG *args, const ULONG *ids, ULONG n, int outputs)
{
    struct TagItem tags[4];
    ULONG gain, mute, master, i, out = 0, move = 0;
    LONG err, pan;
    int t = 0, rc;

    if (args[ARG_GAIN]) {
        if (!gain_arg(args[ARG_GAIN], "GAIN", &gain))
            return RETURN_ERROR;
        tags[t].ti_Tag = ARIA_Gain;
        tags[t++].ti_Data = gain;
    }
    if (args[ARG_MUTE]) {
        if (!yes_no((const char *)args[ARG_MUTE], &mute)) {
            PutStr((STRPTR)"AriCtl: MUTE is YES or NO\n");
            return RETURN_ERROR;
        }
        tags[t].ti_Tag = ARIA_Mute;
        tags[t++].ti_Data = mute;
    }
    if (args[ARG_PAN]) {
        pan = *(LONG *)args[ARG_PAN];
        if (pan < -100 || pan > 100) {
            PutStr((STRPTR)"AriCtl: PAN is -100 (left) to 100 (right)\n");
            return RETURN_ERROR;
        }
        if (outputs) {
            PutStr((STRPTR)"AriCtl: PAN is for streams\n");
            return RETURN_ERROR;
        }
        tags[t].ti_Tag = ARIA_Pan;
        tags[t++].ti_Data = (ULONG)(pan * 4096 / 100);
    }
    tags[t].ti_Tag = TAG_DONE;
    if ((t || args[ARG_OUTPUT]) && !n) {
        PutStr((STRPTR)"AriCtl: GAIN, MUTE, PAN and OUTPUT need a NAME or ID\n");
        return RETURN_ERROR;
    }
    if (args[ARG_MASTER] && !gain_arg(args[ARG_MASTER], "MASTER", &master))
        return RETURN_ERROR;
    if (args[ARG_OUTPUT]) {
        if (outputs) {
            PutStr((STRPTR)"AriCtl: OUTPUT is for streams\n");
            return RETURN_ERROR;
        }
        if (args[ARG_MASTER]) {
            PutStr((STRPTR)"AriCtl: MASTER and OUTPUT do not go together\n");
            return RETURN_ERROR;
        }
        if (!(move = output_arg((const char *)args[ARG_OUTPUT], &rc)))
            return rc;
    }
    for (i = 0; (t || move) && i < n; i++) {
        err = move ? AriSetAttrs(ids[i], ARIA_Output, move, TAG_DONE) : ARIERR_OK;
        if (!err && t)
            STACKPROBE("AriCtl", "AriSetAttrsA", err = AriSetAttrsA(ids[i], tags));
        if (err == ARIERR_NOOBJECT && n > 1)
            continue;           /* closed since it was picked */
        if (err) {
            fault(err);
            return RETURN_FAIL;
        }
    }
    if (args[ARG_MASTER]) {
        /* The output picked, a picked stream's, or the default. */
        out = n && outputs ? ids[0] : 0;
        if (n && !outputs)
            AriGetAttrs(ids[0], ARIA_Output, (ULONG)&out, TAG_DONE);
        if (!out && !(out = default_output()))
            return RETURN_FAIL;
        err = AriSetAttrs(out, ARIA_Gain, master, TAG_DONE);
        if (err) {
            fault(err);
            return RETURN_FAIL;
        }
    }
    return RETURN_OK;
}

/* SAVE and USE: the picked streams' gain and mute (every stream's if none
 * was picked) into the Streams prefs the server applies when a stream of
 * that name opens; SAVE into ENVARC: as well as ENV:. */
static int keep(LONG *args, const ULONG *ids, ULONG n, int outputs)
{
    ULONG all[MAX_OBJECTS], id = 0;
    LONG err = 0;
    char msg[KEEP_MSG_LEN];

    if (outputs) {
        PutStr((STRPTR)"AriCtl: SAVE and USE keep stream settings; outputs are set in "
               "ENV:ARI/Settings\n");
        return RETURN_ERROR;
    }
    if (!n && !args[ARG_NAME] && !args[ARG_ID]) {
        while ((id = AriNextObject(ARIOT_STREAM, id, &err))) {
            if (n == MAX_OBJECTS) {
                Printf((STRPTR)"AriCtl: only the first %ld streams are kept\n",
                       (LONG)MAX_OBJECTS);
                break;
            }
            all[n++] = id;
        }
        if (err) {
            fault(err);
            return RETURN_FAIL;
        }
        ids = all;
    }
    if (!keep_streams(ids, n, args[ARG_SAVE] != 0, msg)) {
        Printf((STRPTR)"AriCtl: %s\n", (ULONG)msg);
        return RETURN_ERROR;
    }
    return RETURN_OK;
}

static int start(void)
{
    LONG err;

    STACKPROBE("AriCtl", "AriStartServer", err = AriStartServer());
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

static int watch(void)
{
    struct MsgPort *port = CreateMsgPort();
    APTR handle;
    LONG err = 0;
    int rc = RETURN_OK;

    if (!port) {
        PutStr((STRPTR)"AriCtl: out of memory\n");
        return RETURN_FAIL;
    }
    STACKPROBE("AriCtl", "AriAddNotify",
               handle = AriAddNotify(ARIN_Port, (ULONG)port, ARIN_Error, (ULONG)&err, TAG_DONE));
    if (!handle) {
        fault(err);
        DeleteMsgPort(port);
        return RETURN_FAIL;
    }
    PutStr((STRPTR)"AriCtl: watching; Ctrl-C to stop\n");
    Flush(Output());
    for (;;) {
        struct AriNotifyMessage *m;
        ULONG sigs = Wait((1UL << port->mp_SigBit) | SIGBREAKF_CTRL_C);
        int quit = 0;

        while ((m = (struct AriNotifyMessage *)GetMsg(port))) {
            Printf((STRPTR)"%s%s%s%s%s %s %lu (%lu event%s)\n",
                   (ULONG)(m->anm_Events & ARINF_ADDED ? " added" : ""),
                   (ULONG)(m->anm_Events & ARINF_REMOVED ? " removed" : ""),
                   (ULONG)(m->anm_Events & ARINF_CHANGED ? " changed" : ""),
                   (ULONG)(m->anm_Events & ARINF_STATE ? " state" : ""),
                   (ULONG)(m->anm_Events & ARINF_QUIT ? " quit" : ""),
                   (ULONG)(m->anm_Type == ARIOT_OUTPUT ? "output"
                           : m->anm_Type == ARIOT_STREAM ? "stream" : "objects"),
                   m->anm_ID, m->anm_Count, (ULONG)(m->anm_Count == 1 ? "" : "s"));
            Flush(Output());
            quit |= (m->anm_Events & ARINF_QUIT) != 0;
            ReplyMsg(&m->anm_Message);
        }
        if (quit)
            break;
        if (sigs & SIGBREAKF_CTRL_C) {
            rc = RETURN_WARN;
            break;
        }
    }
    STACKPROBE("AriCtl", "AriRemNotify", AriRemNotify(handle));
    /* Removal takes back a message not yet received; any that arrived
     * before it are replied here. */
    {
        struct Message *m;

        while ((m = GetMsg(port)))
            ReplyMsg(m);
    }
    DeleteMsgPort(port);
    return rc;
}

/* RELEASE and RESUME: ARIA_Release on the picked or the default output. */
static int release(const ULONG *ids, ULONG n, int outputs, BOOL on)
{
    ULONG id = n ? ids[0] : 0;
    LONG err;

    if (n && !outputs) {
        PutStr((STRPTR)"AriCtl: RELEASE and RESUME are for outputs\n");
        return RETURN_ERROR;
    }
    if (!id && !(id = default_output()))
        return RETURN_FAIL;
    err = AriSetAttrs(id, ARIA_Release, on, TAG_DONE);
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

/* QUIT is not in the public API: AriCtl uses the private protocol. */
static int quit(BOOL force)
{
    struct AriCommand cmd;
    LONG err;

    ari_init_command(&cmd);
    cmd.ac_Arg[0] = force;
    err = ari_send_command(&cmd, ARICMD_QUIT);
    if (err == ARIERR_BUSY) {
        PutStr((STRPTR)"AriCtl: streams are open (QUIT FORCE quits anyway)\n");
        return RETURN_WARN;
    }
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

/* ---- REPORT ------------------------------------------------------------ */

/* Everything a bug report needs, as one block to paste: the machine, the
 * settings in force, every output and stream with its counters, and what
 * is installed. The wording is core/src/report.c's, tested on the host;
 * this gathers the facts. */

_Static_assert(ARI_ATTN_68020 == AFF_68020 && ARI_ATTN_68060 == AFF_68060 &&
               ARI_ATTN_68882 == AFF_68882 && ARI_ATTN_FPU40 == AFF_FPU40, "AttnFlags");

static char filebuf[8192];

static void report_line(void *ctx, const char *text)
{
    (void)ctx;
    Printf((STRPTR)"%s\n", (ULONG)text);
}

static const struct ari_report_sink sink = { report_line, NULL };

/* The file's first bytes into filebuf; -1 if it cannot be opened.
 * *truncated: there was more. */
static LONG read_file(const char *path, int *truncated)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n;

    *truncated = 0;
    if (!fh)
        return -1;
    n = Read(fh, filebuf, sizeof(filebuf));
    if (n == (LONG)sizeof(filebuf)) {
        char more;

        *truncated = Read(fh, &more, 1) == 1;
    }
    Close(fh);
    return n < 0 ? 0 : n;
}

/* The file's $VER string: 1 and the text, 0 if it has none, -1 if it is
 * missing. Read in pieces; a tag a piece cuts short is carried over in
 * front of the next, so it is only taken whole. */
static int ver_of(const char *path, char *out, ULONG outsize)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n, carry = 0;
    int found = 0;

    out[0] = 0;                         /* an empty file reads nothing */
    if (!fh)
        return -1;
    while (!found && (n = Read(fh, filebuf + carry, (LONG)sizeof(filebuf) - carry)) > 0) {
        LONG total = carry + n;
        uint32_t at;

        found = ari_report_find_ver(filebuf, (uint32_t)total, out, outsize, &at) != 0;
        carry = total - (LONG)at;
        if (carry > 512)                /* a "$VER" with no end in 512 bytes is not one */
            carry = 0;
        memmove(filebuf, filebuf + total - carry, (size_t)carry);
    }
    Close(fh);
    return found;
}

static void report_installed(const char *path)
{
    char ver[80];
    int r = ver_of(path, ver, sizeof(ver));

    ari_report_installed(&sink, path, r < 0 ? NULL : ver);
}

static void report_file(const char *path)
{
    int truncated;
    LONG n = read_file(path, &truncated);

    ari_report_file(&sink, path, n < 0 ? NULL : filebuf, n < 0 ? 0 : (uint32_t)n, truncated);
}

static void report_stream(ULONG id)
{
    char name[ARI_NAME_LEN] = "", owner[ARI_NAME_LEN] = "";
    struct ari_report_stream s;

    memset(&s, 0, sizeof(s));
    s.id = id;
    s.name = name;
    s.owner = owner;
    AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, ARIA_Format, (ULONG)&s.format,
                ARIA_Rate, (ULONG)&s.rate, ARIA_State, (ULONG)&s.state,
                ARIA_Gain, (ULONG)&s.gain, ARIA_Pan, (ULONG)&s.pan, ARIA_Mute, (ULONG)&s.mute,
                ARIA_Priority, (ULONG)&s.priority, ARIA_Underruns, (ULONG)&s.underruns,
                ARIA_Latency, (ULONG)&s.latency_us, ARIA_BufferMs, (ULONG)&s.buffer_ms,
                TAG_DONE);
    ari_report_stream(&sink, &s);
}

static void report_output(ULONG id)
{
    char name[ARI_NAME_LEN] = "", reason[64] = "";
    struct ari_report_output o;

    memset(&o, 0, sizeof(o));
    o.id = id;
    o.name = name;
    o.reason = reason;
    AriGetAttrs(id, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                    ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_Rate, (ULONG)&o.rate, ARIA_State, (ULONG)&o.state,
                    ARIA_Gain, (ULONG)&o.gain, ARIA_Mute, (ULONG)&o.mute,
                    ARIA_Quantum, (ULONG)&o.quantum, ARIA_Degraded, (ULONG)&o.degraded,
                    ARIA_Default, (ULONG)&o.is_default, ARIA_Latency, (ULONG)&o.latency_us,
                    TAG_DONE);
    /* The counters the server may not have (an output with no hardware
     * count, or an older server): "n/a" when it does not fill them. */
    o.underruns = o.missed = o.passes = o.mix_ms = ARI_REPORT_NA;
    AriGetAttrs(id, ARIA_Underruns, (ULONG)&o.underruns, ARIA_Missed, (ULONG)&o.missed,
                ARIA_Passes, (ULONG)&o.passes, ARIA_MixMs, (ULONG)&o.mix_ms, TAG_DONE);
    ari_report_output(&sink, &o);
}

static int report(void)
{
    static ULONG sid[MAX_OBJECTS], sout[MAX_OBJECTS];
    static struct { struct AnchorPath ap; char path[256]; } anchor;
    struct ari_report_system sys;
    struct Library *gfx = OpenLibrary((STRPTR)"graphics.library", 0);
    struct ari_logshare *share;
    char debug[256], path[ARI_LOGFILE_PATH_MAX], logpath[ARI_LOGFILE_PATH_MAX];
    ULONG n = 0, id = 0, i, uptime = 0, stack_size = ARI_REPORT_NA, stack_used = ARI_REPORT_NA;
    LONG err = 0;
    int rc = RETURN_OK;

    memset(&sys, 0, sizeof(sys));
    sys.version = ARI_VERSION_STRING;
    sys.build = ARI_BUILD_DATE;
    sys.exec_ver = SysBase->LibNode.lib_Version;
    sys.exec_rev = SysBase->LibNode.lib_Revision;
    if (gfx) {
        sys.gfx_ver = gfx->lib_Version;
        sys.gfx_rev = gfx->lib_Revision;
        CloseLibrary(gfx);
    }
    sys.attn = SysBase->AttnFlags;
    sys.chip_free = AvailMem(MEMF_CHIP);
    sys.chip_total = AvailMem(MEMF_CHIP | MEMF_TOTAL);
    sys.fast_free = AvailMem(MEMF_FAST);
    sys.fast_total = AvailMem(MEMF_FAST | MEMF_TOTAL);
    if (GetVar((STRPTR)"ARIDEBUG", (STRPTR)debug, sizeof(debug), GVF_GLOBAL_ONLY) >= 0) {
        int r = ari_logfile_resolve(debug, path, sizeof(path));

        sys.debug = debug;
        sys.debug_note = r < 0 ? "too long: ignored" : r ? NULL : "off";
    }
    /* The log's state is the server's: what it publishes while logging. */
    Forbid();
    share = ari_logshare_find();
    if (share) {
        strcpy(logpath, share->path);
        sys.log = logpath;
    }
    Permit();
    PutStr((STRPTR)"=== ARI report ===\n");
    ari_report_system(&sink, &sys);

    /* The server, its outputs and streams. */
    id = AriNextObject(ARIOT_OUTPUT, 0, &err);
    if (err) {
        ari_report_no_server(&sink, (const char *)AriErrorText(err));
        rc = RETURN_WARN;
    } else if (!id) {
        ari_report_emit(&sink, "server: running, no outputs");
    } else {
        AriGetAttrs(id, ARIA_Uptime, (ULONG)&uptime, ARIA_StackSize, (ULONG)&stack_size,
                    ARIA_StackUsed, (ULONG)&stack_used, TAG_DONE);
        ari_report_server(&sink, uptime, stack_size, stack_used);
    }
    report_file("ENV:ARI/Settings");
    report_file("ENV:ARI/Streams");
    report_file("ENV:ARI/Units");
    if (!err) {
        ULONG more = 0;

        id = 0;
        while ((id = AriNextObject(ARIOT_STREAM, id, &err)) != 0) {
            if (n == MAX_OBJECTS) {
                more++;
                continue;
            }
            sid[n] = id;
            sout[n] = 0;
            AriGetAttrs(id, ARIA_Output, (ULONG)&sout[n], TAG_DONE);
            n++;
        }
        id = 0;
        while (!err && (id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
            report_output(id);
            for (i = 0; i < n; i++)
                if (sout[i] == id) {
                    report_stream(sid[i]);
                    sid[i] = 0;
                }
        }
        for (i = 0; !err && i < n; i++)
            if (sid[i])
                report_stream(sid[i]);
        if (more)
            ari_report_emit(&sink, "  (%lu more streams not listed)", more);
        if (err)
            fault(err);
    }

    /* What is installed. */
    PutStr((STRPTR)"installed:\n");
    report_installed("C:ARI");
    report_installed("LIBS:ari.library");
    report_installed("DEVS:ahi.device");
    report_installed("DEVS:ahi.device.stock");
    report_installed("DEVS:AHI/ari.audio");
    PutStr((STRPTR)"DEVS:AHI drivers:\n");
    memset(&anchor, 0, sizeof(anchor));
    anchor.ap.ap_Strlen = sizeof(anchor.path);
    if (MatchFirst((STRPTR)"DEVS:AHI/#?.audio", &anchor.ap) == 0) {
        do {
            if (!ari_prefs_same_name((const char *)anchor.ap.ap_Info.fib_FileName, "ari.audio"))
                report_installed((const char *)anchor.ap.ap_Buf);    /* listed above */
        } while (MatchNext(&anchor.ap) == 0);
    } else {
        PutStr((STRPTR)"  (none)\n");
    }
    MatchEnd(&anchor.ap);
    PutStr((STRPTR)"=== end of report ===\n");
    return rc;
}

static int run(LONG *args)
{
    static ULONG ids[MAX_OBJECTS];
    ULONG n = 0, i;
    int outputs = 0, rc = RETURN_OK, did = 0;

    int alone = (args[ARG_START] != 0) + (args[ARG_QUIT] != 0) + (args[ARG_WATCH] != 0) +
                (args[ARG_RELEASE] != 0) + (args[ARG_RESUME] != 0) + (args[ARG_REPORT] != 0);
    int sets = args[ARG_GAIN] || args[ARG_MUTE] || args[ARG_PAN] || args[ARG_MASTER] ||
               args[ARG_OUTPUT] || args[ARG_SAVE] || args[ARG_USE];

    if (alone > 1 || (alone && sets) || (args[ARG_REPORT] && (args[ARG_NAME] || args[ARG_ID]))) {
        PutStr((STRPTR)"AriCtl: START, QUIT, WATCH, RELEASE, RESUME and REPORT go alone\n");
        return RETURN_ERROR;
    }
    if (args[ARG_START])
        return start();
    if (args[ARG_REPORT])
        return report();
    if (args[ARG_QUIT])
        return quit(args[ARG_FORCE] != 0);
    if (args[ARG_WATCH])
        return watch();
    if (args[ARG_NAME] || args[ARG_ID]) {
        n = targets(args, ids, MAX_OBJECTS, &outputs);
        if (!n)
            return RETURN_ERROR;
    }
    if (args[ARG_RELEASE] || args[ARG_RESUME])
        return release(ids, n, outputs, args[ARG_RELEASE] != 0);
    if (args[ARG_GAIN] || args[ARG_MUTE] || args[ARG_PAN] || args[ARG_MASTER] ||
        args[ARG_OUTPUT]) {
        rc = set(args, ids, n, outputs);
        did = 1;
    }
    if (rc == RETURN_OK && (args[ARG_SAVE] || args[ARG_USE])) {
        rc = keep(args, ids, n, outputs);
        did = 1;
    }
    if (args[ARG_SET] && !did) {
        PutStr((STRPTR)"AriCtl: SET needs GAIN, MUTE, PAN, OUTPUT or MASTER\n");
        return RETURN_ERROR;
    }
    if (rc != RETURN_OK || (did && !args[ARG_LIST]))
        return rc;
    if (!n || args[ARG_LIST])
        return list();
    for (i = 0; i < n; i++)
        (outputs ? list_output : list_stream)(ids[i]);
    return RETURN_OK;
}

#ifdef ARI_STACKPROBE
/* The command's form, for the probe's line. */
static const char *probe_what(const LONG *args)
{
    return args[ARG_REPORT] ? "REPORT" : args[ARG_WATCH] ? "WATCH" : args[ARG_START] ? "START"
         : args[ARG_QUIT] ? "QUIT" : args[ARG_SAVE] ? "SAVE" : args[ARG_USE] ? "USE"
         : args[ARG_RELEASE] || args[ARG_RESUME] ? "RELEASE"
         : args[ARG_GAIN] || args[ARG_MUTE] || args[ARG_PAN] || args[ARG_MASTER] ||
           args[ARG_OUTPUT] ? "SET" : "LIST";
}
#endif

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    int rc = RETURN_FAIL;

    stackprobe_paint();
    rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"AriCtl");
        return RETURN_FAIL;
    }
    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        Printf((STRPTR)"AriCtl: cannot open ari.library %ld\n", (LONG)ARI_VERSION);
    } else {
        rc = run(args);
        CloseLibrary(AriBase);
    }
    FreeArgs(rda);
#ifdef ARI_STACKPROBE
    stackprobe_report("AriCtl", probe_what(args));
#endif
    return rc;
}
