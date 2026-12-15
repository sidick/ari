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
#include <ari/core/prefs.h>
#include <ari/driver.h>
#include <ari/private/protocol.h>

/* A task that has streams or notify handles open. */
struct client {
    struct MinNode node;
    struct Task *task;
    APTR sp_lower, sp_upper;    /* with the address, tell a new task from the old */
    APTR ident;                 /* task_ident() */
    ULONG handles;              /* streams and notify handles still open */
    UBYTE dead;
    char name[32];              /* the task's name, for ARIA_Owner */
};

/* One output: a driver instance and the engine's output it feeds. */
struct server_output {
    const struct ari_driver_ops *ops;
    struct ari_driver *drv;
    struct ari_output *out;
    ULONG streams;              /* on this output, as last counted */
    ULONG underruns;            /* the driver's count, as last seen */
    ULONG passes;               /* mix passes, and the time they took (ARIA_Passes, _MixMs) */
    ULONG busy_ms, busy_us;     /* ms, and us below 1 ms */
    ULONG log_passes, log_ms;   /* as of the event log's last summary */
    UBYTE started;
    UBYTE was_active;           /* active at the end of the last wake */
};

#define SERVER_PRI 10           /* the server's task */
#define PRI_DECAY_SECS 60       /* calm this long before the priority steps down one */
#define SERVER_PRI_MAX 19       /* raised no further: input.device is at 20; hosted
                                 * drivers' tasks, so taking a card waits for none
                                 * the server has risen above */

#define SERVER_OUTPUTS 8

/* The server task's stack (libnix's __stack, main.c; docs/stack.md).
 * Started from a Shell, `Run` or AriStartServer() it would otherwise run
 * on the Shell's, 4 KB by default; the measured peak is under 4 KB, so
 * 16 KB leaves room for the OS's own calls on slower file systems. */
#define SERVER_STACK 16384

/* main.c: the stack painted at start, so its high-water mark can be read
 * (ARIA_StackUsed, the exit line) without any cost per pass. */
ULONG server_stack_size(void);
ULONG server_stack_used(void);

/* The shell's side of a notify handle; the engine's handle points here. */
struct notify {
    struct MinNode node;
    struct ari_notify *n;       /* NULL once removed while a message is out */
    struct client *client;
    struct MsgPort *port;       /* message handles */
    struct Task *task;          /* signal handles */
    APTR task_lower, task_upper; /* its stack bounds and identity, as for clients */
    APTR task_ident;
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
    struct server_output outputs[SERVER_OUTPUTS];
    ULONG n_outputs;
    ULONG last_scan_us;
    ULONG seconds;              /* run time, for the exit report */
    ULONG wake_mask;            /* the driver's wake signal */
    struct Task *task;
    LONG pri;                   /* the server task's, as last read or set */
    LONG base;                  /* its priority before streams opened */
    ULONG shared;               /* wakes in a row sharing the CPU at pri */
    ULONG raised_at;            /* seconds, when last raised for falling behind */
    LONG floor;                 /* lowest priority the decay may reach: raised above a task sharing the CPU */
    ULONG trouble_at;           /* seconds, when last behind or raised */
    ULONG decay_secs;           /* calm time before a step down; doubles if trouble returns soon */
    ULONG decayed_at;           /* seconds, when last stepped down */
    UBYTE had_streams;          /* streams open at the last wake */
    struct ari_prefs prefs;     /* ENV:ARI/Settings and Streams, as last read */
    UBYTE quit;
};

/* clients.c */
struct client *client_get(struct server *srv, struct Task *task);
void client_put(struct server *srv, struct client *c);
int client_alive(struct client *c);
APTR task_ident(struct Task *t);
int task_exists(struct Task *t, APTR lower, APTR upper, APTR ident);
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
/* Milliseconds since the server started (the event log's clock; 64-bit,
 * so it never wraps), with the E-clock reading it was taken at. */
uint64_t server_uptime_ms(void);
uint64_t server_uptime_at(ULONG *eclock_lo);
/* The engine's event hook follows the log's state (main.c). */
void server_log_hook(void);
/* Add a pass's microseconds to a ms count with its carry below 1 ms. */
static inline void server_account_us(ULONG *ms, ULONG *us, ULONG add)
{
    *us += add;
    *ms += *us / 1000;
    *us %= 1000;
}
/* The server's passes and mixing ms over every output (the exit report). */
void server_totals(const struct server *s, ULONG *passes, ULONG *busy_ms);

#define PREFS_SETTINGS  "ENV:ARI/Settings"
#define PREFS_STREAMS   "ENV:ARI/Streams"
/* ARIA_Release on the output. */
void server_release(struct server *s, struct server_output *so, int release);
/* The server output behind an engine output ID (0: the default), or NULL. */
struct server_output *server_output_find(struct server *s, ULONG id);
/* Signals a built-in driver's own ports use; the server waits on them too
 * and asks the driver for blocks (and its state) after each. */
extern ULONG server_extra_sigs;

/* The Paula output's settings, from the command line. */
struct paula_config {
    ULONG mode;                 /* 8 or 14 */
    ULONG ahead;                /* blocks mixed ahead of the one playing */
    LONG precedence;            /* audio.device allocation precedence */
};
extern struct paula_config server_paula;

/* Seconds with no streams before an output frees its hardware (HOLD). */
extern ULONG server_hold_s;

/* log.c: the event log (userdocs/Troubleshooting-and-FAQ.md, "Reporting a
 * problem"; include/ari/private/logfile.h). Off, it costs the one flag
 * check in LOG(). Lines go into a shared ring in memory; a logger process
 * of its own writes the file, so this task never does DOS I/O for it. */
extern UBYTE server_log_on;
#define LOG(...) do { if (server_log_on) server_log_line(__VA_ARGS__); } while (0)
/* DEBUG from the command line (NULL if not given), else the Settings file,
 * else ENV:ARIDEBUG as it was at the server's start (read once). Turns the
 * log on or off accordingly; called again when the settings change. */
void server_log_apply(const char *arg, const struct ari_prefs *p);
/* An output's hardware underruns: a line for the first in a second, a
 * count for the rest on the tick after. */
void server_log_underrun(ULONG output_id, ULONG total, ULONG more);
void server_log_line(const char *fmt, ...);
/* A successful set, in words: the first of an attribute of an object in a
 * second is logged at once, the last of a run on the next tick after that
 * second. */
void server_log_set(ULONG id, ULONG tag, const char *what, const char *by);
/* Errors handed to clients: 1 for the first few in a second, then 0 until
 * the next second, when a line says how many were left out. */
int server_log_error_ok(void);
void server_log_exit(void);
/* The engine's event hook, set while the log is on: queues the event. */
void server_log_event(void *ctx, uint32_t type, uint32_t id, uint32_t event);
/* Once a wake, between passes: the shared clock and the queued events. */
void server_log_tick(struct server *s);
/* A library error's name, for the log. */
const char *server_log_errname(LONG err);

/* Built-in output drivers. */
extern const struct ari_driver_ops out_null_ops;
extern const struct ari_driver_ops out_file_ops;
extern const struct ari_driver_ops out_paula_ops;
extern const struct ari_driver_ops out_ahi_ops;

#endif
