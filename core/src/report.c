/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/engine.h>
#include <ari/core/fmt.h>
#include <ari/core/names.h>
#include <ari/core/prefs.h>
#include <ari/core/report.h>

#define LINE 240

void ari_report_emit(const struct ari_report_sink *k, const char *fmt, ...)
{
    char line[LINE];
    va_list ap;

    va_start(ap, fmt);
    ari_vformat(line, sizeof(line), fmt, ap);
    va_end(ap);
    k->line(k->ctx, line);
}

const char *ari_report_cpu(uint32_t attn)
{
    if (attn & ARI_ATTN_68060)
        return "68060";
    if (attn & ARI_ATTN_68040)
        return "68040";
    if (attn & ARI_ATTN_68030)
        return "68030";
    if (attn & ARI_ATTN_68020)
        return "68020";
    if (attn & ARI_ATTN_68010)
        return "68010";
    return "68000";
}

const char *ari_report_fpu(uint32_t attn)
{
    if (attn & ARI_ATTN_FPU40)
        return attn & ARI_ATTN_68060 ? "68060" : "68040";
    if (attn & ARI_ATTN_68882)
        return "68882";
    if (attn & ARI_ATTN_68881)
        return "68881";
    return "none";
}

static unsigned long kb(uint32_t bytes)
{
    return (bytes + 512) / 1024;
}

void ari_report_system(const struct ari_report_sink *k, const struct ari_report_system *s)
{
    ari_report_emit(k, "ARI %s (%s)", s->version, s->build);
    ari_report_emit(k, "exec.library %lu.%lu, graphics.library %lu.%lu",
                    (unsigned long)s->exec_ver, (unsigned long)s->exec_rev,
                    (unsigned long)s->gfx_ver, (unsigned long)s->gfx_rev);
    ari_report_emit(k, "CPU %s, FPU %s", ari_report_cpu(s->attn), ari_report_fpu(s->attn));
    ari_report_emit(k, "chip RAM %lu KB free of %lu KB, fast RAM %lu KB free of %lu KB",
                    kb(s->chip_free), kb(s->chip_total), kb(s->fast_free), kb(s->fast_total));
    if (!s->debug)
        ari_report_emit(k, "ENV:ARIDEBUG not set");
    else
        ari_report_emit(k, "ENV:ARIDEBUG \"%s\"%s%s%s", s->debug, s->debug_note ? " (" : "",
                        s->debug_note ? s->debug_note : "", s->debug_note ? ")" : "");
    if (s->log)
        ari_report_emit(k, "event log on, %s", s->log);
    else
        ari_report_emit(k, "event log off");
}

void ari_report_file(const struct ari_report_sink *k, const char *title, const char *text,
                     uint32_t len, int truncated)
{
    uint32_t i = 0;
    int any = 0;

    if (!text) {
        ari_report_emit(k, "%s: missing", title);
        return;
    }
    /* A cut file ends in a partial line: leave it out. */
    if (truncated)
        while (len && text[len - 1] != '\n')
            len--;
    ari_report_emit(k, "%s:", title);
    while (i < len) {
        char line[LINE];
        uint32_t n = 0, end;
        int quoted = 0;

        /* One line, up to the newline or a comment outside quotes,
         * trailing blanks off. */
        for (end = i; end < len && text[end] != '\n'; end++) {
            if (text[end] == '"')
                quoted = !quoted;
            else if (text[end] == '#' && !quoted)
                break;
        }
        while (i < end && n < sizeof(line) - 3)
            line[n++] = text[i++];
        while (n && (line[n - 1] == ' ' || line[n - 1] == '\t' || line[n - 1] == '\r'))
            n--;
        line[n] = 0;
        if (n) {
            ari_report_emit(k, "  %s", line);
            any = 1;
        }
        while (i < len && text[i] != '\n')
            i++;
        i++;
    }
    if (!any)
        ari_report_emit(k, "  (no settings)");
    if (truncated)
        ari_report_emit(k, "  (the file is longer: the rest is left out)");
}

/* A counter, or "n/a". */
static const char *count(uint32_t v, char buf[12])
{
    if (v == ARI_REPORT_NA)
        return "n/a";
    ari_format(buf, 12, "%lu", (unsigned long)v);
    return buf;
}

/* Mixing time as a tenth of a percent of the time the passes played for. */
static unsigned long load_x10(const struct ari_report_output *o)
{
    uint64_t play_ms;

    if (!o->passes || o->passes == ARI_REPORT_NA || o->mix_ms == ARI_REPORT_NA || !o->rate)
        return 0;
    play_ms = (uint64_t)o->passes * o->quantum * 1000 / o->rate;
    if (!play_ms)
        return 0;
    return (unsigned long)((uint64_t)o->mix_ms * 1000 / play_ms);
}

void ari_report_output(const struct ari_report_sink *k, const struct ari_report_output *o)
{
    char g[8], u[12], m[12], p[12], x[12];
    unsigned long load = load_x10(o);

    if (o->state == ARI_ST_FAILED || o->state == ARI_ST_REFUSED) {
        ari_report_emit(k, "output %lu %s%s: %s: %s", (unsigned long)o->id, o->name,
                        o->is_default ? " (default)" : "", ari_report_state(o->state),
                        o->reason && o->reason[0] ? o->reason : "no reason given");
        return;
    }
    ari_prefs_format_gain(o->gain, g);
    ari_report_emit(k, "output %lu %s%s: %s%s%s%s, %lu Hz, %lu-frame quantum, latency %lu ms, "
                    "gain %s%%%s, degraded %lu",
                    (unsigned long)o->id, o->name, o->is_default ? " (default)" : "",
                    ari_report_state(o->state),
                    o->reason && o->reason[0] ? " (" : "", o->reason && o->reason[0] ? o->reason : "",
                    o->reason && o->reason[0] ? ")" : "",
                    (unsigned long)o->rate, (unsigned long)o->quantum,
                    (unsigned long)((o->latency_us + 500) / 1000), g, o->mute ? " muted" : "",
                    (unsigned long)o->degraded);
    if (o->passes == ARI_REPORT_NA || o->mix_ms == ARI_REPORT_NA)
        ari_report_emit(k, "  underruns %s, buffers missed %s, passes %s, mixing %s ms",
                        count(o->underruns, u), count(o->missed, m), count(o->passes, p),
                        count(o->mix_ms, x));
    else
        ari_report_emit(k, "  underruns %s, buffers missed %s, passes %lu, mixing %lu ms (%lu.%lu%%)",
                        count(o->underruns, u), count(o->missed, m), (unsigned long)o->passes,
                        (unsigned long)o->mix_ms, load / 10, load % 10);
}

void ari_report_stream(const struct ari_report_sink *k, const struct ari_report_stream *s)
{
    char g[8];
    long pan_pc = (long)s->pan * 100 / ARI_PAN_MAX;

    ari_prefs_format_gain(s->gain, g);
    ari_report_emit(k, "  stream %lu \"%s\" (%s): %s, %s %lu Hz, gain %s%%%s, pan %ld, "
                    "priority %ld, buffer %lu ms, underruns %lu, latency %lu ms",
                    (unsigned long)s->id, s->name, s->owner, ari_report_state(s->state),
                    ari_report_format(s->format), (unsigned long)s->rate, g,
                    s->mute ? " muted" : "", pan_pc, (long)s->priority,
                    (unsigned long)s->buffer_ms, (unsigned long)s->underruns,
                    (unsigned long)((s->latency_us + 500) / 1000));
}

void ari_report_no_server(const struct ari_report_sink *k, const char *why)
{
    ari_report_emit(k, "server: not running (%s)", why);
}

void ari_report_server(const struct ari_report_sink *k, uint32_t uptime_s, uint32_t stack_size,
                       uint32_t stack_used)
{
    if (stack_size == ARI_REPORT_NA || stack_used == ARI_REPORT_NA)
        ari_report_emit(k, "server: running for %lu s", (unsigned long)uptime_s);
    else
        ari_report_emit(k, "server: running for %lu s, stack %lu bytes used at most of %lu",
                        (unsigned long)uptime_s, (unsigned long)stack_used,
                        (unsigned long)stack_size);
}

void ari_report_installed(const struct ari_report_sink *k, const char *path, const char *ver)
{
    if (ver && ver[0])
        ari_report_emit(k, "  %s: %s", path, ver);
    else
        ari_report_emit(k, "  %s: %s", path, ver ? "no version string" : "missing");
}

uint32_t ari_report_find_ver(const char *buf, uint32_t len, char *out, uint32_t outsize,
                             uint32_t *tag_at)
{
    static const char tag[] = "$VER:";
    uint32_t i, j, n = 0;

    *tag_at = len;
    out[0] = 0;
    if (!outsize)
        return 0;
    for (i = 0; i < len; i++) {
        if (buf[i] != '$')
            continue;
        /* The tag, or the start of one that buf cuts short. */
        for (j = 0; j < sizeof(tag) - 1 && i + j < len && buf[i + j] == tag[j]; j++)
            ;
        if (i + j == len) {
            *tag_at = i;
            return 0;
        }
        if (j < sizeof(tag) - 1)
            continue;
        j = i + j;
        while (j < len && buf[j] == ' ')
            j++;
        while (j < len && buf[j] && buf[j] != '\n' && buf[j] != '\r') {
            if (n < outsize - 1)
                out[n++] = buf[j];
            j++;
        }
        if (j == len) {                 /* no end yet: not all of it is here */
            *tag_at = i;
            out[0] = 0;
            return 0;
        }
        if (n) {
            out[n] = 0;
            return n;
        }
        i = j;                          /* an empty tag (a program's own text): on */
    }
    return 0;
}
