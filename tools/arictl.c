/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriCtl LIST/S,SET/S,ID/N,GAIN/N,MUTE/N,PAN/N,WATCH/S,QUIT/S,FORCE/S
 *
 *   AriCtl LIST                  outputs and streams with their state
 *   AriCtl SET ID=n GAIN=g       g in Q12 (4096 = unity); also MUTE=0|1, PAN=-4096..4096
 *   AriCtl WATCH                 print notifications until Ctrl-C
 *   AriCtl QUIT [FORCE]          stop the server
 *   AriCtl RELEASE [ID=n]        free an output's hardware (default: the default output)
 *   AriCtl RESUME [ID=n]         take it back when wanted
 *
 * The Phase 1 control client: the full Shell command is Phase 5.
 */

#include <dos/dos.h>
#include <exec/memory.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <ari/core/version.h>
#include <ari/private/protocol.h>

static const char version[] __attribute__((used)) =
    "$VER: AriCtl " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

#define TEMPLATE "LIST/S,SET/S,ID/N,GAIN/N,MUTE/N,PAN/N,WATCH/S,QUIT/S,FORCE/S,RELEASE/S,RESUME/S"
enum { ARG_LIST, ARG_SET, ARG_ID, ARG_GAIN, ARG_MUTE, ARG_PAN, ARG_WATCH, ARG_QUIT,
       ARG_FORCE, ARG_RELEASE, ARG_RESUME, ARG_COUNT };

struct Library *AriBase;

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

static int list(void)
{
    ULONG id = 0;
    LONG err = 0;

    while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        char name[32] = "", reason[64] = "";
        ULONG rate = 0, state = 0, gain = 0, mute = 0, pl = 0, pr = 0, q = 0, deg = 0;
        ULONG def = 0;

        AriGetAttrs(id, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                    ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_Rate, (ULONG)&rate, ARIA_State, (ULONG)&state,
                    ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute,
                    ARIA_PeakLeft, (ULONG)&pl, ARIA_PeakRight, (ULONG)&pr,
                    ARIA_Quantum, (ULONG)&q, ARIA_Degraded, (ULONG)&deg,
                    ARIA_Default, (ULONG)&def, TAG_DONE);
        Printf((STRPTR)"output %lu %s%s: %s, %lu Hz, quantum %lu, gain %lu%s, "
               "peak %lu/%lu, degraded %lu%s%s\n", id, (ULONG)name,
               (ULONG)(def ? " (default)" : ""), (ULONG)state_name(state), rate, q, gain,
               (ULONG)(mute ? " muted" : ""), pl, pr, deg,
               (ULONG)(reason[0] ? ": " : ""), (ULONG)reason);
    }
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    while ((id = AriNextObject(ARIOT_STREAM, id, &err))) {
        char name[32] = "", owner[32] = "";
        ULONG fmt = 0, rate = 0, state = 0, gain = 0, mute = 0, pl = 0, pr = 0;
        ULONG out = 0, pos = 0, under = 0, lat = 0;
        LONG pan = 0, pri = 0;

        AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_Owner, (ULONG)owner, ARIA_Format, (ULONG)&fmt,
                    ARIA_Rate, (ULONG)&rate, ARIA_State, (ULONG)&state,
                    ARIA_Output, (ULONG)&out, ARIA_Gain, (ULONG)&gain,
                    ARIA_Pan, (ULONG)&pan, ARIA_Mute, (ULONG)&mute,
                    ARIA_Priority, (ULONG)&pri, ARIA_PeakLeft, (ULONG)&pl,
                    ARIA_PeakRight, (ULONG)&pr, ARIA_Position, (ULONG)&pos,
                    ARIA_Underruns, (ULONG)&under, ARIA_Latency, (ULONG)&lat, TAG_DONE);
        Printf((STRPTR)"stream %lu \"%s\" (%s) on output %lu: %s, format %lu, %lu Hz, "
               "gain %lu pan %ld pri %ld%s, peak %lu/%lu, at %lu, underruns %lu, "
               "latency %lu us\n", id, (ULONG)name, (ULONG)owner, out,
               (ULONG)state_name(state), fmt, rate, gain, pan, pri,
               (ULONG)(mute ? " muted" : ""), pl, pr, pos, under, lat);
    }
    if (err) {
        fault(err);
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

static int set(LONG *args)
{
    struct TagItem tags[4];
    int n = 0;
    LONG err;

    if (!args[ARG_ID]) {
        PutStr((STRPTR)"AriCtl: SET needs ID\n");
        return RETURN_ERROR;
    }
    if (args[ARG_GAIN]) {
        tags[n].ti_Tag = ARIA_Gain;
        tags[n++].ti_Data = *(ULONG *)args[ARG_GAIN];
    }
    if (args[ARG_MUTE]) {
        tags[n].ti_Tag = ARIA_Mute;
        tags[n++].ti_Data = *(ULONG *)args[ARG_MUTE];
    }
    if (args[ARG_PAN]) {
        tags[n].ti_Tag = ARIA_Pan;
        tags[n++].ti_Data = *(ULONG *)args[ARG_PAN];
    }
    if (!n) {
        PutStr((STRPTR)"AriCtl: SET needs GAIN, MUTE or PAN\n");
        return RETURN_ERROR;
    }
    tags[n].ti_Tag = TAG_DONE;
    err = AriSetAttrsA(*(ULONG *)args[ARG_ID], tags);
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

/* RELEASE and RESUME: ARIA_Release on the given or the default output. */
static int release(LONG *args, BOOL on)
{
    ULONG id = args[ARG_ID] ? *(ULONG *)args[ARG_ID] : 0, def = 0;
    LONG err = 0;

    if (!id) {
        while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
            AriGetAttrs(id, ARIA_Default, (ULONG)&def, TAG_DONE);
            if (def)
                break;
        }
        if (!id) {
            fault(err ? err : ARIERR_NOOUTPUT);
            return RETURN_FAIL;
        }
    }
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
        PutStr((STRPTR)"AriCtl: cannot open ari.library\n");
    } else {
        if (args[ARG_SET])
            rc = set(args);
        else if (args[ARG_WATCH])
            rc = watch();
        else if (args[ARG_RELEASE] || args[ARG_RESUME])
            rc = release(args, args[ARG_RELEASE] != 0);
        else if (args[ARG_QUIT])
            rc = quit(args[ARG_FORCE] != 0);
        else
            rc = list();
        CloseLibrary(AriBase);
    }
    FreeArgs(rda);
    return rc;
}
