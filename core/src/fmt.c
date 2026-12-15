/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/fmt.h>

struct out {
    char *buf;
    uint32_t size, len;
};

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

/* One field: text of n characters, padded to width. */
static void field(struct out *o, const char *text, uint32_t n, uint32_t width, int left,
                  char pad)
{
    uint32_t i;

    if (!left)
        for (i = n; i < width; i++)
            put(o, pad);
    for (i = 0; i < n; i++)
        put(o, text[i]);
    if (left)
        for (i = n; i < width; i++)
            put(o, ' ');
}

/* v in base, with a leading '-' if neg; digits into tmp from the end. */
static void number(struct out *o, unsigned long v, int neg, unsigned base, int upper,
                   uint32_t width, int left, char pad)
{
    char tmp[24];
    uint32_t n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    do {
        tmp[sizeof(tmp) - 1 - n++] = digits[v % base];
        v /= base;
    } while (v);
    if (neg && pad == '0' && !left) {
        /* The sign goes before the zeros. */
        put(o, '-');
        if (width)
            width--;
        field(o, tmp + sizeof(tmp) - n, n, width, 0, '0');
        return;
    }
    if (neg)
        tmp[sizeof(tmp) - 1 - n++] = '-';
    field(o, tmp + sizeof(tmp) - n, n, width, left, pad);
}

uint32_t ari_vformat(char *buf, uint32_t size, const char *fmt, va_list ap)
{
    struct out o;

    o.buf = buf;
    o.size = size;
    o.len = 0;
    while (*fmt) {
        int left = 0, is_long = 0;
        char pad = ' ';
        uint32_t width = 0;

        if (*fmt != '%') {
            put(&o, *fmt++);
            continue;
        }
        fmt++;
        for (;;) {
            if (*fmt == '-')
                left = 1;
            else if (*fmt == '0')
                pad = '0';
            else
                break;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (uint32_t)(*fmt++ - '0');
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
        }
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            uint32_t n = 0;

            if (!s)
                s = "(null)";
            while (s[n])
                n++;
            field(&o, s, n, width, left, ' ');
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);

            field(&o, &c, 1, width, left, ' ');
            break;
        }
        case 'd': {
            long v = is_long ? va_arg(ap, long) : va_arg(ap, int);

            number(&o, v < 0 ? 0UL - (unsigned long)v : (unsigned long)v, v < 0, 10, 0,
                   width, left, pad);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            unsigned long v = is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);

            number(&o, v, 0, *fmt == 'u' ? 10 : 16, *fmt == 'X', width, left, pad);
            break;
        }
        case '%':
            put(&o, '%');
            break;
        case 0:
            continue;           /* a lone '%' at the end: dropped */
        default:                /* unknown: shown as written */
            put(&o, '%');
            put(&o, *fmt);
            break;
        }
        fmt++;
    }
    if (size)
        buf[o.len < size ? o.len : size - 1] = 0;
    return o.len;
}

uint32_t ari_format(char *buf, uint32_t size, const char *fmt, ...)
{
    va_list ap;
    uint32_t n;

    va_start(ap, fmt);
    n = ari_vformat(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
