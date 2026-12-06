/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_PRIVATE_PROTOCOL_H
#define ARI_PRIVATE_PROTOCOL_H

/*
 * Private protocol between ari.library and the ARI server. Not part of the
 * public API: both ship together, and a version mismatch fails cleanly with
 * ARIERR_VERSION. See docs/api.md, "Client and server".
 *
 * ari.library sends an AriCommand to the server's public port ARI_PORTNAME
 * and waits for the reply. The server reads the caller's tag lists and
 * buffers directly while it holds the message (one address space), and
 * copies anything it keeps.
 */

#include <exec/ports.h>
#include <exec/tasks.h>
#include <proto/exec.h>
#include <utility/tagitem.h>
#include <libraries/ari.h>

#define ARI_PORTNAME        "ARI"
#define ARI_PROTOCOL_VERSION 1

enum ari_cmd {
    ARICMD_OPEN_STREAM = 1,     /* tags; returns id, ring, signal bit used */
    ARICMD_CLOSE_STREAM,        /* id */
    ARICMD_NEXT_OBJECT,         /* type, previd; returns id */
    ARICMD_GET_ATTRS,           /* id, tags; returns count */
    ARICMD_SET_ATTRS,           /* id, tags */
    ARICMD_ADD_NOTIFY,          /* tags; returns handle id */
    ARICMD_REM_NOTIFY,          /* handle id */
    ARICMD_QUIT                 /* arg[0]: 1 = force even with streams open */
};

struct AriCommand {
    struct Message ac_Message;
    UWORD   ac_Version;         /* ARI_PROTOCOL_VERSION */
    UWORD   ac_Command;         /* enum ari_cmd */
    LONG    ac_Error;           /* reply: ARIERR_ */
    struct Task *ac_Task;       /* the calling task (owner of streams and notifies) */
    ULONG   ac_Arg[4];          /* command arguments and results */
    struct TagItem *ac_Tags;    /* command tag list, may be NULL */
    APTR    ac_Result;          /* reply: e.g. the struct AriRing * of a new stream */
};

/* A zeroed command, ready for its arguments. */
static inline void ari_init_command(struct AriCommand *cmd)
{
    UBYTE *p = (UBYTE *)cmd;
    ULONG i;

    for (i = 0; i < sizeof(*cmd); i++)
        p[i] = 0;
}

/* Send cmd to the server and wait for its reply; returns the reply's
 * ac_Error, or ARIERR_NOSERVER. The reply port lives on the stack and uses
 * SIGB_SINGLE, the exec convention for a synchronous call, so a call
 * allocates nothing. */
static inline LONG ari_send_command(struct AriCommand *cmd, UWORD command)
{
    struct MsgPort reply, *port;

    reply.mp_Node.ln_Type = NT_MSGPORT;
    reply.mp_Node.ln_Name = NULL;
    reply.mp_Flags = PA_SIGNAL;
    reply.mp_SigBit = SIGB_SINGLE;
    reply.mp_SigTask = FindTask(NULL);
    reply.mp_MsgList.lh_Head = (struct Node *)&reply.mp_MsgList.lh_Tail;
    reply.mp_MsgList.lh_Tail = NULL;
    reply.mp_MsgList.lh_TailPred = (struct Node *)&reply.mp_MsgList.lh_Head;
    SetSignal(0, SIGF_SINGLE);

    cmd->ac_Message.mn_Node.ln_Type = NT_MESSAGE;
    cmd->ac_Message.mn_ReplyPort = &reply;
    cmd->ac_Message.mn_Length = sizeof(*cmd);
    cmd->ac_Version = ARI_PROTOCOL_VERSION;
    cmd->ac_Command = command;
    cmd->ac_Error = ARIERR_OK;
    if (!cmd->ac_Task)          /* a caller may act for another task */
        cmd->ac_Task = reply.mp_SigTask;
    Forbid();
    port = FindPort((STRPTR)ARI_PORTNAME);
    if (port)
        PutMsg(port, &cmd->ac_Message);
    Permit();
    if (!port)
        return ARIERR_NOSERVER;
    WaitPort(&reply);
    GetMsg(&reply);
    return cmd->ac_Error;
}

#endif /* ARI_PRIVATE_PROTOCOL_H */
