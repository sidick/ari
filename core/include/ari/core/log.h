/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_LOG_H
#define ARI_CORE_LOG_H

/*
 * The event log's ring (userdocs/Troubleshooting-and-FAQ.md, "Reporting a
 * problem"): a bounded buffer of text lines in memory the caller supplies
 * once, so that logging never allocates. A line that does not fit pushes
 * the oldest lines out, and the next line written says how many went. The
 * shell drains it to a file with read_span/consume when it has time; this
 * module does no I/O and keeps no time of its own.
 *
 * Each line is "ssssss.mmm text\n": the time in seconds with three
 * decimals, from the caller's clock in milliseconds (64-bit, so a long
 * run never wraps). Lines longer than ARI_LOG_LINE_MAX bytes are cut.
 */

#include <stdarg.h>
#include <stdint.h>

#define ARI_LOG_LINE_MAX 200

struct ari_log {
    char *buf;
    uint32_t size;              /* bytes in buf */
    uint32_t head;              /* next byte written, < size */
    uint32_t tail;              /* next byte read, < size */
    uint32_t fill;              /* bytes held */
    uint32_t dropped;           /* lines pushed out since the last line said so */
    uint32_t lines;             /* lines written in all */
};

void ari_log_init(struct ari_log *l, char *buf, uint32_t size);

/* Append one line (the "\n" is added), formatted as ari_format(), after
 * the prefix if there is one (NULL for none). */
void ari_log_line(struct ari_log *l, uint64_t t_ms, const char *fmt, ...);
void ari_log_vline(struct ari_log *l, uint64_t t_ms, const char *fmt, va_list ap);
void ari_log_vlinep(struct ari_log *l, uint64_t t_ms, const char *prefix, const char *fmt,
                    va_list ap);
/* The same in two steps, so a writer that must hold a lock while it
 * touches the ring can format before taking it: the text (prefix and
 * formatted message, cut to a line) into buf of ARI_LOG_LINE_MAX bytes,
 * then the line (stamp, drop marker, text, newline) into the ring. */
uint32_t ari_log_text(char *buf, const char *prefix, const char *fmt, va_list ap);
void ari_log_put(struct ari_log *l, uint64_t t_ms, const char *text, uint32_t n);
/* (put() replaces control characters in the text, bytes below 0x20 and
 * 0x7f, with '?', so a client's string cannot forge a line.) */

/* The switch's value (a DEBUG setting or ENV:ARIDEBUG): 1 and the path if
 * the log is wanted (empty, "1", YES or ON mean default_path), 0 if not
 * (NO, OFF, "0"), -1 if the path does not fit size - 1 characters. */
int ari_log_resolve(const char *value, const char *default_path, char *path, uint32_t size);
/* (Words are compared with ari_prefs_same_name(): ASCII letters fold,
 * nothing else does.) */

/* Reading out, oldest first: the longest run that does not wrap, then
 * what was taken. */
uint32_t ari_log_fill(const struct ari_log *l);
uint32_t ari_log_read_span(const struct ari_log *l, const char **ptr);
void ari_log_consume(struct ari_log *l, uint32_t bytes);
/* Everything held, up to max bytes of whole lines, into dst (contiguous,
 * across the wrap), consumed. Returns the bytes copied. */
uint32_t ari_log_read(struct ari_log *l, char *dst, uint32_t max);

#endif
