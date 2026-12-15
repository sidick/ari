/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * ARI server.
 *
 *   ARI [OUTPUT=paula|null|file|ahi:MODEID ...] [RATE=hz] [QUANTUM=ms]
 *       [FILE=path] [MODE=8|14] [AHEAD=blocks] [HOLD=s] [PRECEDENCE=n] [DITHER]
 *       [RATESNAP] [DEBUG=path|YES|NO]
 *
 * One output for each OUTPUT given, the first being the default (Paula
 * alone if none is), all at RATE (default 22050 Hz). A hosted AHI driver
 * is named by its audio mode ID in hex, with an optional rate of its own
 * ("ahi:0x000A0003", "ahi:$A0003,44100"); see docs/phase3.md. HOLD is the
 * seconds with no streams before Paula or a card is freed (default 3).
 *
 * Paula: MODE 14 (four channels) or 8 (two), AHEAD blocks mixed ahead
 * (default 2; each block is QUANTUM, default 10 ms), the audio.device
 * PRECEDENCE (default -90), DITHER for 8-bit output. RATESNAP: a stream within
 * 0.2% of its output's rate plays at the output's rate (Paula cannot make
 * 22,050 Hz, only 22,030), without resampling. DEBUG: the event log
 * (server.h, log.c), else the Settings file's DEBUG, else ENV:ARIDEBUG.
 *
 * Owns the public port "ARI", mixes its clients' streams for its outputs,
 * and runs until Ctrl-C (refused while streams are open) or a QUIT
 * command. Started by hand or from the startup sequence (docs/api.md).
 */

#include <stdio.h>
#include <string.h>

#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/notify.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <proto/utility.h>
#include <clib/alib_protos.h>

#include <ari/core/paula.h>
#include <ari/core/names.h>
#include <ari/core/version.h>

#include "server.h"

static const char version[] __attribute__((used)) =
    "$VER: ARI " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

/* libnix moves the program to a stack of this size when the one it was
 * started on is smaller (its swapstack.o, pulled in by the link option
 * in CMakeLists.txt: the variable alone links nothing). */
unsigned long __stack = SERVER_STACK;

/* The stack is painted once at start; the high-water mark is the lowest
 * word the paint is gone from, found by a scan when asked for. */
#define STACK_PAINT 0x5ac3a55aUL

static void stack_paint(void)
{
    struct Task *t = FindTask(NULL);
    ULONG *lo = (ULONG *)t->tc_SPLower, *p;

    __asm__ volatile("move.l %%sp,%0" : "=r"(p));
    p -= 16;                            /* this frame and its callees' */
    while (p > lo)
        *--p = STACK_PAINT;
}

ULONG server_stack_size(void)
{
    struct Task *t = FindTask(NULL);

    return (ULONG)((UBYTE *)t->tc_SPUpper - (UBYTE *)t->tc_SPLower);
}

ULONG server_stack_used(void)
{
    struct Task *t = FindTask(NULL);
    ULONG *lo = (ULONG *)t->tc_SPLower, *hi = (ULONG *)t->tc_SPUpper, *p = lo;

    while (p < hi && *p == STACK_PAINT)
        p++;
    return (ULONG)((UBYTE *)hi - (UBYTE *)p);
}

#define TEMPLATE "OUTPUT/K/M,RATE/N,QUANTUM/N,FILE/K,MODE/N,AHEAD/N,HOLD/N,PRECEDENCE/N," \
                 "DITHER/S,RATESNAP/S,DEBUG/K"
enum { ARG_OUTPUT, ARG_RATE, ARG_QUANTUM, ARG_FILE, ARG_MODE, ARG_AHEAD, ARG_HOLD,
       ARG_PRECEDENCE, ARG_DITHER, ARG_RATESNAP, ARG_DEBUG, ARG_COUNT };


struct Device *TimerBase;
struct Library *UtilityBase;

static struct server srv;

ULONG server_extra_sigs;
struct paula_config server_paula = { 14, 2, -90 };
ULONG server_hold_s = 3;

/* What outputs open with: the command line, else ENV:ARI/Settings, else
 * the defaults. */
static struct {
    ULONG rate, quantum_ms;
    const char *file;
    UBYTE dither, snap;
} cfg = { 22050, 0, NULL, 0, 0 };

#define PREFS_MAX       4096

static char prefs_text[PREFS_MAX];
static struct ari_prefs prefs_started;      /* the settings outputs opened with */
static struct ari_prefs prefs_shown;        /* as last reported changed */
static struct NotifyRequest prefs_nr[2];
static BYTE prefs_bit = -1;
static UBYTE prefs_watching[2];
static ULONG prefs_retry, prefs_retry_at;   /* files that read empty, and when to look again */

/* Microseconds from the E-clock: GetSysTime() does not advance within a
 * mix pass on every system, and the overload policy times passes. Each
 * call converts the ticks since the last with a Q31 factor, carrying the
 * fraction, so there is no division and nothing overflows; the result
 * wraps at 2^32 us. Called far more often than the 32-bit tick count
 * wraps (about 100 minutes). */
static ULONG eclock_last, eclock_us, eclock_frac, eclock_mult;

static ULONG eclock_freq;
static struct EClockVal eclock_start;   /* the event log's zero */

ULONG server_eclock_freq(void)
{
    return eclock_freq;
}

static void eclock_init(void)
{
    struct EClockVal ev;
    ULONG freq = eclock_freq = ReadEClock(&ev);

    eclock_mult = (ULONG)((1000000ULL << 31) / freq);
    eclock_last = ev.ev_lo;
    eclock_start = ev;
}

void server_eclock_base(ULONG *hi, ULONG *lo)
{
    *hi = eclock_start.ev_hi;
    *lo = eclock_start.ev_lo;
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

/* From the E-clock since eclock_init(), in 64 bits so it does not wrap:
 * the same reading ahi.device's lines use (include/ari/private/logfile.h). */
uint64_t server_uptime_at(ULONG *eclock_lo)
{
    struct EClockVal ev;
    uint64_t now, base;

    ReadEClock(&ev);
    *eclock_lo = ev.ev_lo;
    now = ((uint64_t)ev.ev_hi << 32) | ev.ev_lo;
    base = ((uint64_t)eclock_start.ev_hi << 32) | eclock_start.ev_lo;
    return (now - base) * 1000 / eclock_freq;
}

uint64_t server_uptime_ms(void)
{
    ULONG lo;

    return server_uptime_at(&lo);
}

/* The event log takes state changes from the engine while it is on, and
 * its summaries count from when it came on. */
void server_log_hook(void)
{
    static UBYTE was_on;
    ULONG i;

    srv.engine.on_event = server_log_on ? server_log_event : NULL;
    srv.engine.on_event_ctx = &srv;
    if (server_log_on && !was_on)
        for (i = 0; i < srv.n_outputs; i++) {
            srv.outputs[i].log_passes = srv.outputs[i].passes;
            srv.outputs[i].log_ms = srv.outputs[i].busy_ms;
        }
    was_on = server_log_on;
}

void server_totals(const struct server *s, ULONG *passes, ULONG *busy_ms)
{
    ULONG i;

    *passes = *busy_ms = 0;
    for (i = 0; i < s->n_outputs; i++) {
        *passes += s->outputs[i].passes;
        *busy_ms += s->outputs[i].busy_ms;
    }
}

/* The 14-bit calibration file, if there is one: the tables for each side
 * (the same one when both sides are alike). */
static uint16_t *cal_tables[2];

static void load_calibration(struct ari_output *o)
{
    UBYTE file[513], steps[2][256];
    BPTR fh = Open((STRPTR)ARI_PAULA_CAL_FILE, MODE_OLDFILE);
    LONG n;
    int i;

    if (!fh)
        return;
    n = Read(fh, file, sizeof(file));
    Close(fh);
    if (n < 0 || !ari_paula_cal_decode(file, (ULONG)n, steps[0], steps[1])) {
        Printf((STRPTR)"ARI: %s is not a calibration table; not used\n",
               (ULONG)ARI_PAULA_CAL_FILE);
        return;
    }
    for (i = 0; i < 2; i++) {
        if (i && !memcmp(steps[0], steps[1], 256))
            break;
        cal_tables[i] = AllocVec(65536 * sizeof(uint16_t), MEMF_PUBLIC);
        if (!cal_tables[i]) {
            PutStr((STRPTR)"ARI: no memory for the calibration table; not used\n");
            return;
        }
        ari_paula_cal_table(steps[i], cal_tables[i]);
    }
    o->cal[0] = cal_tables[0];
    o->cal[1] = cal_tables[1] ? cal_tables[1] : cal_tables[0];
    Printf((STRPTR)"ARI: 14-bit calibration from %s\n", (ULONG)ARI_PAULA_CAL_FILE);
}

/* The driver's wake, from any context including an interrupt. */
static void wake(void *data)
{
    struct server *s = data;

    Signal(s->task, s->wake_mask);
}

/* Count each output's streams, in one walk of the list. */
static void count_streams(struct server *s)
{
    struct ari_stream *str;
    ULONG i;

    for (i = 0; i < s->n_outputs; i++)
        s->outputs[i].streams = 0;
    for (str = s->engine.streams; str; str = str->next)
        for (i = 0; i < s->n_outputs; i++)
            if (str->out == s->outputs[i].out) {
                s->outputs[i].streams++;
                break;
            }
}

/* Bring an output's state in line with its driver's (streams as last
 * counted). */
static void driver_state(struct server *s, struct server_output *so)
{
    char reason[64];
    ULONG st;

    if (!so->ops->control || !so->out)
        return;
    so->ops->control(so->drv, ARI_DRVC_STREAMS, so->streams, NULL);
    reason[0] = 0;
    st = so->ops->control(so->drv, ARI_DRVC_STATE, 0, reason);
    ari_engine_set_output_state(&s->engine, so->out,
                                st == ARI_DRV_STANDBY ? ARI_ST_STANDBY :
                                st == ARI_DRV_RELEASED ? ARI_ST_RELEASED :
                                st == ARI_DRV_TAKEN ? ARI_ST_TAKEN : ARI_ST_ACTIVE,
                                reason);
}

/* Adjusts the server's priority while streams are open. Exec shares the
 * CPU in turns between ready tasks of one priority, a turn lasting up to
 * 80 ms, longer than an output's buffer; a task above the server always
 * wins. So:
 * - Streams opening: the server rises to SERVER_PRI + 1 at once, above
 *   a task at its priority. Found sharing turns later, it may never get a
 *   turn to find it: a hosted driver that calls its hook from an
 *   interrupt does not switch tasks, so the other task keeps the CPU for
 *   its whole turn (docs/phase4.md, "Application corpus").
 * - A task at the server's priority ready to run while the server runs
 *   shares turns with it. (While the server runs, no ready task is above
 *   it.) Found so on SHARED_WAKES wakes in a row, it is a lasting load, a
 *   decoder say, not a file system's burst: the server rises above it,
 *   before it falls behind.
 * - Fallen behind (an output woke it with more than one block free, or
 *   underran) with no such task: something above it ran meanwhile, or a
 *   Forbid() or the server's own passes held it up, which a priority
 *   cannot help. It cannot tell which, so it rises one step, at most once
 *   a second.
 * Never above SERVER_PRI_MAX. After PRI_DECAY_SECS without trouble it steps
 * back down one at a time, to the level it needed for a task sharing the CPU
 * at the lowest (the floor); back to where it was once no streams are
 * open. The priority is read back each time, in case something else
 * changed it. ARI's own tasks don't count. */
static int ours(struct Task *t)
{
    return t->tc_Node.ln_Name && strcmp(t->tc_Node.ln_Name, "ARI AHI driver") == 0;
}

#define SHARED_WAKES 3

static void adjust_pri(struct server *s, int behind)
{
    struct Task *t, *top = NULL;
    char name[32] = "";
    LONG pri = -128;

    if (s->pri >= SERVER_PRI_MAX)
        return;
    Disable();
    for (t = (struct Task *)SysBase->TaskReady.lh_Head; t->tc_Node.ln_Succ;
         t = (struct Task *)t->tc_Node.ln_Succ) {
        if (t->tc_Node.ln_Pri < s->pri)
            break;                                      /* highest first */
        if (!ours(t)) {
            top = t;
            break;
        }
    }
    if (top) {
        pri = top->tc_Node.ln_Pri;
        if (top->tc_Node.ln_Name)
            strncpy(name, top->tc_Node.ln_Name, sizeof(name) - 1);
    }
    Enable();
    if (!top)
        s->shared = 0;
    else if (++s->shared < SHARED_WAKES)
        top = NULL;                                     /* not yet lasting */
    if (top) {
        s->pri = pri + 1;
        s->floor = s->pri > SERVER_PRI_MAX ? SERVER_PRI_MAX : s->pri;
        s->trouble_at = s->seconds;
        Printf((STRPTR)"ARI: priority %ld, above \"%s\" at %ld\n", s->pri, name, pri);
        LOG("priority %ld, above \"%s\" at %ld", s->pri, name, pri);
    } else if (behind && s->seconds != s->raised_at) {
        s->raised_at = s->seconds;
        s->trouble_at = s->seconds;
        s->pri++;
        Printf((STRPTR)"ARI: priority %ld, behind\n", s->pri);
        LOG("priority %ld, behind", s->pri);
    } else {
        return;
    }
    if (s->pri > SERVER_PRI_MAX)
        s->pri = SERVER_PRI_MAX;
    s->shared = 0;
    SetTaskPri(s->task, s->pri);
}

void server_release(struct server *s, struct server_output *so, int release)
{
    so->ops->control(so->drv, ARI_DRVC_RELEASE, release != 0, NULL);
    count_streams(s);
    driver_state(s, so);
}

struct server_output *server_output_find(struct server *s, ULONG id)
{
    ULONG i;

    if (!id)
        id = s->engine.default_output;
    for (i = 0; i < s->n_outputs; i++)
        if (s->outputs[i].out && s->outputs[i].out->id == id)
            return &s->outputs[i];
    return NULL;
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

/* Reads and parses one prefs file. At start a missing file is an empty
 * one; on a reload a file that cannot be read, or reads empty, is taken as
 * unchanged (an editor or AriCtl SAVE rewriting it leaves it so for a
 * moment, and a live setting must not flip and flip back on that). */
static void load_prefs(int streams, int reload)
{
    const char *path = streams ? PREFS_STREAMS : PREFS_SETTINGS;
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n = 0;
    ULONG line;
    char err[64];

    if (fh) {
        n = Read(fh, prefs_text, PREFS_MAX);
        Close(fh);
        if (n < 0)
            n = 0;
        else if (n == PREFS_MAX)
            Printf((STRPTR)"ARI: %s: only the first %ld bytes are read\n", (ULONG)path,
                   (LONG)PREFS_MAX);
    }
    if (reload && n == 0) {
        /* Taken as unchanged for now; read again on the next second's
         * tick, and whatever is there then, empty included, applies. */
        prefs_retry |= 1u << streams;
        prefs_retry_at = srv.seconds + 1;
        return;
    }
    line = streams ? ari_prefs_parse_streams(&srv.prefs, prefs_text, (ULONG)n, err)
                   : ari_prefs_parse_settings(&srv.prefs, prefs_text, (ULONG)n, err);
    if (line)
        Printf((STRPTR)"ARI: %s line %lu: %s; the line is ignored\n", (ULONG)path, line,
               (ULONG)err);
}

/* The settings from the command line, else from the prefs. */
static int apply_settings(LONG *args)
{
    const struct ari_prefs *p = &srv.prefs;

    cfg.rate = args[ARG_RATE] ? *(ULONG *)args[ARG_RATE]
             : p->have & ARI_PREF_RATE ? p->rate : 22050;
    cfg.quantum_ms = args[ARG_QUANTUM] ? *(ULONG *)args[ARG_QUANTUM]
                   : p->have & ARI_PREF_QUANTUM ? p->quantum_ms : 0;
    cfg.file = (const char *)args[ARG_FILE];
    cfg.dither = args[ARG_DITHER] || (p->have & ARI_PREF_DITHER && p->dither);
    cfg.snap = args[ARG_RATESNAP] || (p->have & ARI_PREF_RATESNAP && p->ratesnap);
    if (args[ARG_MODE])
        server_paula.mode = *(ULONG *)args[ARG_MODE];
    else if (p->have & ARI_PREF_MODE)
        server_paula.mode = p->mode;
    if (args[ARG_AHEAD])
        server_paula.ahead = *(ULONG *)args[ARG_AHEAD];
    else if (p->have & ARI_PREF_AHEAD)
        server_paula.ahead = p->ahead;
    if (args[ARG_PRECEDENCE])
        server_paula.precedence = *(LONG *)args[ARG_PRECEDENCE];
    else if (p->have & ARI_PREF_PRECEDENCE)
        server_paula.precedence = p->precedence;
    server_hold_s = args[ARG_HOLD] ? *(ULONG *)args[ARG_HOLD]
                  : p->have & ARI_PREF_HOLD ? p->hold_s : 3;
    if (server_hold_s > 3600) {
        PutStr((STRPTR)"ARI: HOLD must be 0-3600 s\n");
        return 0;
    }
    return 1;
}

/* Do two sets of settings open outputs differently? Settings given on the
 * command line don't count: those stay. */
static int outputs_differ(const struct ari_prefs *a, const struct ari_prefs *b, LONG *args)
{
    static const struct { ULONG bit; int arg; } one[] = {
        { ARI_PREF_RATE, ARG_RATE }, { ARI_PREF_QUANTUM, ARG_QUANTUM },
        { ARI_PREF_MODE, ARG_MODE }, { ARI_PREF_AHEAD, ARG_AHEAD },
        { ARI_PREF_PRECEDENCE, ARG_PRECEDENCE },
    };
    ULONG i;

    for (i = 0; i < sizeof(one) / sizeof(one[0]); i++)
        if (!args[one[i].arg] && (a->have & one[i].bit) != (b->have & one[i].bit))
            return 1;
    if ((!args[ARG_RATE] && a->rate != b->rate) ||
        (!args[ARG_QUANTUM] && a->quantum_ms != b->quantum_ms) ||
        (!args[ARG_MODE] && a->mode != b->mode) ||
        (!args[ARG_AHEAD] && a->ahead != b->ahead) ||
        (!args[ARG_PRECEDENCE] && a->precedence != b->precedence))
        return 1;
    if (args[ARG_OUTPUT])
        return 0;
    if (a->n_outputs != b->n_outputs)
        return 1;
    for (i = 0; i < a->n_outputs; i++)
        if (strcmp(a->output[i], b->output[i]))
            return 1;
    return 0;
}

/* A prefs file changed: streams' settings apply to streams opened from
 * now on, HOLD, DITHER and RATESNAP at once (unless given on the command line), the
 * rest at the next start. */
static void prefs_changed(LONG *args, int retry)
{
    ULONG i;

    /* On the retry, a file that is still empty is empty. */
    load_prefs(1, !(retry && (prefs_retry & 2)));
    load_prefs(0, !(retry && (prefs_retry & 1)));
    if (retry)
        prefs_retry = 0;
    if (!args[ARG_HOLD])
        server_hold_s = srv.prefs.have & ARI_PREF_HOLD ? srv.prefs.hold_s : 3;
    if (!args[ARG_DITHER])
        for (i = 0; i < srv.n_outputs; i++)
            srv.outputs[i].out->dither = srv.prefs.have & ARI_PREF_DITHER &&
                                         srv.prefs.dither;
    if (!args[ARG_RATESNAP])
        for (i = 0; i < srv.n_outputs; i++)
            ari_output_set_ratesnap(&srv.engine, srv.outputs[i].out,
                                    srv.prefs.have & ARI_PREF_RATESNAP && srv.prefs.ratesnap);
    LOG("settings changed: hold %lu s, dither %lu, ratesnap %lu, %lu stream entries",
        server_hold_s, (ULONG)(srv.prefs.have & ARI_PREF_DITHER && srv.prefs.dither),
        (ULONG)(srv.prefs.have & ARI_PREF_RATESNAP && srv.prefs.ratesnap), srv.prefs.n_streams);
    server_log_apply((const char *)args[ARG_DEBUG], &srv.prefs);
    server_log_hook();
    if (outputs_differ(&srv.prefs, &prefs_shown, args)) {
        if (outputs_differ(&srv.prefs, &prefs_started, args))
            PutStr((STRPTR)"ARI: " PREFS_SETTINGS ": outputs, RATE, QUANTUM, MODE, AHEAD "
                   "and PRECEDENCE change at the next start\n");
        else
            PutStr((STRPTR)"ARI: " PREFS_SETTINGS ": back to the outputs running now\n");
        prefs_shown = srv.prefs;    /* said once per change */
    }
}

/* Watch both prefs files (in ENV:, which may not hold them yet). */
static void prefs_watch(void)
{
    static const char *const path[2] = { PREFS_SETTINGS, PREFS_STREAMS };
    ULONG i;

    BPTR dir;

    prefs_bit = AllocSignal(-1);
    if (prefs_bit < 0)
        return;
    /* A notification on a file in a missing directory may never come. */
    dir = Lock((STRPTR)"ENV:ARI", SHARED_LOCK);
    if (!dir)
        dir = CreateDir((STRPTR)"ENV:ARI");
    if (dir)
        UnLock(dir);
    for (i = 0; i < 2; i++) {
        prefs_nr[i].nr_Name = (STRPTR)path[i];
        prefs_nr[i].nr_Flags = NRF_SEND_SIGNAL;
        prefs_nr[i].nr_stuff.nr_Signal.nr_Task = srv.task;
        prefs_nr[i].nr_stuff.nr_Signal.nr_SignalNum = prefs_bit;
        prefs_watching[i] = StartNotify(&prefs_nr[i]) != 0;
    }
}

static void prefs_unwatch(void)
{
    ULONG i;

    for (i = 0; i < 2; i++)
        if (prefs_watching[i])
            EndNotify(&prefs_nr[i]);
    if (prefs_bit >= 0)
        FreeSignal(prefs_bit);
}

/* The driver for an OUTPUT spec, "name" or "name:args"; *args gets the
 * part after the colon, or NULL. */
static const struct ari_driver_ops *find_driver(const char *spec, const char **args)
{
    static const struct ari_driver_ops *const all[] = {
        &out_paula_ops, &out_null_ops, &out_file_ops, &out_ahi_ops
    };
    ULONG i, n;

    for (n = 0; spec[n] && spec[n] != ':'; n++)
        ;
    *args = spec[n] ? spec + n + 1 : NULL;
    for (i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        if (strlen(all[i]->name) == n && !Strnicmp((STRPTR)spec, (STRPTR)all[i]->name, n))
            return all[i];
    return NULL;
}

/* Lists an output that could not be opened, with the reason, so that
 * AriCtl and the mixer show it (the module report). */
static void list_failed(const char *spec, ULONG state, const char *reason)
{
    struct ari_output_info info;
    ULONG i;

    memset(&info, 0, sizeof(info));
    for (i = 0; i < sizeof(info.reason) - 1 && reason[i]; i++)
        info.reason[i] = reason[i];
    ari_engine_add_output(&srv.engine, spec, state, &info);
    Printf((STRPTR)"ARI: %s output %s: %s\n", (ULONG)spec,
           (ULONG)(state == ARI_ST_REFUSED ? "refused" : "failed"), (ULONG)reason);
    LOG("output %s %s: %s", spec, state == ARI_ST_REFUSED ? "refused" : "failed", reason);
}

/* Open, add and start one output. 0 if it could not be: it is listed as
 * failed or refused, and the server goes on without it. */
static int open_output(const char *spec)
{
    struct server_output *so = &srv.outputs[srv.n_outputs];
    struct ari_output_request req;
    struct ari_output_info info;
    const char *dargs;
    ULONG st;

    if (srv.n_outputs == SERVER_OUTPUTS) {
        list_failed(spec, ARI_ST_FAILED, "too many outputs");
        return 0;
    }
    so->ops = find_driver(spec, &dargs);
    if (!so->ops) {
        list_failed(spec, ARI_ST_FAILED, "unknown output (paula, null, file, ahi:MODEID)");
        return 0;
    }
    if (so->ops == &out_file_ops && !dargs)
        dargs = cfg.file;
    memset(&req, 0, sizeof(req));
    memset(&info, 0, sizeof(info));
    req.version = ARI_DRIVER_VERSION;
    req.size = sizeof(req);
    req.rate = cfg.rate;
    req.quantum_ms = cfg.quantum_ms;
    req.args = dargs;
    req.wake = wake;
    req.wake_data = &srv;
    info.version = ARI_DRIVER_VERSION;
    info.size = sizeof(info);
    st = so->ops->open(&so->drv, &req, &info);
    if (st != ARI_DRV_ACTIVE) {
        so->drv = NULL;
        list_failed(spec, st == ARI_DRV_REFUSED ? ARI_ST_REFUSED : ARI_ST_FAILED,
                    info.reason[0] ? info.reason : "cannot open");
        return 0;
    }
    so->out = ari_engine_add_output(&srv.engine, info.name[0] ? info.name : so->ops->name,
                                    ARI_ST_ACTIVE, &info);
    if (!so->out || so->ops->start(so->drv)) {
        if (so->out)
            ari_engine_set_output_state(&srv.engine, so->out, ARI_ST_FAILED,
                                        "cannot start");
        else
            list_failed(spec, ARI_ST_FAILED, "out of memory");
        so->ops->close(so->drv);
        memset(so, 0, sizeof(*so));
        Printf((STRPTR)"ARI: cannot start the %s output\n", (ULONG)spec);
        LOG("output %s (%s): cannot start: %s", spec, info.name[0] ? info.name : so->ops->name,
            so->out ? "the driver's start failed" : "out of memory");
        return 0;
    }
    srv.n_outputs++;
    so->started = 1;
    so->out->dither = cfg.dither;
    so->out->snap = cfg.snap;
    if (info.layout == ARI_OUT_PAULA14)
        load_calibration(so->out);
    driver_state(&srv, so);
    Printf((STRPTR)"ARI: output %lu, %s, at %lu Hz, %lu-frame quantum\n", so->out->id,
           (ULONG)so->out->name, info.rate, info.quantum);
    LOG("output %lu %s (%s): open, %lu Hz, %lu-frame quantum, latency %lu us, %s", so->out->id,
        so->out->name, spec, info.rate, info.quantum, info.latency_us,
        ari_report_state(so->out->state));
    return 1;
}

int main(void)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda;
    struct MsgPort *tport = NULL;
    struct timerequest *tr = NULL;
    struct ari_out_block blk;
    int rc = RETURN_FAIL, timer_open = 0, timer_out = 0, forced = 0;
    BYTE old_pri = 0, pri_set = 0, wake_bit = -1;
    ULONG i, run_from_ms = 0;

    stack_paint();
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

    load_prefs(0, 0);
    load_prefs(1, 0);
    prefs_started = prefs_shown = srv.prefs;
    if (!apply_settings(args))
        goto done;
    srv.task = FindTask(NULL);
    wake_bit = AllocSignal(-1);
    if (wake_bit < 0) {
        PutStr((STRPTR)"ARI: no free signal\n");
        goto done;
    }
    srv.wake_mask = 1UL << wake_bit;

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
    server_log_apply((const char *)args[ARG_DEBUG], &srv.prefs);
    server_log_hook();
    if (server_log_on) {
        struct DateStamp ds;

        DateStamp(&ds);
        LOG("ARI " ARI_VERSION_STRING " (" ARI_BUILD_DATE ") start at %02lu:%02lu:%02lu; "
            "rate %lu, quantum %lu ms, hold %lu s, mode %lu, ahead %lu, precedence %ld, "
            "dither %lu, ratesnap %lu; outputs from the %s",
            (ULONG)(ds.ds_Minute / 60), (ULONG)(ds.ds_Minute % 60),
            (ULONG)(ds.ds_Tick / TICKS_PER_SECOND), cfg.rate, cfg.quantum_ms, server_hold_s,
            server_paula.mode, server_paula.ahead, server_paula.precedence, (ULONG)cfg.dither,
            (ULONG)cfg.snap, args[ARG_OUTPUT] ? "command line"
                              : srv.prefs.n_outputs ? "Settings file" : "default (paula)");
    }

    /* OUTPUT on the command line, else in the prefs, else Paula. */
    {
        ULONG opened = 0;

        if (args[ARG_OUTPUT]) {
            STRPTR *spec;

            for (spec = (STRPTR *)args[ARG_OUTPUT]; *spec; spec++)
                opened += open_output((const char *)*spec);
        } else if (srv.prefs.n_outputs) {
            for (i = 0; i < srv.prefs.n_outputs; i++)
                opened += open_output(prefs_started.output[i]);
        } else {
            opened = open_output("paula");
        }
        if (!opened) {
            PutStr((STRPTR)"ARI: no output could be opened\n");
            LOG("no output could be opened: quitting");
            goto done;
        }
    }
    prefs_watch();
    old_pri = SetTaskPri(FindTask(NULL), SERVER_PRI);
    srv.pri = SERVER_PRI;
    pri_set = 1;
    Flush(Output());
    srv.last_scan_us = server_now_us();
    run_from_ms = (ULONG)server_uptime_ms();    /* the exit report's run time starts here */

    while (!srv.quit) {
        ULONG sigs, now;
        struct Message *m;
        int behind;

        if (!timer_out) {
            /* The timer paces an output without hardware. One whose
             * hardware wakes the server (Paula while it is held), or one
             * that can lose it and has nothing to play, needs the timer only
             * for the client scan; that output skips ahead over the silence
             * missed meanwhile. */
            ULONG us = 100000;

            for (i = 0; i < srv.n_outputs; i++) {
                struct server_output *so = &srv.outputs[i];
                if ((!so->ops->control || (so->out->state != ARI_ST_ACTIVE && so->streams)) &&
                    so->out->quantum_us / 2 < us)
                    us = so->out->quantum_us / 2;
            }
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = 0;
            tr->tr_time.tv_micro = us;
            SendIO(&tr->tr_node);
            timer_out = 1;
        }
        sigs = Wait((1UL << srv.port->mp_SigBit) | (1UL << srv.reply_port->mp_SigBit) |
                    (1UL << tport->mp_SigBit) | srv.wake_mask | server_extra_sigs |
                    (prefs_bit >= 0 ? 1UL << prefs_bit : 0) | SIGBREAKF_CTRL_C);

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
        count_streams(&srv);        /* streams opened or closed since the last pass */

        behind = 0;
        for (i = 0; i < srv.n_outputs; i++) {
            struct server_output *so = &srv.outputs[i];
            ULONG blocks = 0;

            driver_state(&srv, so);
            while (so->ops->get_block(so->drv, &blk)) {
                blocks++;
                ari_engine_mix(&srv.engine, so->out, &blk);
                so->ops->commit(so->drv);
                server_account_us(&so->busy_ms, &so->busy_us, so->out->last_pass_us);
                so->passes++;
            }
            driver_state(&srv, so);
            /* Hardware outputs only: they have a deadline. More than one
             * block free at a wake, while active since the last one, leaves
             * only the block playing between the output and an underrun. */
            if (so->ops->control && so->started) {
                ULONG u = so->ops->control(so->drv, ARI_DRVC_UNDERRUNS, 0, NULL);
                int active = so->out->state == ARI_ST_ACTIVE;

                if ((active && so->was_active && blocks > 1) || u != so->underruns)
                    behind = 1;
                if (u != so->underruns && server_log_on)
                    server_log_underrun(so->out->id, u, u - so->underruns);
                so->underruns = u;
                so->was_active = active;
            }
        }
        server_log_tick(&srv);          /* after the passes, before anything waits */
        srv.pri = srv.task->tc_Node.ln_Pri;
        if (srv.engine.streams) {
            if (!srv.had_streams) {             /* the first stream opened */
                srv.base = srv.pri;
                srv.shared = 0;
                srv.raised_at = srv.seconds - 1;
                srv.floor = SERVER_PRI + 1;
                srv.trouble_at = srv.seconds;
                srv.decay_secs = PRI_DECAY_SECS;
                srv.decayed_at = 0;
                if (srv.pri < SERVER_PRI + 1) {
                    srv.pri = SERVER_PRI + 1;
                    SetTaskPri(srv.task, srv.pri);
                }
            }
            if (behind) {
                /* Trouble back soon after a step down: the step was too eager
                 * for this load (a copy every few minutes), so wait longer. */
                if (srv.decayed_at && srv.seconds - srv.decayed_at < 5 * PRI_DECAY_SECS &&
                    srv.decay_secs < 16 * PRI_DECAY_SECS)
                    srv.decay_secs *= 2;
                srv.decayed_at = 0;
                srv.trouble_at = srv.seconds;
            }
            adjust_pri(&srv, behind);
            /* A burst (a file copy, say) raised the priority: let it back
             * down a step at a time once things have been calm for a while,
             * but never below one raised to clear a task sharing the CPU. */
            if (srv.pri > srv.floor && srv.seconds - srv.trouble_at >= srv.decay_secs) {
                srv.decayed_at = srv.seconds;
                srv.pri--;
                srv.trouble_at = srv.seconds;
                SetTaskPri(srv.task, srv.pri);
                Printf((STRPTR)"ARI: priority %ld, calm\n", srv.pri);
                LOG("priority %ld, calm", srv.pri);
            }
            srv.had_streams = 1;
        } else if (srv.had_streams) {           /* the last stream closed */
            srv.had_streams = 0;
            srv.pri = srv.base;
            SetTaskPri(srv.task, srv.base);
        }

        now = server_now_us();
        if (now - srv.last_scan_us >= 1000000) {
            srv.last_scan_us += 1000000;
            if (now - srv.last_scan_us >= 1000000)     /* a long stall */
                srv.last_scan_us = now;
            srv.seconds++;
            clients_scan(&srv);
            if (prefs_retry && srv.seconds >= prefs_retry_at)
                prefs_changed(args, 1);
            /* The event log's summary: each output's passes and mixing time
             * over the last five seconds, against the time they played. */
            if (server_log_on && srv.seconds % 5 == 0)
                for (i = 0; i < srv.n_outputs; i++) {
                    struct server_output *so = &srv.outputs[i];
                    ULONG passes = so->passes - so->log_passes, ms = so->busy_ms - so->log_ms;
                    ULONG play_ms = (ULONG)((uint64_t)passes * so->out->quantum_us / 1000);
                    ULONG pct = play_ms ? (ULONG)((uint64_t)ms * 1000 / play_ms) : 0;

                    so->log_passes = so->passes;
                    so->log_ms = so->busy_ms;
                    if (passes || so->streams)
                        LOG("mix: output %lu, %lu passes, %lu ms (%lu.%lu%%), %lu streams, "
                            "degraded %lu, priority %ld", so->out->id, passes, ms, pct / 10,
                            pct % 10, so->streams, (ULONG)so->out->overload.level, srv.pri);
                }
        }
        ari_engine_flush(&srv.engine);

        if (prefs_bit >= 0 && (sigs & (1UL << prefs_bit)))
            prefs_changed(args, 0);
        if (sigs & SIGBREAKF_CTRL_C) {
            if (srv.engine.streams) {
                PutStr((STRPTR)"ARI: streams are open; not quitting "
                       "(AriCtl QUIT FORCE quits anyway)\n");
                LOG("Ctrl-C with streams open: not quitting");
            } else {
                srv.quit = 1;
            }
        }
    }
    forced = srv.engine.streams != NULL;
    rc = RETURN_OK;
    {
        ULONG ms = (ULONG)server_uptime_ms() - run_from_ms, pct, passes, busy_ms;

        server_totals(&srv, &passes, &busy_ms);
        /* x 0.1%, without overflow on long runs */
        pct = !ms ? 0 : busy_ms < 4000000 ? busy_ms * 1000 / ms : busy_ms / (ms / 1000);
        Printf((STRPTR)"ARI: %lu passes in %lu.%lu s, mixing took %lu ms (%lu.%lu%%)\n",
               passes, ms / 1000, ms % 1000 / 100, busy_ms, pct / 10, pct % 10);
        LOG("quit%s: %lu passes in %lu.%lu s, mixing took %lu ms (%lu.%lu%%)",
            forced ? " (forced, streams open)" : "", passes, ms / 1000, ms % 1000 / 100,
            busy_ms, pct / 10, pct % 10);
        Printf((STRPTR)"ARI: stack %lu bytes used at most of %lu\n", server_stack_used(),
               server_stack_size());
        LOG("stack %lu bytes used at most of %lu", server_stack_used(), server_stack_size());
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
    /* Count underruns before stopping any output (stopping one can take
     * long enough for the others to run dry), then stop the hardware while
     * the engine and its outputs are still there. */
    for (i = 0; i < SERVER_OUTPUTS && rc == RETURN_OK; i++) {
        struct server_output *so = &srv.outputs[i];

        if (so->started) {
            ULONG u = 0, m = 0;

            if (so->ops->control) {
                u = so->ops->control(so->drv, ARI_DRVC_UNDERRUNS, 0, NULL);
                m = so->ops->control(so->drv, ARI_DRVC_MISSED, 0, NULL);
                Printf((STRPTR)"ARI: output %lu, %lu underruns, %lu buffers missed\n",
                       so->out->id, u, m);
            }
            LOG("output %lu: %lu underruns, %lu buffers missed, %lu passes, %lu ms mixing",
                so->out->id, u, m, so->passes, so->busy_ms);
        }
    }
    for (i = 0; i < SERVER_OUTPUTS; i++)
        if (srv.outputs[i].started)
            srv.outputs[i].ops->stop(srv.outputs[i].drv);
    /* Only now wait for the event log's last write: the hardware is
     * stopped, so the wait, however long, plays nothing stale. Lines the
     * freeing below would log are lost, which is acceptable. */
    server_log_exit();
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
    for (i = 0; i < SERVER_OUTPUTS; i++)
        if (srv.outputs[i].drv)
            srv.outputs[i].ops->close(srv.outputs[i].drv);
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
    prefs_unwatch();
    if (wake_bit >= 0)
        FreeSignal(wake_bit);
    if (cal_tables[0])
        FreeVec(cal_tables[0]);
    if (cal_tables[1])
        FreeVec(cal_tables[1]);
    if (UtilityBase)
        CloseLibrary(UtilityBase);
    /* Started from a Shell, this is the Shell's own process. */
    if (pri_set)
        SetTaskPri(FindTask(NULL), old_pri);
    FreeArgs(rda);
    return rc;
}
