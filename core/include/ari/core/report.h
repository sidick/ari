/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_REPORT_H
#define ARI_CORE_REPORT_H

/*
 * The text of `AriCtl REPORT` (userdocs/Shell-Commands.md): the tool
 * gathers the facts from exec, dos and the server and this module puts
 * them into lines, one call to the sink per line, so that the wording is
 * tested on the host. Nothing here calls the OS or allocates.
 */

#include <stdint.h>

#include <ari/core/names.h>

struct ari_report_sink {
    void (*line)(void *ctx, const char *text);
    void *ctx;
};

/* A formatted line to the sink (ari_format()'s conversions). */
void ari_report_emit(const struct ari_report_sink *k, const char *fmt, ...);

/* exec's AttnFlags, as this module names them. */
#define ARI_ATTN_68010  (1u << 0)
#define ARI_ATTN_68020  (1u << 1)
#define ARI_ATTN_68030  (1u << 2)
#define ARI_ATTN_68040  (1u << 3)
#define ARI_ATTN_68881  (1u << 4)
#define ARI_ATTN_68882  (1u << 5)
#define ARI_ATTN_FPU40  (1u << 6)
#define ARI_ATTN_68060  (1u << 7)

const char *ari_report_cpu(uint32_t attn);      /* "68030" */
const char *ari_report_fpu(uint32_t attn);      /* "68882", "none" */

struct ari_report_system {
    const char *version, *build;                /* ARI's, e.g. "0.9.0", "15.12.2026" */
    uint32_t exec_ver, exec_rev, gfx_ver, gfx_rev;
    uint32_t attn;
    uint32_t chip_free, chip_total, fast_free, fast_total;  /* bytes */
    const char *debug;                          /* ENV:ARIDEBUG's value; NULL if unset */
    const char *debug_note;                     /* e.g. "too long: ignored"; NULL if none */
    const char *log;                            /* the server's event log file; NULL if off */
};
void ari_report_system(const struct ari_report_sink *k, const struct ari_report_system *s);

/* A settings file: a title line, then its lines with comments ('#'
 * outside double quotes, as prefs.c reads them) and blank lines left out,
 * indented. text NULL: the file is missing. truncated: text is the first
 * len bytes of a longer file; the last, partial line is left out and a
 * marker says so. */
void ari_report_file(const struct ari_report_sink *k, const char *title, const char *text,
                     uint32_t len, int truncated);

/* A counter the server does not have (an output with no hardware count,
 * or a server before version 2): printed as "n/a". */
#define ARI_REPORT_NA 0xffffffffu

/* The server's objects. Names are as ari.library gives them. */
struct ari_report_output {
    uint32_t id, state, rate, quantum, latency_us, gain, mute, degraded;
    uint32_t underruns, missed, passes, mix_ms;
    uint32_t is_default;
    const char *name, *reason;
};
void ari_report_output(const struct ari_report_sink *k, const struct ari_report_output *o);

struct ari_report_stream {
    uint32_t id, format, rate, state, gain, mute, underruns, latency_us, buffer_ms;
    int32_t pan, priority;
    const char *name, *owner;
};
void ari_report_stream(const struct ari_report_sink *k, const struct ari_report_stream *s);

/* The server, when there is none. */
void ari_report_no_server(const struct ari_report_sink *k, const char *why);

/* The server when it runs: its uptime in seconds and its stack, the size
 * and the most of it used so far; ARI_REPORT_NA for both when the server
 * is older than the tags (they are left out). */
void ari_report_server(const struct ari_report_sink *k, uint32_t uptime_s, uint32_t stack_size,
                       uint32_t stack_used);

/* A line for an installed file: its $VER text, or that it is missing. */
void ari_report_installed(const struct ari_report_sink *k, const char *path, const char *ver);

/* The "$VER: ..." text in buf (a file's bytes), without the "$VER: ", up
 * to a 0 or a newline. Returns its length once that end is in buf, else 0
 * with *tag_at the offset of a "$VER" that buf cuts short (so the caller
 * carries that part over to the next piece), or len if there is none. */
uint32_t ari_report_find_ver(const char *buf, uint32_t len, char *out, uint32_t outsize,
                             uint32_t *tag_at);

#endif
