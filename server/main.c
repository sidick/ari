/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * ARI server.
 *
 *   ARI [OUTPUT=null|file] [RATE=hz] [QUANTUM=ms] [FILE=path]
 *
 * Owns the public port "ARI", mixes its clients' streams for one output,
 * and runs until Ctrl-C (refused while streams are open) or a QUIT
 * command. Started by hand or from the startup sequence (docs/api.md).
 */

#include <stdio.h>
#include <string.h>

#include <devices/timer.h>
#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <proto/utility.h>
#include <clib/alib_protos.h>

#include <ari/core/version.h>

#include "server.h"

static const char version[] __attribute__((used)) =
    "$VER: ARI " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

#define TEMPLATE "OUTPUT/K,RATE/N,QUANTUM/N,FILE/K"
enum { ARG_OUTPUT, ARG_RATE, ARG_QUANTUM, ARG_FILE, ARG_COUNT };

#define SERVER_PRI 10

struct Device *TimerBase;
struct Library *UtilityBase;

static struct server srv;

/* Microseconds from the E-clock: GetSysTime() does not advance within a
 * mix pass on every system, and the overload policy times passes. Each
 * call converts the ticks since the last with a Q31 factor, carrying the
 * fraction, so there is no division and nothing overflows; the result
 * wraps at 2^32 us. Called far more often than the 32-bit tick count
 * wraps (about 100 minutes). */
static ULONG eclock_last, eclock_us, eclock_frac, eclock_mult;

static void eclock_init(void)
{
    struct EClockVal ev;
    ULONG freq = ReadEClock(&ev);

    eclock_mult = (ULONG)((1000000ULL << 31) / freq);
    eclock_last = ev.ev_lo;
}

ULONG server_now_us(void)
{
    struct EClockVal ev;
    uint64_t p;

    ReadEClock(&ev);
    p = (uint64_t)(ev.ev_lo - eclock_last) * eclock_mult + eclock_frac;
    eclock_last = ev.ev_lo;
    eclock_us += (ULONG)(p >> 31);
    eclock_frac = (ULONG)p & 0x7fffffff;
    return eclock_us;
}

/* ---- core ops ----------------------------------------------------------- */

static void *op_alloc(void *ctx, uint32_t bytes)
{
    (void)ctx;
    return AllocVec(bytes, MEMF_PUBLIC | MEMF_CLEAR);
}

static void op_free(void *ctx, void *p)
{
    (void)ctx;
    if (p)
        FreeVec(p);
}

static uint32_t op_now(void *ctx)
{
    (void)ctx;
    return server_now_us();
}

static void op_signal(void *ctx, void *owner, uint32_t mask)
{
    struct client *c = owner;

    (void)ctx;
    if (client_alive(c))
        Signal(c->task, mask);
}

/* ---- startup and shutdown ----------------------------------------------- */

static struct MsgPort *create_public_port(void)
{
    struct MsgPort *p;

    Forbid();
    if (FindPort((STRPTR)ARI_PORTNAME)) {
        Permit();
        return NULL;
    }
    p = CreateMsgPort();
    if (p) {
        p->mp_Node.ln_Name = (char *)ARI_PORTNAME;
        p->mp_Node.ln_Pri = 0;
        AddPort(p);
    }
    Permit();
    return p;
}

/* Tell every handle the server is going, and give them a second to reply. */
static void send_quit(struct timerequest *tr, struct MsgPort *tport)
{
    struct ari_notify *n;
    int out;

    for (n = srv.engine.notifies; n; n = n->next)
        if (n->events & ARI_EV_QUIT) {
            n->pend_events |= ARI_EV_QUIT;
            n->pend_count++;
        }
    ari_engine_flush(&srv.engine);

    out = 0;
    for (n = srv.engine.notifies; n; n = n->next)
        out |= n->outstanding;
    if (!out)
        return;
    tr->tr_node.io_Command = TR_ADDREQUEST;
    tr->tr_time.tv_secs = 1;
    tr->tr_time.tv_micro = 0;
    SendIO(&tr->tr_node);
    while (out && !CheckIO(&tr->tr_node)) {
        struct Message *m;

        Wait((1UL << tport->mp_SigBit) | (1UL << srv.reply_port->mp_SigBit));
        while ((m = GetMsg(srv.reply_port)))
            notify_replied(&srv, (struct AriNotifyMessage *)m);
        out = 0;
        for (n = srv.engine.notifies; n; n = n->next)
            out |= n->outstanding;
    }
    if (!CheckIO(&tr->tr_node))
        AbortIO(&tr->tr_node);
    WaitIO(&tr->tr_node);
}

static const struct ari_driver_ops *find_driver(const char *name)
{
    if (!name || !Stricmp((STRPTR)name, (STRPTR)"null"))
        return &out_null_ops;
    if (!Stricmp((STRPTR)name, (STRPTR)"file"))
        return &out_file_ops;
    return NULL;
}

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    struct MsgPort *tport = NULL;
    struct timerequest *tr = NULL;
    struct ari_output_request req;
    struct ari_output_info info;
    struct ari_out_block blk;
    int rc = RETURN_FAIL, timer_open = 0, timer_out = 0, started = 0, forced = 0;
    BYTE old_pri = 0, pri_set = 0;
    ULONG drv_state;

    rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    if (!rda) {
        PrintFault(IoErr(), (STRPTR)"ARI");
        return RETURN_FAIL;
    }

    NewList((struct List *)&srv.clients);
    NewList((struct List *)&srv.notifies);

    UtilityBase = OpenLibrary((STRPTR)"utility.library", 37);
    tport = CreateMsgPort();
    tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
    if (!UtilityBase || !tr || OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ,
                                          &tr->tr_node, 0)) {
        PutStr((STRPTR)"ARI: cannot open utility.library or timer.device\n");
        goto done;
    }
    timer_open = 1;
    TimerBase = tr->tr_node.io_Device;
    eclock_init();

    srv.drv_ops = find_driver((const char *)args[ARG_OUTPUT]);
    if (!srv.drv_ops) {
        Printf((STRPTR)"ARI: unknown output %s (null, file)\n", args[ARG_OUTPUT]);
        goto done;
    }

    srv.reply_port = CreateMsgPort();
    srv.port = create_public_port();
    if (!srv.reply_port || !srv.port) {
        PutStr((STRPTR)(srv.reply_port ? "ARI: already running\n"
                                       : "ARI: out of memory\n"));
        goto done;
    }

    srv.ops.version = ARI_CORE_OPS_VERSION;
    srv.ops.ctx = &srv;
    srv.ops.alloc = op_alloc;
    srv.ops.free = op_free;
    srv.ops.now_us = op_now;
    srv.ops.signal = op_signal;
    srv.ops.notify = notify_deliver;
    ari_engine_init(&srv.engine, &srv.ops);

    memset(&req, 0, sizeof(req));
    memset(&info, 0, sizeof(info));
    req.version = ARI_DRIVER_VERSION;
    req.size = sizeof(req);
    req.rate = args[ARG_RATE] ? *(ULONG *)args[ARG_RATE] : 22050;
    req.quantum_ms = args[ARG_QUANTUM] ? *(ULONG *)args[ARG_QUANTUM] : 20;
    req.args = (const char *)args[ARG_FILE];
    info.version = ARI_DRIVER_VERSION;
    info.size = sizeof(info);
    drv_state = srv.drv_ops->open(&srv.drv, &req, &info);
    if (drv_state != ARI_DRV_ACTIVE) {
        Printf((STRPTR)"ARI: %s output %s: %s\n", (ULONG)srv.drv_ops->name,
               (ULONG)(drv_state == ARI_DRV_REFUSED ? "refused" : "failed"),
               (ULONG)info.reason);
        srv.drv = NULL;
        goto done;
    }
    srv.out = ari_engine_add_output(&srv.engine, srv.drv_ops->name, ARI_ST_ACTIVE, &info);
    if (!srv.out || srv.drv_ops->start(srv.drv)) {
        PutStr((STRPTR)"ARI: cannot start the output\n");
        goto done;
    }
    started = 1;
    old_pri = SetTaskPri(FindTask(NULL), SERVER_PRI);
    pri_set = 1;
    Printf((STRPTR)"ARI: %s output at %lu Hz, %lu-frame quantum\n",
           (ULONG)srv.drv_ops->name, info.rate, info.quantum);
    Flush(Output());
    srv.last_scan_us = server_now_us();

    while (!srv.quit) {
        ULONG sigs, now;
        struct Message *m;

        if (!timer_out) {
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = 0;
            tr->tr_time.tv_micro = srv.out->quantum_us / 2;
            SendIO(&tr->tr_node);
            timer_out = 1;
        }
        sigs = Wait((1UL << srv.port->mp_SigBit) | (1UL << srv.reply_port->mp_SigBit) |
                    (1UL << tport->mp_SigBit) | SIGBREAKF_CTRL_C);

        if (CheckIO(&tr->tr_node)) {
            WaitIO(&tr->tr_node);
            timer_out = 0;
        }
        while ((m = GetMsg(srv.port))) {
            proto_handle(&srv, (struct AriCommand *)m);
            ReplyMsg(m);
        }
        while ((m = GetMsg(srv.reply_port)))
            notify_replied(&srv, (struct AriNotifyMessage *)m);

        while (srv.drv_ops->get_block(srv.drv, &blk)) {
            ari_engine_mix(&srv.engine, srv.out, &blk);
            srv.drv_ops->commit(srv.drv);
            srv.busy_us += srv.out->last_pass_us;
            srv.busy_ms += srv.busy_us / 1000;
            srv.busy_us %= 1000;
            srv.passes++;
        }

        now = server_now_us();
        if (now - srv.last_scan_us >= 1000000) {
            srv.last_scan_us += 1000000;
            if (now - srv.last_scan_us >= 1000000)     /* a long stall */
                srv.last_scan_us = now;
            srv.seconds++;
            clients_scan(&srv);
        }
        ari_engine_flush(&srv.engine);

        if (sigs & SIGBREAKF_CTRL_C) {
            if (srv.engine.streams)
                PutStr((STRPTR)"ARI: streams are open; not quitting "
                       "(AriCtl QUIT FORCE quits anyway)\n");
            else
                srv.quit = 1;
        }
    }
    forced = srv.engine.streams != NULL;
    rc = RETURN_OK;
    {
        ULONG secs = srv.seconds, pct = secs ? srv.busy_ms / secs : 0;    /* x 0.1% */

        Printf((STRPTR)"ARI: %lu passes in %lu s, mixing took %lu ms (%lu.%lu%%)\n",
               srv.passes, secs, srv.busy_ms, pct / 10, pct % 10);
    }

done:
    if (timer_out) {
        AbortIO(&tr->tr_node);
        WaitIO(&tr->tr_node);
    }
    if (srv.engine.ops) {
        struct ari_stream *s;

        /* Forced: mark every ring closed and wake its writer, before
         * commands are refused, so a refused close finds the flag; the
         * rings are left to their clients. */
        for (s = srv.engine.streams; s; s = s->next) {
            s->ring->server_flags |= ARI_RING_CLOSED;
            op_signal(&srv, s->owner, s->sigmask);
        }
    }
    if (srv.port) {
        struct Message *m;

        /* No new commands; answer any that came in meanwhile. */
        Forbid();
        RemPort(srv.port);
        Permit();
        while ((m = GetMsg(srv.port))) {
            ((struct AriCommand *)m)->ac_Error = ARIERR_NOSERVER;
            ReplyMsg(m);
        }
    }
    if (srv.engine.ops) {
        if (timer_open)
            send_quit(tr, tport);
        ari_engine_free(&srv.engine, !forced);
        notify_free_all(&srv);
        while (srv.clients.mlh_Head->mln_Succ) {
            struct MinNode *c = srv.clients.mlh_Head;

            Remove((struct Node *)c);
            FreeVec(c);
        }
    }
    if (srv.drv) {
        if (started)
            srv.drv_ops->stop(srv.drv);
        srv.drv_ops->close(srv.drv);
    }
    if (srv.port)
        DeleteMsgPort(srv.port);
    if (srv.reply_port)
        DeleteMsgPort(srv.reply_port);
    if (timer_open)
        CloseDevice(&tr->tr_node);
    if (tr)
        DeleteIORequest((struct IORequest *)tr);
    if (tport)
        DeleteMsgPort(tport);
    if (UtilityBase)
        CloseLibrary(UtilityBase);
    /* Started from a Shell, this is the Shell's own process. */
    if (pri_set)
        SetTaskPri(FindTask(NULL), old_pri);
    FreeArgs(rda);
    return rc;
}
