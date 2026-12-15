/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Client tracking and notification delivery (docs/api.md, "Client and
 * server lifetime" and "Notification"). */

#include <stddef.h>

#include <dos/dosextens.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>

#include "server.h"

/* Something about a task that stays put while it runs, beside its stack:
 * a Shell runs each command on a new stack and a new seglist, and a
 * library may run a task on a stack of its own for a while (OS 3.2's
 * layout.gadget lays out and draws on one, which can take seconds). In
 * a Shell the next command's seglist is often loaded where the last
 * one's was, so the command's name is taken in too; the same command run
 * again straight after still looks the same until another runs, and a
 * program that renames itself (SetProgramName()) after opening a stream
 * looks gone. */
APTR task_ident(struct Task *t)
{
    if (t->tc_Node.ln_Type == NT_PROCESS) {
        struct Process *pr = (struct Process *)t;

        if (pr->pr_CLI) {
            struct CommandLineInterface *cli = BADDR(pr->pr_CLI);
            const UBYTE *name = BADDR(cli->cli_CommandName);
            ULONG h = (ULONG)cli->cli_Module, i;

            if (name)
                for (i = 1; i <= name[0]; i++)
                    h = (h << 5 | h >> 27) ^ name[i];
            return (APTR)h;
        }
        return (APTR)pr->pr_SegList;
    }
    return t->tc_Node.ln_Name;
}

/* Is task t, as recorded when it opened something, still in exec's task
 * lists? It is the same task if it has the identity recorded and, if that
 * is not enough to tell, the same stack. */
int task_exists(struct Task *t, APTR lower, APTR upper, APTR ident)
{
    struct Node *n;
    int found = 0;

    /* Disable(), as exec's FindTask(): an interrupt's Signal() moves a
     * task from the wait list to the ready list (toccata.audio's process,
     * many times a second), and a walk standing on it follows it there
     * and misses the rest of the wait list: t would be taken for gone. */
    Forbid();
    Disable();
    if (t == SysBase->ThisTask) {
        found = 1;
    } else {
        for (n = SysBase->TaskReady.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
            found = n == &t->tc_Node;
        for (n = SysBase->TaskWait.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
            found = n == &t->tc_Node;
    }
    Enable();
    if (found)
        found = task_ident(t) == ident &&
                (ident || (t->tc_SPLower == lower && t->tc_SPUpper == upper));
    Permit();
    return found;
}

int client_alive(struct client *c)
{
    if (!c->dead && !task_exists(c->task, c->sp_lower, c->sp_upper, c->ident))
        c->dead = 1;
    return !c->dead;
}

struct client *client_get(struct server *srv, struct Task *task)
{
    struct client *c;
    const char *name;
    APTR ident;
    int i;

    Forbid();                   /* the task may be another's (ARIN_Task) */
    ident = task_ident(task);
    Permit();
    for (c = (struct client *)srv->clients.mlh_Head; c->node.mln_Succ;
         c = (struct client *)c->node.mln_Succ)
        if (c->task == task && !c->dead && c->ident == ident &&
            c->sp_lower == task->tc_SPLower && c->sp_upper == task->tc_SPUpper) {
            c->handles++;
            return c;
        }
    c = AllocVec(sizeof(*c), MEMF_PUBLIC | MEMF_CLEAR);
    if (!c)
        return NULL;
    c->task = task;
    c->sp_lower = task->tc_SPLower;
    c->sp_upper = task->tc_SPUpper;
    c->ident = ident;
    c->handles = 1;
    name = task->tc_Node.ln_Name;
    for (i = 0; name && name[i] && i < (int)sizeof(c->name) - 1; i++)
        c->name[i] = name[i];
    /* A Shell's task is named for the Shell ("Background CLI"): the command
     * it is running names the client instead, its last path part. The
     * client waits for this reply, so its CLI structure holds still. */
    if (task->tc_Node.ln_Type == NT_PROCESS && ((struct Process *)task)->pr_CLI) {
        struct CommandLineInterface *cli = BADDR(((struct Process *)task)->pr_CLI);
        const UBYTE *b = cli->cli_CommandName ? BADDR(cli->cli_CommandName) : NULL;
        char path[256];

        if (b && b[0]) {
            for (i = 0; i < b[0]; i++)
                path[i] = (char)b[1 + i];
            path[i] = 0;
            name = (const char *)FilePart((STRPTR)path);
            for (i = 0; name[i] && i < (int)sizeof(c->name) - 1; i++)
                c->name[i] = name[i];
            c->name[i] = 0;
        }
    }
    AddTail((struct List *)&srv->clients, (struct Node *)&c->node);
    return c;
}

void client_put(struct server *srv, struct client *c)
{
    (void)srv;
    if (--c->handles == 0) {
        Remove((struct Node *)&c->node);
        FreeVec(c);
    }
}

/* Once a second: close everything held by tasks that have gone. */
void clients_scan(struct server *srv)
{
    struct client *c, *next;

    for (c = (struct client *)srv->clients.mlh_Head; (next = (struct client *)c->node.mln_Succ);
         c = next) {
        struct ari_stream *s, *snext;
        struct notify *sn, *nnext;

        if (client_alive(c))
            continue;
        /* Taking the last handle frees c, so hold one while closing. */
        c->handles++;
        LOG("client \"%s\" has gone: closing its %lu handles", c->name, c->handles - 1);
        for (s = srv->engine.streams; s; s = snext) {
            snext = s->next;
            if (s->owner == c) {
                LOG("stream %lu \"%s\" (%s): closed, owner gone, %lu underruns", s->id,
                    s->name, c->name, s->underruns);
                ari_engine_close_stream(&srv->engine, s, 1);
                client_put(srv, c);
            }
        }
        for (sn = (struct notify *)srv->notifies.mlh_Head;
             (nnext = (struct notify *)sn->node.mln_Succ); sn = nnext)
            if (sn->n && sn->client == c)
                notify_remove(srv, sn);
        client_put(srv, c);
    }
}

/* ---- notification ------------------------------------------------------- */

static struct notify *from_msg(struct AriNotifyMessage *m)
{
    return (struct notify *)((char *)m - offsetof(struct notify, msg));
}

void notify_deliver(void *ctx, struct ari_notify *n)
{
    struct server *srv = ctx;
    struct notify *sn = n->target;

    if (!client_alive(sn->client)) {
        ari_engine_notify_replied(&srv->engine, n);   /* nothing went out */
        return;
    }
    if (n->by_signal) {
        /* The signalled task need not be the client's own. */
        if (task_exists(sn->task, sn->task_lower, sn->task_upper, sn->task_ident))
            Signal(sn->task, sn->sigmask);
        return;
    }
    sn->msg.anm_Message.mn_Node.ln_Type = NT_MESSAGE;
    sn->msg.anm_Message.mn_ReplyPort = srv->reply_port;
    sn->msg.anm_Message.mn_Length = sizeof(sn->msg);
    sn->msg.anm_Version = 1;
    sn->msg.anm_Events = n->sent_events;
    sn->msg.anm_ID = n->sent_id;
    sn->msg.anm_Type = n->sent_type;
    sn->msg.anm_Count = n->sent_count;
    PutMsg(sn->port, &sn->msg.anm_Message);
}

void notify_replied(struct server *srv, struct AriNotifyMessage *m)
{
    struct notify *sn = from_msg(m);

    if (sn->n) {
        ari_engine_notify_replied(&srv->engine, sn->n);
    } else {                            /* removed while out: now it can go */
        Remove((struct Node *)&sn->node);
        FreeVec(sn);
    }
}

struct notify *notify_add(struct server *srv, struct client *c, struct TagItem *tags,
                          LONG *err)
{
    struct MsgPort *port = (struct MsgPort *)GetTagData(ARIN_Port, 0, tags);
    struct Task *task = (struct Task *)GetTagData(ARIN_Task, 0, tags);
    LONG bit = (LONG)GetTagData(ARIN_SignalBit, (ULONG)-1, tags);
    ULONG events = GetTagData(ARIN_Events, ~0UL, tags);
    ULONG types = GetTagData(ARIN_Types, ~0UL, tags);
    struct notify *sn;

    if ((port != NULL) == (task != NULL) || (task && (bit < 0 || bit > 31))) {
        *err = ARIERR_BADTAG;
        return NULL;
    }
    sn = AllocVec(sizeof(*sn), MEMF_PUBLIC | MEMF_CLEAR);
    if (!sn) {
        *err = ARIERR_NOMEM;
        return NULL;
    }
    sn->client = c;
    sn->port = port;
    sn->task = task;
    if (task) {
        Forbid();               /* another task: its Shell may change command */
        sn->task_lower = task->tc_SPLower;
        sn->task_upper = task->tc_SPUpper;
        sn->task_ident = task_ident(task);
        Permit();
    }
    sn->sigmask = task ? 1UL << bit : 0;
    sn->n = ari_engine_add_notify(&srv->engine, c, sn, events, types, task != NULL);
    if (!sn->n) {
        FreeVec(sn);
        *err = ARIERR_NOMEM;
        return NULL;
    }
    AddTail((struct List *)&srv->notifies, (struct Node *)&sn->node);
    *err = ARIERR_OK;
    return sn;
}

/* Is message m still queued at port p? Under Forbid(). */
static int queued_at(struct MsgPort *p, struct Message *m)
{
    struct Node *n;

    for (n = p->mp_MsgList.lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (n == &m->mn_Node)
            return 1;
    return 0;
}

void notify_remove(struct server *srv, struct notify *sn)
{
    int out = sn->n->outstanding;
    /* A dead client's port may be freed: never look at it. Its message
     * is left, as a zombie that is never replied. */
    int port_ok = out && client_alive(sn->client);

    ari_engine_remove_notify(&srv->engine, sn->n);
    sn->n = NULL;
    client_put(srv, sn->client);
    sn->client = NULL;
    if (out) {
        /* Take it back if the client has not got it yet; otherwise it is
         * freed when the reply comes. */
        if (port_ok) {
            Forbid();
            if (queued_at(sn->port, &sn->msg.anm_Message)) {
                Remove(&sn->msg.anm_Message.mn_Node);
                out = 0;
            }
            Permit();
        }
        if (out)
            return;
    }
    Remove((struct Node *)&sn->node);
    FreeVec(sn);
}

/* At exit. A message a client still holds is never freed: its reply port is
 * cleared, so its ReplyMsg() only marks it free, and the memory is left. */
void notify_free_all(struct server *srv)
{
    struct notify *sn, *next;

    for (sn = (struct notify *)srv->notifies.mlh_Head;
         (next = (struct notify *)sn->node.mln_Succ); sn = next) {
        int held = 0, port_ok = 0;

        if (sn->n) {
            held = sn->n->outstanding;
            port_ok = held && client_alive(sn->client);
            ari_engine_remove_notify(&srv->engine, sn->n);
            sn->n = NULL;
        } else {
            held = 1;
        }
        Remove((struct Node *)&sn->node);
        if (held) {
            Forbid();
            if (port_ok && queued_at(sn->port, &sn->msg.anm_Message)) {
                Remove(&sn->msg.anm_Message.mn_Node);
                held = 0;
            } else {
                sn->msg.anm_Message.mn_ReplyPort = NULL;
            }
            Permit();
        }
        if (!held)
            FreeVec(sn);
    }
}
