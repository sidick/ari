/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriCtl NAME,ID/K/N,GAIN/K,MASTER/K,MUTE/K,PAN/K/N,SET/S,LIST/S,SAVE/S,USE/S,
 *        START/S,WATCH/S,RELEASE/S,RESUME/S,QUIT/S,FORCE/S
 *
 *   AriCtl [LIST]                outputs, each with its streams
 *   AriCtl AmigaAMP GAIN=-6dB    set the streams of that name (or that output)
 *   AriCtl ID=4 GAIN=80 MUTE=NO PAN=-50
 *   AriCtl MASTER=50             the default output's gain (or the named one's)
 *   AriCtl AmigaAMP SAVE         keep its gain and mute for the next time it
 *                                plays: ENVARC:ARI/Streams and ENV:ARI/Streams
 *   AriCtl USE                   the same for every stream, ENV: only
 *   AriCtl START                 start the server (C:ARI) if it is not running
 *   AriCtl WATCH                 print notifications until Ctrl-C
 *   AriCtl RELEASE [paula]       free an output's hardware (default output)
 *   AriCtl RESUME [paula]        take it back when wanted
 *   AriCtl QUIT [FORCE]          stop the server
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
#include <exec/memory.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <string.h>

#include <ari/core/prefs.h>
#include <ari/core/version.h>
#include <ari/private/protocol.h>

static const char version[] __attribute__((used)) =
    "$VER: AriCtl " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

#define TEMPLATE "NAME,ID/K/N,GAIN/K,MASTER/K,MUTE/K,PAN/K/N,SET/S,LIST/S,SAVE/S,USE/S," \
                 "START/S,WATCH/S,RELEASE/S,RESUME/S,QUIT/S,FORCE/S"
enum { ARG_NAME, ARG_ID, ARG_GAIN, ARG_MASTER, ARG_MUTE, ARG_PAN, ARG_SET, ARG_LIST,
       ARG_SAVE, ARG_USE, ARG_START, ARG_WATCH, ARG_RELEASE, ARG_RESUME, ARG_QUIT,
       ARG_FORCE, ARG_COUNT };

#define STREAMS_ENV    "ENV:ARI/Streams"
#define STREAMS_ENVARC "ENVARC:ARI/Streams"
#define STREAMS_MAX    4096
#define MAX_OBJECTS    128

struct Library *AriBase;

static struct ari_prefs prefs;
static char text[STREAMS_MAX];

static void fault(LONG err)
{
    Printf((STRPTR)"AriCtl: %s\n", (ULONG)AriErrorText(err));
}

static const char *state_name(ULONG state)
{
    switch (state) {
    case ARIS_WAITING:  return "waiting";
    case ARIS_PLAYING:  return "playing";
    case ARIS_UNDERRUN: return "underrun";
    case ARIS_DRAINED:  return "drained";
    case ARIS_DROPPED:  return "dropped";
    case ARIS_SILENCED: return "silenced";
    case ARIS_ACTIVE:   return "active";
    case ARIS_FAILED:   return "failed";
    case ARIS_REFUSED:  return "refused";
    case ARIS_STANDBY:  return "standby";
    case ARIS_RELEASED: return "released";
    case ARIS_TAKEN:    return "taken";
    default:            return "?";
    }
}

static const char *format_name(ULONG fmt)
{
    switch (fmt) {
    case ARIFMT_S8_MONO:    return "8-bit mono";
    case ARIFMT_S8_STEREO:  return "8-bit stereo";
    case ARIFMT_S16_MONO:   return "16-bit mono";
    case ARIFMT_S16_STEREO: return "16-bit stereo";
    default:                return "?";
    }
}

/* A peak, 0..32767, as a whole percentage of full scale. */
static ULONG peak_pc(ULONG p)
{
    ULONG pc = (p * 100 + 16383) / 32767;

    return p && !pc ? 1 : pc;
}

/* A stream's name for matching and saving: its own, else its owner's. */
static void stream_name(ULONG id, char name[ARI_NAME_LEN])
{
    char owner[ARI_NAME_LEN] = "";

    name[0] = 0;
    AriGetAttrs(id, ARIA_BufferLen, ARI_NAME_LEN, ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, TAG_DONE);
    if (!name[0])
        CopyMem(owner, name, ARI_NAME_LEN);
}

static void list_stream(ULONG id)
{
    char name[ARI_NAME_LEN] = "", owner[ARI_NAME_LEN] = "", g[8], pan[16];
    ULONG fmt = 0, rate = 0, state = 0, gain = 0, mute = 0, pl = 0, pr = 0;
    ULONG under = 0, lat = 0;
    LONG p = 0, pri = 0;

    AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, ARIA_Format, (ULONG)&fmt,
                ARIA_Rate, (ULONG)&rate, ARIA_State, (ULONG)&state,
                ARIA_Gain, (ULONG)&gain, ARIA_Pan, (ULONG)&p, ARIA_Mute, (ULONG)&mute,
                ARIA_Priority, (ULONG)&pri, ARIA_PeakLeft, (ULONG)&pl,
                ARIA_PeakRight, (ULONG)&pr, ARIA_Underruns, (ULONG)&under,
                ARIA_Latency, (ULONG)&lat, TAG_DONE);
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

    while ((id = AriNextObject(ARIOT_STREAM, id, &err))) {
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
        stream_name(id, name);
        if (!ari_prefs_same_name(name, want))
            continue;
        if (n == max) {
            Printf((STRPTR)"AriCtl: only the first %lu streams named \"%s\" are used\n", max,
                   (ULONG)want);
            break;
        }
        ids[n++] = id;
    }
    if (!n && !err) {
        while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
            name[0] = 0;
            AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name, TAG_DONE);
            if (ari_prefs_same_name(name, want)) {
                ids[n++] = id;
                *outputs = 1;
                break;
            }
        }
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

static int yes_no(const char *s, ULONG *v)
{
    if (ari_prefs_same_name(s, "YES") || ari_prefs_same_name(s, "ON") || !strcmp(s, "1"))
        *v = 1;
    else if (ari_prefs_same_name(s, "NO") || ari_prefs_same_name(s, "OFF") || !strcmp(s, "0"))
        *v = 0;
    else
        return 0;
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

/* GAIN, MUTE, PAN and MASTER on the objects picked. */
static int set(LONG *args, const ULONG *ids, ULONG n, int outputs)
{
    struct TagItem tags[4];
    ULONG gain, mute, master, i, out;
    LONG err, pan;
    int t = 0;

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
    if (t && !n) {
        PutStr((STRPTR)"AriCtl: GAIN, MUTE and PAN need a NAME or ID\n");
        return RETURN_ERROR;
    }
    if (args[ARG_MASTER] && !gain_arg(args[ARG_MASTER], "MASTER", &master))
        return RETURN_ERROR;
    for (i = 0; t && i < n; i++) {
        err = AriSetAttrsA(ids[i], tags);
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

static LONG read_file(const char *path, char *buf, LONG size)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n = 0;

    if (fh) {
        n = Read(fh, buf, size);
        Close(fh);
    }
    return n < 0 ? 0 : n;
}

/* Writes path through path.new, so a failed write leaves the old file. */
static int write_file(const char *dir, const char *path, const char *buf, LONG len)
{
    BPTR lock = Lock((STRPTR)dir, SHARED_LOCK), fh;
    char tmp[32];
    LONG n = -1, err = 0, i;

    if (!lock)
        lock = CreateDir((STRPTR)dir);
    if (lock)
        UnLock(lock);
    for (i = 0; path[i]; i++)
        tmp[i] = path[i];
    CopyMem(".new", tmp + i, 5);
    fh = Open((STRPTR)tmp, MODE_NEWFILE);
    if (fh) {
        n = Write(fh, (APTR)buf, len);
        if (n != len)
            err = IoErr();
        Close(fh);
    } else {
        err = IoErr();
    }
    if (n == len) {
        DeleteFile((STRPTR)path);
        if (Rename((STRPTR)tmp, (STRPTR)path))
            return 1;
        err = IoErr();
    }
    DeleteFile((STRPTR)tmp);
    PrintFault(err ? err : ERROR_DISK_FULL, (STRPTR)path);
    return 0;
}

/* The picked streams' gain and mute into one Streams file, keeping its
 * other entries. 0 on failure, said. */
static int keep_in(const char *dir, const char *path, const ULONG *ids, ULONG n)
{
    ULONG i, len, kept = 0;
    char line[64];

    ari_prefs_init(&prefs);
    len = (ULONG)read_file(path, text, STREAMS_MAX);
    if (len == STREAMS_MAX) {
        Printf((STRPTR)"AriCtl: %s is longer than %ld bytes; it is left alone\n", (ULONG)path,
               (LONG)STREAMS_MAX - 1);
        return 0;
    }
    i = ari_prefs_parse_streams(&prefs, text, len, line);
    if (i) {
        Printf((STRPTR)"AriCtl: %s line %lu: %s; the file is left alone\n", (ULONG)path, i,
               (ULONG)line);
        return 0;
    }
    for (i = 0; i < n; i++) {
        char name[ARI_NAME_LEN];
        ULONG gain = ARI_GAIN_UNITY, mute = 0;

        stream_name(ids[i], name);
        if (!name[0])
            continue;
        AriGetAttrs(ids[i], ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute, TAG_DONE);
        if (!ari_prefs_set_stream(&prefs, name, 1, gain, 1, (int)mute)) {
            Printf((STRPTR)"AriCtl: %s: at most %ld streams are kept\n", (ULONG)path,
                   (LONG)ARI_PREFS_STREAMS);
            return 0;
        }
        kept++;
    }
    if (!kept) {
        PutStr((STRPTR)"AriCtl: no named streams to keep\n");
        return 0;
    }
    len = ari_prefs_write_streams(&prefs, text, STREAMS_MAX);
    if (len >= STREAMS_MAX) {
        Printf((STRPTR)"AriCtl: %s would be too long\n", (ULONG)path);
        return 0;
    }
    return write_file(dir, path, text, (LONG)len);
}

/* SAVE and USE: the picked streams' gain and mute (every stream's if none
 * was picked) into the Streams prefs the server applies when a stream of
 * that name opens; SAVE into ENVARC: as well as ENV:. */
static int keep(LONG *args, const ULONG *ids, ULONG n, int outputs)
{
    ULONG all[MAX_OBJECTS], id = 0;
    LONG err = 0;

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
    if (args[ARG_SAVE] && !keep_in("ENVARC:ARI", STREAMS_ENVARC, ids, n))
        return RETURN_ERROR;
    if (!keep_in("ENV:ARI", STREAMS_ENV, ids, n))
        return RETURN_ERROR;
    return RETURN_OK;
}

static int start(void)
{
    LONG err = AriStartServer();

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
    handle = AriAddNotify(ARIN_Port, (ULONG)port, ARIN_Error, (ULONG)&err, TAG_DONE);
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
    AriRemNotify(handle);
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

static int run(LONG *args)
{
    static ULONG ids[MAX_OBJECTS];
    ULONG n = 0, i;
    int outputs = 0, rc = RETURN_OK, did = 0;

    int alone = (args[ARG_START] != 0) + (args[ARG_QUIT] != 0) + (args[ARG_WATCH] != 0) +
                (args[ARG_RELEASE] != 0) + (args[ARG_RESUME] != 0);
    int sets = args[ARG_GAIN] || args[ARG_MUTE] || args[ARG_PAN] || args[ARG_MASTER] ||
               args[ARG_SAVE] || args[ARG_USE];

    if (alone > 1 || (alone && sets)) {
        PutStr((STRPTR)"AriCtl: START, QUIT, WATCH, RELEASE and RESUME go alone\n");
        return RETURN_ERROR;
    }
    if (args[ARG_START])
        return start();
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
    if (args[ARG_GAIN] || args[ARG_MUTE] || args[ARG_PAN] || args[ARG_MASTER]) {
        rc = set(args, ids, n, outputs);
        did = 1;
    }
    if (rc == RETURN_OK && (args[ARG_SAVE] || args[ARG_USE])) {
        rc = keep(args, ids, n, outputs);
        did = 1;
    }
    if (args[ARG_SET] && !did) {
        PutStr((STRPTR)"AriCtl: SET needs GAIN, MUTE, PAN or MASTER\n");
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

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    int rc = RETURN_FAIL;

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
    return rc;
}
