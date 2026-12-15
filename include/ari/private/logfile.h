/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_PRIVATE_LOGFILE_H
#define ARI_PRIVATE_LOGFILE_H

/*
 * The event log (userdocs/Troubleshooting-and-FAQ.md, "Reporting a
 * problem"), shared by the server and ARI's ahi.device. Not part of the
 * public API.
 *
 * One switch: the server decides whether the log is on (its DEBUG
 * argument, else the Settings file's DEBUG, else ENV:ARIDEBUG) and, while
 * it is, publishes a struct ari_logshare as the public semaphore
 * ARI_LOGFILE_SEM. It holds the ring every line goes into, the clock
 * every line is stamped with (the E-clock, read fresh by each writer,
 * against the server's start, so the lines are in time order whoever
 * wrote them), and the logger: a process of the
 * server's, below every client in priority, which alone writes the file.
 * Nothing else ever does DOS I/O for the log, so ahi.device may log from
 * any task, under a semaphore, or from an interrupt. Writers hold
 * Forbid() for the time it takes to copy one line into the ring; the
 * logger holds it while it takes a chunk of the ring. The logger owns the
 * structure once it runs (server/log.c has the state machine): told to
 * stop, it clears `on` and removes the semaphore under Forbid(), so a
 * writer that found the structure may use it until its Permit().
 *
 * ARIDEBUG's value is the file's path; empty, "1", YES or ON mean the
 * default T:ARI.log; NO, OFF or 0 mean off. The file is capped at
 * ARI_LOGFILE_CAP bytes: a write that would pass it first moves the file
 * to path.old, replacing the last one; writes are whole lines.
 *
 * Static inline, as protocol.h: the including file must have DOSBase and
 * SysBase in scope.
 */

#include <stdarg.h>
#include <string.h>

#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include <ari/core/log.h>

#define ARI_LOGFILE_DEFAULT  "T:ARI.log"
#define ARI_LOGFILE_CAP      (256UL * 1024)
#define ARI_LOGFILE_SEM      "ARI log"
#define ARI_LOGFILE_PATH_MAX 64         /* as a Settings value: ARI_PREFS_SPEC_LEN */
#define ARI_LOG_RING_BYTES   16384
#define ARI_LOGSHARE_VERSION 1

struct ari_logshare {
    struct SignalSemaphore sem;         /* public, ARI_LOGFILE_SEM; the handle */
    char name[12];                      /* its name */
    UWORD version;                      /* ARI_LOGSHARE_VERSION */
    UWORD on;                           /* lines are taken */
    struct Task *logger;                /* the writer; NULL until it runs */
    ULONG logger_sig;                   /* its wake */
    LONG logger_status;                 /* 0 starting, 1 running, -1 could not start */
    /* The clock: ms = base_ms + (E-clock ticks since base_lo) * ms_mult >> 32.
     * The server moves the base on (under Forbid()) long before the
     * 32-bit tick delta could wrap, so a reading is one 32x32 multiply. */
    ULONG base_lo, ms_mult;
    uint64_t base_ms;
    ULONG path_gen;                     /* bumped by the server when it changes path */
    char path[ARI_LOGFILE_PATH_MAX];
    struct ari_log ring;
    char buf[ARI_LOG_RING_BYTES];
};

/* A DEBUG / ARIDEBUG value to a path: 1 if the log is wanted, 0 if not,
 * -1 if the path is too long (size - 1 characters at most). */
static inline int ari_logfile_resolve(const char *value, char *path, ULONG size)
{
    return ari_log_resolve(value, ARI_LOGFILE_DEFAULT, path, size);
}

/* ENV:ARIDEBUG, as above; *set says whether the variable exists. */
static inline int ari_logfile_env(char *path, ULONG size, int *set)
{
    char value[256];

    *set = GetVar((STRPTR)"ARIDEBUG", (STRPTR)value, sizeof(value), GVF_GLOBAL_ONLY) >= 0;
    return *set ? ari_logfile_resolve(value, path, size) : 0;
}

/* The shared structure, if the server has one up. Under Forbid(). */
static inline struct ari_logshare *ari_logshare_find(void)
{
    struct ari_logshare *s = (struct ari_logshare *)FindSemaphore((STRPTR)ARI_LOGFILE_SEM);

    return s && s->version == ARI_LOGSHARE_VERSION && s->on ? s : NULL;
}

/* Milliseconds since the server's start (64-bit, so it does not wrap),
 * from the E-clock ticks since the base. The caller has TimerBase (0 if
 * it has none: no clock). */
static inline uint64_t ari_logshare_now_ms(const struct ari_logshare *s)
{
    struct EClockVal ev;

    if (!TimerBase)
        return 0;
    ReadEClock(&ev);
    return s->base_ms + (((uint64_t)(ev.ev_lo - s->base_lo) * s->ms_mult) >> 32);
}

/* One line into the shared ring, after a prefix (NULL for none), from
 * anywhere; nothing but the lookup if the log is off, and nothing without
 * a timer for the clock. The text is made before Forbid() and copied
 * under it. */
static inline void ari_logshare_vlinep(const char *prefix, const char *fmt, va_list ap)
{
    struct ari_logshare *s;
    char text[ARI_LOG_LINE_MAX];
    ULONG n;

    if (!TimerBase)
        return;
    Forbid();
    s = ari_logshare_find();
    Permit();
    if (!s)
        return;
    n = ari_log_text(text, prefix, fmt, ap);
    Forbid();
    s = ari_logshare_find();            /* again: it may have gone meanwhile */
    if (s) {
        ari_log_put(&s->ring, ari_logshare_now_ms(s), text, n);
        if (s->logger_status == 1)
            Signal(s->logger, s->logger_sig);
    }
    Permit();
}

static inline void ari_logshare_line(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    ari_logshare_vlinep(NULL, fmt, ap);
    va_end(ap);
}

#endif /* ARI_PRIVATE_LOGFILE_H */
