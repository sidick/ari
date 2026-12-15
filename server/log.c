/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The event log (server.h; include/ari/private/logfile.h for the shared
 * structure). The server's lines go into the ring under Forbid(), the
 * text made beforehand; the engine's events are queued raw from the hook
 * and put into words after the pass (server_log_tick). The logger
 * process, below every client, is the only thing that writes the file.
 *
 * Lifetime: the rule is that the server task never waits on the logger
 * except at its own exit, and that one file never has two writers.
 *
 *   Structure states (struct ari_logshare, one per logger process):
 *     STARTING  logger_status 0, on 1. The server made it and started the
 *               process; the server logs into the ring meanwhile.
 *     RUNNING   logger_status 1, on 1. The logger has its buffer and
 *               signal; it drains the ring to the file. It publishes the
 *               semaphore once no other "ARI log" exists (an earlier
 *               logger still finishing), waiting for that in its own
 *               process, so ahi.device always finds the live one.
 *     STOPPING  on 0. The server has let go (share == NULL): no line is
 *               added from here on. The logger drains the last lines,
 *               removes its semaphore, frees the structure and ends.
 *     FAILED    logger_status -1. The logger could not start and ended.
 *   Who frees: the logger, in STOPPING. In FAILED, whoever finds the
 *   other side done, under Forbid(): the server when it sees the status
 *   (log_down or server_log_tick, on still 1), the logger when it fails
 *   after the server has let go (on 0). Each process's last act, under
 *   Forbid() to its end, is loggers_alive--.
 *   A path change is not a stop: the server rewrites path and bumps
 *   path_gen under Forbid(); the logger drains to the old file first, then
 *   takes the new path. One writer, ever: a logger writes nothing until
 *   it holds the one semaphore, and a STOPPING one keeps it until its
 *   last write is done, so a logger started while another is STARTING
 *   or STOPPING (an off and on in quick succession) only queues behind
 *   it; log_up() need not refuse.
 *   Exit: the loggers run this program's code, so server_log_exit() waits
 *   for loggers_alive to reach 0. It cannot be bounded safely (code freed
 *   under a running process is never safe), so after a few seconds it
 *   says what it is waiting for and keeps waiting; the logger runs with
 *   pr_WindowPtr -1, so no requester can hold it. */

#include <stdarg.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <clib/alib_protos.h>

#include <ari/core/names.h>
#include <ari/private/logfile.h>
#include <ari/private/stackprobe.h>

#include "server.h"

_Static_assert(ARI_LOGFILE_PATH_MAX == ARI_PREFS_SPEC_LEN, "a DEBUG path is a Settings value");

#define LOGGER_PRI   -5         /* below the clients at 0 */
#define LOGGER_STACK 8192
#define BATCH_TICKS  25         /* half a second: lines close together go in one write */
#define CHUNK        512        /* bytes taken from the ring per Forbid() */
#define EVENTS       64         /* raw events queued from a pass */
#define ERRORS_A_SEC 3          /* client errors logged per second */
#define EXIT_SAY_TICKS 250      /* 5 s before the exit wait says what it waits for */

UBYTE server_log_on;

static void errors_flush(void);
static void streams_flush(void);
static void underruns_flush(void);

static struct ari_logshare *share;      /* ours while server_log_on */
static struct ari_logshare *starting;   /* for the logger being created to pick up */
static ULONG loggers_alive;             /* processes running this code */
static int env_read, env_on;            /* ENV:ARIDEBUG, read once at start */
static char env_path[ARI_LOGFILE_PATH_MAX];
static struct { uint32_t type, id, event; } events[EVENTS];
static ULONG n_events, lost_events;

/* ---- the logger process ------------------------------------------------- */

/* Append whole lines to the file, rotating it at the cap first. */
static void logfile_write(const char *path, const char *data, ULONG len)
{
    BPTR fh = Open((STRPTR)path, MODE_READWRITE);

    if (!fh)
        return;
    Seek(fh, 0, OFFSET_END);
    if ((ULONG)Seek(fh, 0, OFFSET_CURRENT) + len > ARI_LOGFILE_CAP) {
        char old[ARI_LOGFILE_PATH_MAX + 4];

        Close(fh);
        strcpy(old, path);
        strcat(old, ".old");
        DeleteFile((STRPTR)old);
        Rename((STRPTR)path, (STRPTR)old);
        fh = Open((STRPTR)path, MODE_NEWFILE);
        if (!fh)
            return;
    }
    Write(fh, (APTR)data, (LONG)len);
    Close(fh);
}

/* The ring's lines into buf, a bounded chunk per Forbid(). */
static ULONG take(struct ari_logshare *s, char *buf)
{
    ULONG n = 0, got;

    do {
        Forbid();
        got = ari_log_read(&s->ring, buf + n, ARI_LOG_RING_BYTES - n < CHUNK
                                               ? ARI_LOG_RING_BYTES - n : CHUNK);
        Permit();
        n += got;
    } while (got && n < ARI_LOG_RING_BYTES);
    return n;
}

/* Everything in the ring to the file; then the path the server may have
 * changed meanwhile is taken for the lines after. */
static void drain(struct ari_logshare *s, char *buf, char *path, ULONG *gen)
{
    ULONG n;

    while ((n = take(s, buf)) != 0)
        logfile_write(path, buf, n);
    Forbid();
    if (s->path_gen != *gen) {
        *gen = s->path_gen;
        strcpy(path, s->path);
    }
    Permit();
}

static void logger_main(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct ari_logshare *s = starting ? starting : me->pr_Task.tc_UserData;

    starting = NULL;
    char *buf = AllocVec(ARI_LOG_RING_BYTES, MEMF_ANY);
    char path[ARI_LOGFILE_PATH_MAX];
    BYTE bit = AllocSignal(-1);
    ULONG sigs = 0, gen;
    int published = 0;

    stackprobe_paint();
    me->pr_WindowPtr = (APTR)-1;        /* no requester may hold this process */
    if (!buf || bit < 0) {
        if (buf)
            FreeVec(buf);
        if (bit >= 0)
            FreeSignal(bit);
        Forbid();                       /* to the end of the process: FAILED */
        s->logger_status = -1;
        if (!s->on)                     /* the server has let go: ours to free */
            FreeVec(s);
        loggers_alive--;
        return;
    }
    Forbid();
    s->logger = &me->pr_Task;
    s->logger_sig = 1UL << bit;
    s->logger_status = 1;               /* RUNNING */
    gen = s->path_gen;
    strcpy(path, s->path);
    Permit();
    for (;;) {
        /* One live "ARI log", and one writer: nothing is written until an
         * earlier logger has removed its semaphore (its last write done). */
        if (!published) {
            Forbid();
            if (!FindSemaphore((STRPTR)ARI_LOGFILE_SEM)) {
                AddSemaphore(&s->sem);
                published = 1;
            }
            Permit();
            if (!published) {
                Delay(5);
                continue;
            }
        }
        drain(s, buf, path, &gen);
        if (!s->on || (sigs & SIGBREAKF_CTRL_C))
            break;                      /* STOPPING: the ring was just drained */
        sigs = Wait(s->logger_sig | SIGBREAKF_CTRL_C);
        if (!(sigs & SIGBREAKF_CTRL_C))
            Delay(BATCH_TICKS);
    }
    /* Lines that came in between the drain and the stop. */
    drain(s, buf, path, &gen);
    Forbid();
    if (published)
        RemSemaphore(&s->sem);
    Permit();
    FreeSignal(bit);
    FreeVec(buf);
    stackprobe_report("ARI-log", "process");
    Forbid();                           /* to the end of the process */
    FreeVec(s);
    loggers_alive--;
}

/* ---- on and off --------------------------------------------------------- */

/* Let go of the structure: STOPPING, or freed if the logger FAILED. */
static void log_down(void)
{
    struct ari_logshare *s = share;

    if (!s)
        return;
    share = NULL;
    server_log_on = 0;
    n_events = lost_events = 0;         /* nothing stale when it comes back on */
    Forbid();
    s->on = 0;
    if (s->logger_status == 1)
        Signal(s->logger, SIGBREAKF_CTRL_C);
    else if (s->logger_status < 0)
        FreeVec(s);
    /* STARTING: it sees on == 0 as soon as it runs, and takes s down. */
    Permit();
    server_log_hook();                  /* the engine's hook goes with the log */
}

static int log_up(const char *path)
{
    struct Process *p;
    BPTR dir = ((struct Process *)FindTask(NULL))->pr_CurrentDir;

    share = AllocVec(sizeof(*share), MEMF_PUBLIC | MEMF_CLEAR);
    if (!share)
        return 0;
    strcpy(share->name, ARI_LOGFILE_SEM);
    share->sem.ss_Link.ln_Name = share->name;
    share->version = ARI_LOGSHARE_VERSION;
    strcpy(share->path, path);
    ari_log_init(&share->ring, share->buf, sizeof(share->buf));
    share->base_ms = server_uptime_at(&share->base_lo);
    share->ms_mult = (ULONG)((1000ULL << 32) / server_eclock_freq());
    share->on = 1;                      /* STARTING */
    n_events = lost_events = 0;
    /* The logger resolves a relative path against the server's directory. */
    dir = dir ? DupLock(dir) : 0;
    loggers_alive++;
    /* The new process gets its structure from `starting` (set before it
     * exists) and tc_UserData (stored before it can run, under Forbid()). */
    starting = share;
    Forbid();
    p = CreateNewProcTags(NP_Entry, (ULONG)logger_main, NP_Name, (ULONG)"ARI log",
                          NP_Priority, LOGGER_PRI, NP_StackSize, LOGGER_STACK,
                          dir ? NP_CurrentDir : TAG_IGNORE, (ULONG)dir, TAG_DONE);
    if (p)
        p->pr_Task.tc_UserData = share;
    Permit();
    if (!p) {
        starting = NULL;
        loggers_alive--;
        if (dir)
            UnLock(dir);
        FreeVec(share);
        share = NULL;
        return 0;
    }
    server_log_on = 1;
    return 1;
}

void server_log_apply(const char *arg, const struct ari_prefs *p)
{
    char path[ARI_LOGFILE_PATH_MAX];
    int on, set;
    const char *from = arg ? "DEBUG" : p->have & ARI_PREF_DEBUG ? PREFS_SETTINGS : "ENV:ARIDEBUG";

    if (!env_read) {                    /* once: a later change needs a restart */
        env_on = ari_logfile_env(env_path, sizeof(env_path), &set);
        env_read = 1;
    }
    if (arg) {
        on = ari_logfile_resolve(arg, path, sizeof(path));
    } else if (p->have & ARI_PREF_DEBUG) {
        on = ari_logfile_resolve(p->debug, path, sizeof(path));
    } else {
        on = env_on;
        strcpy(path, env_path);
    }
    if (on < 0) {
        Printf((STRPTR)"ARI: %s: the log file's path is longer than %ld characters; "
               "the event log is off\n", (ULONG)from, (LONG)(ARI_LOGFILE_PATH_MAX - 1));
        on = 0;
    }
    if (on && server_log_on) {
        if (!strcmp(path, share->path))
            return;                             /* as it is */
        /* A new file: the logger finishes the old one first, then follows. */
        LOG("event log continues in %s", path);
        Forbid();
        strcpy(share->path, path);
        share->path_gen++;
        Permit();
        Printf((STRPTR)"ARI: event log to %s\n", (ULONG)path);
        return;
    }
    if (server_log_on) {
        LOG("event log off");
        log_down();
        return;
    }
    if (!on)
        return;
    if (!log_up(path))
        PutStr((STRPTR)"ARI: cannot start the event log\n");
    else
        Printf((STRPTR)"ARI: event log to %s\n", (ULONG)path);
}

/* At exit: the loggers run this program's code, so it waits for them (see
 * the rule at the top). */
void server_log_exit(void)
{
    ULONG ticks = 0;

    log_down();
    while (loggers_alive) {
        Delay(1);
        if (++ticks == EXIT_SAY_TICKS)
            PutStr((STRPTR)"ARI: waiting for the event log's last write to finish\n");
    }
}

/* ---- lines --------------------------------------------------------------- */

void server_log_line(const char *fmt, ...)
{
    char text[ARI_LOG_LINE_MAX];
    va_list ap;
    ULONG n;

    if (!share)
        return;
    va_start(ap, fmt);
    n = ari_log_text(text, NULL, fmt, ap);
    va_end(ap);
    Forbid();
    ari_log_put(&share->ring, ari_logshare_now_ms(share), text, n);
    if (share->logger_status == 1)
        Signal(share->logger, share->logger_sig);
    Permit();
}

/* Sets, one (object, attribute) per slot: the first in a second is logged
 * at once; the rest of a run (a slider) only update the slot, and the
 * last value is logged on the first tick of the next second. No object
 * has ID ~0, so an unused slot matches nothing. */
static struct {
    ULONG id, tag, sec;
    UBYTE pending;
    char what[48], by[32];
} sets[8] = {
    { ~0UL, 0, 0, 0, "", "" }, { ~0UL, 0, 0, 0, "", "" }, { ~0UL, 0, 0, 0, "", "" },
    { ~0UL, 0, 0, 0, "", "" }, { ~0UL, 0, 0, 0, "", "" }, { ~0UL, 0, 0, 0, "", "" },
    { ~0UL, 0, 0, 0, "", "" }, { ~0UL, 0, 0, 0, "", "" }
};
static ULONG sets_next;

void server_log_set(ULONG id, ULONG tag, const char *what, const char *by)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < 8; i++)
        if (sets[i].id == id && sets[i].tag == tag)
            break;
    if (i < 8 && sets[i].sec == sec) {          /* a run: keep the latest */
        strncpy(sets[i].what, what, sizeof(sets[i].what) - 1);
        strncpy(sets[i].by, by ? by : "", sizeof(sets[i].by) - 1);
        sets[i].pending = 1;
        return;
    }
    if (i == 8) {
        i = sets_next;
        sets_next = (sets_next + 1) % 8;
        if (sets[i].pending)                    /* another object's last value: out now */
            LOG("set object %lu %s by \"%s\" (last of a run)", sets[i].id, sets[i].what,
                sets[i].by);
    } else if (sets[i].pending) {
        LOG("set object %lu %s by \"%s\" (last of a run)", sets[i].id, sets[i].what, sets[i].by);
    }
    sets[i].id = id;
    sets[i].tag = tag;
    sets[i].sec = sec;
    sets[i].pending = 0;
    LOG("set object %lu %s by \"%s\"", id, what, by);
}

/* The last values of runs whose second has passed. */
static void sets_flush(void)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < 8; i++)
        if (sets[i].pending && sets[i].sec != sec) {
            sets[i].pending = 0;
            LOG("set object %lu %s by \"%s\" (last of a run)", sets[i].id, sets[i].what,
                sets[i].by);
        }
}

static ULONG err_sec, err_count;

/* The count of a second's errors over the budget, once that second is over. */
static void errors_flush(void)
{
    ULONG now = (ULONG)(server_uptime_ms() / 1000);

    if (now != err_sec) {
        if (err_count > ERRORS_A_SEC)
            LOG("(%lu similar errors in that second not logged)", err_count - ERRORS_A_SEC);
        err_sec = now;
        err_count = 0;
    }
}

int server_log_error_ok(void)
{
    errors_flush();
    return ++err_count <= ERRORS_A_SEC;
}

/* Hardware underruns, per output: the first in a second at once, the
 * rest as a count on the tick after. */
static struct { ULONG id, sec, more; } urs[SERVER_OUTPUTS];

void server_log_underrun(ULONG id, ULONG total, ULONG more)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < SERVER_OUTPUTS && urs[i].id && urs[i].id != id; i++)
        ;
    if (i == SERVER_OUTPUTS)
        return;
    if (!urs[i].id || urs[i].sec != sec) {
        if (urs[i].id && urs[i].more)
            LOG("output %lu: %lu more underruns in that second", id, urs[i].more);
        urs[i].id = id;
        urs[i].sec = sec;
        urs[i].more = 0;
        LOG("output %lu: underrun (%lu in all)", id, total);
    } else {
        urs[i].more += more;
    }
}

static void underruns_flush(void)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < SERVER_OUTPUTS; i++)
        if (urs[i].id && urs[i].more && urs[i].sec != sec) {
            LOG("output %lu: %lu more underruns in that second", urs[i].id, urs[i].more);
            urs[i].more = 0;
        }
}

/* State changes per stream: the first in a second at once, the rest as
 * a count on the tick after; eight streams at a time. */
static struct { ULONG id, sec, more; } sts[8];
static ULONG sts_next;

static int stream_state_ok(ULONG id)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < 8 && sts[i].id != id; i++)
        ;
    if (i == 8) {
        i = sts_next;
        sts_next = (sts_next + 1) % 8;
        if (sts[i].id && sts[i].more)
            LOG("stream %lu: %lu more state changes in that second", sts[i].id, sts[i].more);
        sts[i].id = id;
        sts[i].sec = sec;
        sts[i].more = 0;
        return 1;
    }
    if (sts[i].sec != sec) {
        if (sts[i].more)
            LOG("stream %lu: %lu more state changes in that second", id, sts[i].more);
        sts[i].sec = sec;
        sts[i].more = 0;
        return 1;
    }
    sts[i].more++;
    return 0;
}

static void streams_flush(void)
{
    ULONG sec = (ULONG)(server_uptime_ms() / 1000), i;

    for (i = 0; i < 8; i++)
        if (sts[i].id && sts[i].more && sts[i].sec != sec) {
            LOG("stream %lu: %lu more state changes in that second", sts[i].id, sts[i].more);
            sts[i].more = 0;
        }
}

const char *server_log_errname(LONG err)
{
    static const char *const names[] = {
        "ok", "NOSERVER", "NOMEM", "BADTAG", "FORMAT", "NOOBJECT", "READONLY", "BUSY",
        "NOSIGNAL", "CLOSED", "VERSION", "NOOUTPUT", "BREAK"
    };

    if (err < 0)
        err = -err;
    return err < (LONG)(sizeof(names) / sizeof(names[0])) ? names[err] : "?";
}

/* The engine's hook: inside the mix pass when the event comes from one,
 * so only the raw event is kept. State changes only: adds, removes and
 * changes are logged where they happen, with more detail. The queue needs
 * no lock: every ari_engine_post() comes from the server task (the main
 * loop's passes, proto_handle, clients_scan and send_quit all run on it;
 * drivers only Signal() it), and the queue is emptied there too. */
void server_log_event(void *ctx, uint32_t type, uint32_t id, uint32_t event)
{
    (void)ctx;
    if (event != ARI_EV_STATE)
        return;
    if (n_events == EVENTS) {
        lost_events++;
        return;
    }
    events[n_events].type = type;
    events[n_events].id = id;
    events[n_events].event = event;
    n_events++;
}

/* Between passes: a logger that could not start, the last values of
 * runs of sets, and the queued events in words (the object's state as it
 * is now, which is the state the pass left it in). */
void server_log_tick(struct server *s)
{
    ULONG i;

    if (!share)
        return;
    if (share->logger_status < 0) {
        PutStr((STRPTR)"ARI: the event log's process could not start (no memory or "
               "signal); the log is off\n");
        log_down();                     /* FAILED: frees it */
        return;
    }
    /* The clock's base moves on well before the tick delta could wrap
     * (2^31 ticks is about 50 minutes). */
    {
        ULONG lo;
        uint64_t ms = server_uptime_at(&lo);

        if (lo - share->base_lo > 0x80000000UL) {
            Forbid();
            share->base_ms = ms;
            share->base_lo = lo;
            Permit();
        }
    }
    sets_flush();
    errors_flush();
    streams_flush();
    underruns_flush();
    if (!n_events)
        return;
    for (i = 0; i < n_events; i++) {
        uint32_t id = events[i].id, state = 0, n = 0;

        if (ari_engine_get(&s->engine, id, ARI_A_STATE, &state) != ARI_E_OK) {
            LOG("object %lu: state changed, then it was closed", (ULONG)id);
            continue;
        }
        if (events[i].type == ARI_OBJ_OUTPUT) {
            const char *reason = ari_engine_get_string(&s->engine, id, ARI_A_REASON);

            ari_engine_get(&s->engine, id, ARI_A_DEGRADED, &n);
            LOG("output %lu %s: %s%s%s%s, degraded %lu", (ULONG)id,
                ari_engine_get_string(&s->engine, id, ARI_A_NAME), ari_report_state(state),
                reason && reason[0] ? " (" : "", reason && reason[0] ? reason : "",
                reason && reason[0] ? ")" : "", (ULONG)n);
        } else {
            if (!stream_state_ok(id))
                continue;
            ari_engine_get(&s->engine, id, ARI_A_UNDERRUNS, &n);
            if (state == ARI_ST_UNDERRUN)
                LOG("stream %lu: underrun (%lu in all)", (ULONG)id, (ULONG)n);
            else
                LOG("stream %lu: %s", (ULONG)id, ari_report_state(state));
        }
    }
    if (lost_events)
        LOG("%lu more state changes in that pass were not kept", lost_events);
    n_events = lost_events = 0;
}
