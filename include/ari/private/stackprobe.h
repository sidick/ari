/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_PRIVATE_STACKPROBE_H
#define ARI_PRIVATE_STACKPROBE_H

/*
 * Stack measurement for the probe build only (cmake -DARI_STACKPROBE=ON;
 * scripts/stacktest; docs/stack.md). Not part of any shipped binary: without
 * ARI_STACKPROBE everything here is empty.
 *
 * stackprobe_paint() fills the task's unused stack, from a little below
 * the caller down to tc_SPLower, with a pattern; stackprobe_report() finds
 * the lowest word the pattern is gone from, and appends one line,
 * "WHO WHAT USED SIZE BELOW", to T:stackprobe.txt: USED is from tc_SPUpper,
 * so it includes whatever the caller already had on the stack; SIZE is
 * the task's whole stack; BELOW is the part under the point of the paint,
 * what the code between the two calls used itself. STACKPROBE(who, what,
 * statements) does both around the statements, so a library or device
 * call made on the caller's stack is measured from the program that makes
 * it, and BELOW is that call's own need.
 *
 * The including file must have SysBase and DOSBase in scope.
 */

#ifdef ARI_STACKPROBE

#include <exec/tasks.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>

#define STACKPROBE_PATTERN 0x5ac3a55aUL
#define STACKPROBE_FILE    "T:stackprobe.txt"

static inline ULONG *stackprobe_sp(void)
{
    ULONG *sp;

    __asm__ volatile("move.l %%sp,%0" : "=r"(sp));
    return sp;
}

static ULONG *stackprobe_from;      /* where the last paint began */

static void stackprobe_paint(void)
{
    struct Task *t = FindTask(NULL);
    ULONG *lo = (ULONG *)t->tc_SPLower, *p = stackprobe_sp() - 16;

    stackprobe_from = p;
    while (p > lo)
        *--p = STACKPROBE_PATTERN;
}

static char *stackprobe_num(char *p, ULONG v)
{
    char tmp[12];
    int n = 0;

    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        *p++ = tmp[--n];
    return p;
}

static char *stackprobe_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static void stackprobe_report(const char *who, const char *what)
{
    struct Task *t = FindTask(NULL);
    ULONG *lo = (ULONG *)t->tc_SPLower, *hi = (ULONG *)t->tc_SPUpper, *p = lo;
    char line[128], *e = line;
    BPTR fh;

    while (p < hi && *p == STACKPROBE_PATTERN)
        p++;
    e = stackprobe_str(e, who);
    *e++ = ' ';
    e = stackprobe_str(e, what);
    *e++ = ' ';
    e = stackprobe_num(e, (ULONG)((UBYTE *)hi - (UBYTE *)p));
    *e++ = ' ';
    e = stackprobe_num(e, (ULONG)((UBYTE *)hi - (UBYTE *)lo));
    *e++ = ' ';
    e = stackprobe_num(e, p < stackprobe_from ? (ULONG)((UBYTE *)stackprobe_from - (UBYTE *)p) : 0);
    if (p == lo)                        /* the pattern is gone from the very bottom */
        e = stackprobe_str(e, " OVERFLOW");
    *e++ = '\n';
    fh = Open((STRPTR)STACKPROBE_FILE, MODE_READWRITE);
    if (fh) {
        Seek(fh, 0, OFFSET_END);
        Write(fh, line, (LONG)(e - line));
        Close(fh);
    }
}

#define STACKPROBE(who, what, ...) \
    do { stackprobe_paint(); __VA_ARGS__; stackprobe_report(who, what); } while (0)

#else

#define stackprobe_paint()          ((void)0)
#define stackprobe_report(who, what) ((void)0)
#define STACKPROBE(who, what, ...)  do { __VA_ARGS__; } while (0)

#endif

#endif
