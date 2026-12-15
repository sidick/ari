/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/fmt.h>
#include <ari/core/log.h>
#include <ari/core/prefs.h>

void ari_log_init(struct ari_log *l, char *buf, uint32_t size)
{
    memset(l, 0, sizeof(*l));
    l->buf = buf;
    l->size = size;
}

uint32_t ari_log_fill(const struct ari_log *l)
{
    return l->fill;
}

uint32_t ari_log_read_span(const struct ari_log *l, const char **ptr)
{
    uint32_t run = l->size - l->tail;

    *ptr = l->buf + l->tail;
    return l->fill < run ? l->fill : run;
}

void ari_log_consume(struct ari_log *l, uint32_t bytes)
{
    if (bytes > l->fill)
        bytes = l->fill;
    l->tail = (l->tail + bytes) % l->size;
    l->fill -= bytes;
}

uint32_t ari_log_read(struct ari_log *l, char *dst, uint32_t max)
{
    uint32_t n = 0, keep;

    while (l->fill) {
        const char *p;
        uint32_t run = ari_log_read_span(l, &p);

        if (run > max - n)
            run = max - n;
        memcpy(dst + n, p, run);
        ari_log_consume(l, run);
        n += run;
        if (n == max)
            break;
    }
    /* Whole lines only: anything after the last newline goes back. */
    for (keep = n; keep && dst[keep - 1] != '\n'; keep--)
        ;
    if (keep < n) {
        l->tail = (l->tail + l->size - (n - keep)) % l->size;
        l->fill += n - keep;
    }
    return keep;
}

/* Push out the oldest line. */
static void drop_oldest(struct ari_log *l)
{
    while (l->fill) {
        char c = l->buf[l->tail];

        l->tail = (l->tail + 1) % l->size;
        l->fill--;
        if (c == '\n')
            break;
    }
    l->dropped++;
}

void ari_log_vline(struct ari_log *l, uint64_t t_ms, const char *fmt, va_list ap)
{
    ari_log_vlinep(l, t_ms, NULL, fmt, ap);
}

uint32_t ari_log_text(char *buf, const char *prefix, const char *fmt, va_list ap)
{
    uint32_t n = 0;

    if (prefix)
        n = ari_format(buf, ARI_LOG_LINE_MAX, "%s", prefix);
    if (n < ARI_LOG_LINE_MAX)
        n += ari_vformat(buf + n, ARI_LOG_LINE_MAX - n, fmt, ap);
    return n < ARI_LOG_LINE_MAX ? n : ARI_LOG_LINE_MAX - 1;
}

void ari_log_vlinep(struct ari_log *l, uint64_t t_ms, const char *prefix, const char *fmt,
                    va_list ap)
{
    char text[ARI_LOG_LINE_MAX];

    ari_log_put(l, t_ms, text, ari_log_text(text, prefix, fmt, ap));
}

void ari_log_put(struct ari_log *l, uint64_t t_ms, const char *text, uint32_t len)
{
    char line[ARI_LOG_LINE_MAX + 1];
    uint32_t n, i;

    if (!l->buf || !l->size)
        return;
    n = ari_format(line, sizeof(line), "%6lu.%03lu ", (unsigned long)(t_ms / 1000),
                   (unsigned long)(t_ms % 1000));
    if (l->dropped)
        n += ari_format(line + n, sizeof(line) - n, "[%lu lines dropped] ",
                        (unsigned long)l->dropped);
    /* Cut to the line length, leaving room for the newline. */
    if (len > ARI_LOG_LINE_MAX - 1 - n)
        len = ARI_LOG_LINE_MAX - 1 - n;
    for (i = 0; i < len; i++) {
        char c = text[i];

        line[n++] = (unsigned char)c < 0x20 || c == 0x7f ? '?' : c;
    }
    line[n++] = '\n';
    if (n > l->size) {                  /* a ring smaller than a line */
        n = l->size;
        line[n - 1] = '\n';
    }
    l->dropped = 0;
    while (l->fill + n > l->size)
        drop_oldest(l);
    for (i = 0; i < n; i++) {
        l->buf[l->head] = line[i];
        l->head = (l->head + 1) % l->size;
    }
    l->fill += n;
    l->lines++;
}

/* The words are compared as prefs names are (ASCII letters fold, nothing
 * else; the 31-character cap cannot matter for words this short). */
int ari_log_resolve(const char *value, const char *default_path, char *path, uint32_t size)
{
    if (ari_prefs_same_name(value, "no") || ari_prefs_same_name(value, "off") ||
        ari_prefs_same_name(value, "0"))
        return 0;
    if (!value[0] || ari_prefs_same_name(value, "1") || ari_prefs_same_name(value, "yes") ||
        ari_prefs_same_name(value, "on"))
        value = default_path;
    if (strlen(value) >= size)
        return -1;
    strcpy(path, value);
    return 1;
}

void ari_log_line(struct ari_log *l, uint64_t t_ms, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    ari_log_vline(l, t_ms, fmt, ap);
    va_end(ap);
}
