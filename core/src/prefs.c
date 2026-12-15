/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/prefs.h>

#define MAX_WORDS 12
#define WORD_LEN  ARI_PREFS_SPEC_LEN

/* 10^(±0.1/20) in Q30: a 0.1 dB step up or down. */
#define STEP_UP   1086175168u
#define STEP_DOWN 1061450803u

static void set_err(char err[64], const char *msg)
{
    uint32_t i;

    if (!err || err[0])
        return;                 /* keep the first */
    for (i = 0; i < 63 && msg[i]; i++)
        err[i] = msg[i];
    err[i] = 0;
}

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int same(const char *a, const char *b)
{
    while (*a && upper((unsigned char)*a) == upper((unsigned char)*b))
        a++, b++;
    return upper((unsigned char)*a) == upper((unsigned char)*b);
}

int ari_prefs_same_name(const char *a, const char *b)
{
    uint32_t i;

    for (i = 0; i < ARI_NAME_LEN - 1; i++) {
        if (upper((unsigned char)a[i]) != upper((unsigned char)b[i]))
            return 0;
        if (!a[i])
            return 1;
    }
    return 1;
}

static void copy(char *dst, const char *src, uint32_t size)
{
    uint32_t i;

    for (i = 0; i + 1 < size && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

/* Split one line into words. Returns the count, or -1 with err set. */
static int split(const char *line, uint32_t len, char words[MAX_WORDS][WORD_LEN],
                 char err[64])
{
    uint32_t i = 0, n;
    int count = 0;

    for (;;) {
        while (i < len && (line[i] == ' ' || line[i] == '\t' || line[i] == '=' ||
                           line[i] == '\r'))
            i++;
        if (i == len || line[i] == '#')
            return count;
        if (count == MAX_WORDS) {
            set_err(err, "too many words");
            return -1;
        }
        n = 0;
        if (line[i] == '"') {
            for (i++; i < len && line[i] != '"'; i++) {
                if (n == WORD_LEN - 1) {
                    set_err(err, "word too long");
                    return -1;
                }
                words[count][n++] = line[i];
            }
            if (i == len) {
                set_err(err, "no closing quote");
                return -1;
            }
            i++;
        } else {
            for (; i < len && line[i] != ' ' && line[i] != '\t' && line[i] != '=' &&
                   line[i] != '\r' && line[i] != '#'; i++) {
                if (n == WORD_LEN - 1) {
                    set_err(err, "word too long");
                    return -1;
                }
                words[count][n++] = line[i];
            }
        }
        words[count++][n] = 0;
    }
}

/* Decimal, optionally signed. */
static int parse_int(const char *s, int32_t lo, int32_t hi, int32_t *out)
{
    int neg = 0;
    int32_t v = 0;

    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > 100000000)
            return 0;
        v = v * 10 + (*s - '0');
    }
    if (neg)
        v = -v;
    if (v < lo || v > hi)
        return 0;
    *out = v;
    return 1;
}

/* Hexadecimal, with or without 0x. */
static int parse_hex(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    int digits = 0;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (; *s; s++, digits++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0'
              : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10
              : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;

        if (d < 0 || digits == 8)
            return 0;
        v = v << 4 | (uint32_t)d;
    }
    if (!digits)
        return 0;
    *out = v;
    return 1;
}

int ari_prefs_parse_bool(const char *s, uint32_t *out)
{
    if (same(s, "YES") || same(s, "ON") || same(s, "1"))
        *out = 1;
    else if (same(s, "NO") || same(s, "OFF") || same(s, "0"))
        *out = 0;
    else
        return 0;
    return 1;
}

/* A number with up to one decimal place, in tenths; optionally signed. */
static int parse_tenths(const char *s, const char *end, int32_t *out)
{
    int neg = 0, frac = -1;
    int32_t v = 0;

    if (s < end && (*s == '-' || *s == '+'))
        neg = *s++ == '-';
    if (s == end)
        return 0;
    for (; s < end; s++) {
        if (*s == '.' && frac < 0) {
            frac = 0;
            continue;
        }
        if (*s < '0' || *s > '9' || frac > 0 || v > 1000000)
            return 0;
        v = v * 10 + (*s - '0');
        if (frac == 0)
            frac = 1;
    }
    if (frac <= 0)
        v *= 10;                /* no decimal digit */
    *out = neg ? -v : v;
    return 1;
}

int ari_prefs_parse_gain(const char *s, uint32_t *q12)
{
    const char *end = s;
    int32_t t;
    uint64_t v;

    while (*end)
        end++;
    if (end - s > 2 && same(end - 2, "dB")) {
        if (!parse_tenths(s, end - 2, &t) || t < -600 || t > 200)
            return 0;
        v = (uint64_t)4096 << 30;               /* unity in Q42 */
        for (; t > 0; t--)
            v = (v >> 15) * STEP_UP >> 15;
        for (; t < 0; t++)
            v = (v >> 15) * STEP_DOWN >> 15;
        v = (v + ((uint64_t)1 << 29)) >> 30;
    } else {
        if (end > s && end[-1] == '%')
            end--;
        if (!parse_tenths(s, end, &t) || t < 0)
            return 0;
        v = ((uint64_t)t * 4096 + 500) / 1000;
    }
    if (v > ARI_GAIN_MAX)
        return 0;
    *q12 = (uint32_t)v;
    return 1;
}

void ari_prefs_format_gain(uint32_t q12, char buf[8])
{
    uint32_t t = (uint32_t)(((uint64_t)q12 * 1000 + 2048) / 4096), n = 0, d = 1;

    if (t > 99999)
        t = 99999;
    while (d * 10 <= t / 10)
        d *= 10;
    for (; d; d /= 10)
        buf[n++] = (char)('0' + t / 10 / d % 10);
    if (t % 10) {
        buf[n++] = '.';
        buf[n++] = (char)('0' + t % 10);
    }
    buf[n] = 0;
}

void ari_prefs_init(struct ari_prefs *p)
{
    uint8_t *b = (uint8_t *)p;
    uint32_t i;

    for (i = 0; i < sizeof(*p); i++)
        b[i] = 0;
}

typedef int (*line_fn)(struct ari_prefs *p, char words[MAX_WORDS][WORD_LEN], int n,
                       char err[64]);

static uint32_t parse(struct ari_prefs *p, const char *text, uint32_t len, char err[64],
                      line_fn fn)
{
    char words[MAX_WORDS][WORD_LEN];
    uint32_t start = 0, i, line = 0, bad = 0;

    if (err)
        err[0] = 0;
    while (start < len) {
        for (i = start; i < len && text[i] != '\n'; i++)
            ;
        line++;
        {
            char e[64];
            int n;

            e[0] = 0;
            n = split(text + start, i - start, words, e);
            if (n < 0 || (n > 0 && !fn(p, words, n, e))) {
                if (!bad) {
                    bad = line;
                    set_err(err, e);
                }
            }
        }
        start = i + 1;
    }
    return bad;
}

static int setting(struct ari_prefs *p, char w[MAX_WORDS][WORD_LEN], int n, char err[64])
{
    int32_t v;
    uint32_t b;

    if (n != 2) {
        set_err(err, n == 1 ? "no value" : "one value only");
        return 0;
    }
    if (same(w[0], "OUTPUT")) {
        if (p->n_outputs == ARI_PREFS_OUTPUTS) {
            set_err(err, "too many outputs");
            return 0;
        }
        copy(p->output[p->n_outputs++], w[1], ARI_PREFS_SPEC_LEN);
        return 1;
    }
    if (same(w[0], "DEBUG")) {          /* a path, or YES / NO: the shell decides */
        copy(p->debug, w[1], ARI_PREFS_SPEC_LEN);
        p->have |= ARI_PREF_DEBUG;
        return 1;
    }
    if (same(w[0], "DITHER")) {
        if (!ari_prefs_parse_bool(w[1], &b)) {
            set_err(err, "DITHER is YES or NO");
            return 0;
        }
        p->dither = b;
        p->have |= ARI_PREF_DITHER;
        return 1;
    }
    if (same(w[0], "RATESNAP")) {
        if (!ari_prefs_parse_bool(w[1], &b)) {
            set_err(err, "RATESNAP is YES or NO");
            return 0;
        }
        p->ratesnap = b;
        p->have |= ARI_PREF_RATESNAP;
        return 1;
    }
    if (same(w[0], "RATE")) {
        if (!parse_int(w[1], ARI_RATE_MIN, ARI_RATE_MAX, &v))
            goto range;
        p->rate = (uint32_t)v;
        p->have |= ARI_PREF_RATE;
    } else if (same(w[0], "QUANTUM")) {
        if (!parse_int(w[1], ARI_QUANTUM_MIN_MS, ARI_QUANTUM_MAX_MS, &v))
            goto range;
        p->quantum_ms = (uint32_t)v;
        p->have |= ARI_PREF_QUANTUM;
    } else if (same(w[0], "MODE")) {
        if (!parse_int(w[1], 8, 14, &v) || (v != 8 && v != 14))
            goto range;
        p->mode = (uint32_t)v;
        p->have |= ARI_PREF_MODE;
    } else if (same(w[0], "AHEAD")) {
        if (!parse_int(w[1], 1, ARI_AHEAD_MAX, &v))
            goto range;
        p->ahead = (uint32_t)v;
        p->have |= ARI_PREF_AHEAD;
    } else if (same(w[0], "HOLD")) {
        if (!parse_int(w[1], 0, 3600, &v))
            goto range;
        p->hold_s = (uint32_t)v;
        p->have |= ARI_PREF_HOLD;
    } else if (same(w[0], "PRECEDENCE")) {
        if (!parse_int(w[1], -128, 127, &v))
            goto range;
        p->precedence = v;
        p->have |= ARI_PREF_PRECEDENCE;
    } else {
        set_err(err, "unknown setting");
        return 0;
    }
    return 1;
range:
    set_err(err, "value out of range");
    return 0;
}

uint32_t ari_prefs_parse_settings(struct ari_prefs *p, const char *text, uint32_t len,
                                  char err[64])
{
    p->have = 0;
    p->n_outputs = 0;
    return parse(p, text, len, err, setting);
}

static int stream_line(struct ari_prefs *p, char w[MAX_WORDS][WORD_LEN], int n,
                       char err[64])
{
    uint32_t gain = 0, mute = 0;
    int has_gain = 0, has_mute = 0, i;

    for (i = 1; i < n; i++) {
        if (same(w[i], "GAIN") && i + 1 < n) {
            if (!ari_prefs_parse_gain(w[++i], &gain)) {
                set_err(err, "bad gain");
                return 0;
            }
            has_gain = 1;
        } else if (same(w[i], "MUTE") && i + 1 < n) {
            if (!ari_prefs_parse_bool(w[++i], &mute)) {
                set_err(err, "MUTE is YES or NO");
                return 0;
            }
            has_mute = 1;
        } else {
            set_err(err, "expected GAIN or MUTE");
            return 0;
        }
    }
    if (!ari_prefs_set_stream(p, w[0], has_gain, gain, has_mute, (int)mute)) {
        set_err(err, w[0][0] ? "too many streams" : "no name");
        return 0;
    }
    return 1;
}

uint32_t ari_prefs_parse_streams(struct ari_prefs *p, const char *text, uint32_t len,
                                 char err[64])
{
    p->n_streams = 0;
    return parse(p, text, len, err, stream_line);
}

static int unit_line(struct ari_prefs *p, char w[MAX_WORDS][WORD_LEN], int n,
                     char err[64])
{
    struct ari_prefs_unit u;
    int32_t v;
    uint32_t index, i;

    if (!same(w[0], "UNIT") || n < 2) {
        set_err(err, "expected UNIT 0 to 3 or LOWLEVEL");
        return 0;
    }
    if (same(w[1], "LOWLEVEL"))
        index = ARI_UNIT_LOWLEVEL;
    else if (parse_int(w[1], 0, 3, &v))
        index = (uint32_t)v;
    else {
        set_err(err, "the unit is 0 to 3 or LOWLEVEL");
        return 0;
    }
    u = p->unit[index];
    for (i = 2; i < (uint32_t)n; i += 2) {
        if (i + 1 >= (uint32_t)n) {
            set_err(err, "a value is missing");
            return 0;
        }
        if (same(w[i], "MODE")) {
            if (!parse_hex(w[i + 1], &u.mode)) {
                set_err(err, "the mode is a hex ID");
                return 0;
            }
            u.have |= ARI_UNIT_MODE;
        } else if (same(w[i], "RATE")) {
            if (!parse_int(w[i + 1], ARI_UNIT_RATE_MIN, ARI_UNIT_RATE_MAX, &v)) {
                set_err(err, "value out of range");
                return 0;
            }
            u.rate = (uint32_t)v;
            u.have |= ARI_UNIT_RATE;
        } else if (same(w[i], "CHANNELS")) {
            if (index == ARI_UNIT_LOWLEVEL) {
                set_err(err, "CHANNELS is for units 0 to 3");
                return 0;
            }
            if (!parse_int(w[i + 1], 1, ARI_UNIT_CHANNELS_MAX, &v)) {
                set_err(err, "value out of range");
                return 0;
            }
            u.channels = (uint32_t)v;
            u.have |= ARI_UNIT_CHANNELS;
        } else if (same(w[i], "OUTPUT")) {
            copy(u.output, w[i + 1], sizeof(u.output));
            u.have |= ARI_UNIT_OUTPUT;
        } else {
            set_err(err, "expected MODE, RATE, CHANNELS or OUTPUT");
            return 0;
        }
    }
    p->unit[index] = u;
    return 1;
}

uint32_t ari_prefs_parse_units(struct ari_prefs *p, const char *text, uint32_t len,
                               char err[64])
{
    uint32_t i;

    for (i = 0; i < ARI_PREFS_UNITS; i++) {
        uint8_t *b = (uint8_t *)&p->unit[i];
        uint32_t j;

        for (j = 0; j < sizeof(p->unit[i]); j++)
            b[j] = 0;
    }
    return parse(p, text, len, err, unit_line);
}

const struct ari_prefs_stream *ari_prefs_find_stream(const struct ari_prefs *p,
                                                     const char *name)
{
    uint32_t i;

    for (i = 0; i < p->n_streams; i++)
        if (ari_prefs_same_name(p->stream[i].name, name))
            return &p->stream[i];
    return 0;
}

int ari_prefs_set_stream(struct ari_prefs *p, const char *name,
                         int has_gain, uint32_t gain, int has_mute, int mute)
{
    struct ari_prefs_stream *s = (struct ari_prefs_stream *)ari_prefs_find_stream(p, name);

    if (!name[0])
        return 0;
    if (!s) {
        if (p->n_streams == ARI_PREFS_STREAMS)
            return 0;
        s = &p->stream[p->n_streams++];
        copy(s->name, name, sizeof(s->name));
        s->has_gain = s->has_mute = 0;
    }
    if (has_gain) {
        s->gain = gain;
        s->has_gain = 1;
    }
    if (has_mute) {
        s->mute = mute != 0;
        s->has_mute = 1;
    }
    return 1;
}

static void put(char *buf, uint32_t size, uint32_t *n, const char *s)
{
    for (; *s; s++, (*n)++)
        if (*n + 1 < size)
            buf[*n] = *s;
}

uint32_t ari_prefs_write_streams(const struct ari_prefs *p, char *buf, uint32_t size)
{
    uint32_t i, n = 0;
    char g[8];

    put(buf, size, &n, "# ARI: settings kept per stream name\n");
    for (i = 0; i < p->n_streams; i++) {
        const struct ari_prefs_stream *s = &p->stream[i];

        put(buf, size, &n, "\"");
        put(buf, size, &n, s->name);
        put(buf, size, &n, "\"");
        if (s->has_gain) {
            ari_prefs_format_gain(s->gain, g);
            put(buf, size, &n, " GAIN=");
            put(buf, size, &n, g);
        }
        if (s->has_mute)
            put(buf, size, &n, s->mute ? " MUTE=YES" : " MUTE=NO");
        put(buf, size, &n, "\n");
    }
    if (size)
        buf[n < size ? n : size - 1] = 0;
    return n;
}
