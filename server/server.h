/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_SERVER_H
#define ARI_SERVER_H

/*
 * The server shell: one process that owns the public port, runs the core
 * engine, mixes for its output and tracks its clients. Everything runs on
 * this process, so nothing here needs locking beyond Forbid() for exec's
 * own lists.
 */

#include <exec/lists.h>
#include <exec/ports.h>
#include <exec/tasks.h>

#include <ari/core/engine.h>
#include <ari/driver.h>
#include <ari/private/protocol.h>

/* A task that has streams or notify handles open. */
struct client {
    struct MinNode node;
    struct Task *task;
    APTR sp_lower, sp_upper;    /* with the address, tell a new task from the old */
    ULONG handles;              /* streams and notify handles still open */
    UBYTE dead;
    char name[32];              /* the task's name, for ARIA_Owner */
};

/* The shell's side of a notify handle; the engine's handle points here. */
struct notify {
    struct MinNode node;
    struct ari_notify *n;       /* NULL once removed while a message is out */
    struct client *client;
    struct MsgPort *port;       /* message handles */
    struct Task *task;          /* signal handles */
    APTR task_lower, task_upper; /* its stack bounds, as for clients */
    ULONG sigmask;
    struct AriNotifyMessage msg;
};

struct server {
    struct ari_engine engine;
    struct ari_core_ops ops;
    struct MsgPort *port;       /* public, ARI_PORTNAME */
    struct MsgPort *reply_port; /* notification replies */
    struct MinList clients;
    struct MinList notifies;    /* all shell handles, including zombies */
    const struct ari_driver_ops *drv_ops;
    struct ari_driver *drv;
    struct ari_output *out;
    ULONG last_scan_us;
    ULONG seconds;              /* run time, for the exit report */
    ULONG busy_ms, busy_us;     /* time spent mixing: ms, and us below 1 ms */
    ULONG passes;
    ULONG wake_mask;            /* the driver's wake signal */
    struct Task *task;
    UBYTE quit;
};

/* clients.c */
struct client *client_get(struct server *srv, struct Task *task);
void client_put(struct server *srv, struct client *c);
int client_alive(struct client *c);
int task_exists(struct Task *t, APTR lower, APTR upper);
void clients_scan(struct server *srv);
void notify_deliver(void *ctx, struct ari_notify *n);
void notify_replied(struct server *srv, struct AriNotifyMessage *m);
struct notify *notify_add(struct server *srv, struct client *c, struct TagItem *tags,
                          LONG *err);
void notify_remove(struct server *srv, struct notify *sn);
void notify_free_all(struct server *srv);

/* proto.c */
void proto_handle(struct server *srv, struct AriCommand *cmd);

/* main.c */
ULONG server_now_us(void);
ULONG server_eclock_freq(void);
/* ARIA_Release on the output. */
void server_release(struct server *s, int release);
/* Signals a built-in driver's own ports use; the server waits on them too
 * and asks the driver for blocks (and its state) after each. */
extern ULONG server_extra_sigs;

/* The Paula output's settings, from the command line. */
struct paula_config {
    ULONG mode;                 /* 8 or 14 */
    ULONG ahead;                /* blocks mixed ahead of the one playing */
    ULONG hold_s;               /* free Paula after this long with no streams */
    LONG precedence;            /* audio.device allocation precedence */
};
extern struct paula_config server_paula;

/* Built-in output drivers. */
extern const struct ari_driver_ops out_null_ops;
extern const struct ari_driver_ops out_file_ops;
extern const struct ari_driver_ops out_paula_ops;

#endif
