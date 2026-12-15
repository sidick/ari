/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/fmt.h>
#include <ari/core/log.h>

#include "test.h"

/* Everything the ring holds, in order, into out; the ring is emptied. */
static uint32_t drain(struct ari_log *l, char *out, uint32_t size)
{
    uint32_t n = 0;

    while (ari_log_fill(l)) {
        const char *p;
        uint32_t run = ari_log_read_span(l, &p);

        if (n + run >= size)
            run = size - 1 - n;
        memcpy(out + n, p, run);
        n += run;
        ari_log_consume(l, run);
        if (n == size - 1)
            break;
    }
    out[n] = 0;
    return n;
}

static void prefixed(struct ari_log *l, uint64_t t, const char *prefix, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    ari_log_vlinep(l, t, prefix, fmt, ap);
    va_end(ap);
}

static void test_format(void)
{
    char b[64];

    CHECK(ari_format(b, sizeof(b), "%s=%lu %ld %d %u", "x", 4294967295UL, -7L, -1, 3u) == 20);
    CHECK(strcmp(b, "x=4294967295 -7 -1 3") == 0);
    CHECK(ari_format(b, sizeof(b), "%08lx %X %c%%", 0xa0003UL, 255u, 'z') == 14);
    CHECK(strcmp(b, "000a0003 FF z%") == 0);
    CHECK(ari_format(b, sizeof(b), "[%6lu][%-6s][%3d][%05ld]", 42UL, "ab", 12345, -42L) == 30);
    CHECK(strcmp(b, "[    42][ab    ][12345][-0042]") == 0);
    CHECK(ari_format(b, sizeof(b), "%s", (char *)NULL) == 6 && strcmp(b, "(null)") == 0);
    /* Cut to the buffer, NUL-terminated, the full length returned. */
    CHECK(ari_format(b, 5, "%s", "longer than that") == 16 && strcmp(b, "long") == 0);
    CHECK(ari_format(NULL, 0, "%lu", 123UL) == 3);
    CHECK(ari_format(b, sizeof(b), "%q %") == 3 && strcmp(b, "%q ") == 0);
}

static void test_lines(void)
{
    char buf[256], out[512];
    struct ari_log l;

    ari_log_init(&l, buf, sizeof(buf));
    CHECK(ari_log_fill(&l) == 0);
    ari_log_line(&l, 0, "start");
    ari_log_line(&l, 1234, "stream %lu \"%s\"", 3UL, "tone.wav");
    ari_log_line(&l, 3600000UL * 2 + 5, "late");
    CHECK(l.lines == 3 && l.dropped == 0);
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "     0.000 start\n     1.234 stream 3 \"tone.wav\"\n  7200.005 late\n") == 0);
    ari_log_line(&l, 5000000000ULL + 7, "past 49.7 days");     /* no 32-bit wrap */
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "5000000.007 past 49.7 days\n") == 0);
    prefixed(&l, 7, "ahi.device: ", "unit %lu", 5UL);
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "     0.007 ahi.device: unit 5\n") == 0);
    /* A client's string cannot forge a line: control bytes become '?'. */
    ari_log_line(&l, 8, "name \"%s\"", "a\nb\r     9.999 fake\x7f\x01");
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "     0.008 name \"a?b?     9.999 fake??\"\n") == 0);
    CHECK(ari_log_fill(&l) == 0);
}

/* The oldest lines go when a new one does not fit, and the next line says
 * how many went; the read span wraps correctly. */
static void test_drop(void)
{
    char buf[64], out[256];
    struct ari_log l;
    uint32_t i;

    ari_log_init(&l, buf, sizeof(buf));
    for (i = 0; i < 10; i++)
        ari_log_line(&l, i * 1000, "line %lu", (unsigned long)i);     /* 18 bytes each */
    CHECK(l.lines == 10);
    CHECK(ari_log_fill(&l) <= sizeof(buf));
    drain(&l, out, sizeof(out));
    /* Three fit; the fourth-from-last carries the drop count of the ones
     * before it... each line pushed out exactly one, so every surviving
     * line but the first written after a drop says "[1 lines dropped]". */
    CHECK(strstr(out, "line 9\n") != NULL);
    CHECK(strstr(out, "line 0\n") == NULL);
    CHECK(strstr(out, "[1 lines dropped] line 9") != NULL);
    CHECK(out[strlen(out) - 1] == '\n');
    CHECK(strncmp(out, "     ", 5) == 0);   /* starts at a line start, not mid-line */

    /* Several dropped at once by one long line; the line after it says so. */
    ari_log_init(&l, buf, sizeof(buf));
    ari_log_line(&l, 0, "a");
    ari_log_line(&l, 0, "b");
    ari_log_line(&l, 0, "c");
    ari_log_line(&l, 0, "%s", "0123456789012345678901234567890123456789");
    CHECK(l.dropped == 3);
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "     0.000 0123456789012345678901234567890123456789\n") == 0);
    ari_log_line(&l, 7, "after");
    CHECK(l.dropped == 0);
    drain(&l, out, sizeof(out));
    CHECK(strcmp(out, "     0.007 [3 lines dropped] after\n") == 0);
}

/* A line longer than the maximum is cut and still ends in a newline; a
 * ring smaller than a line keeps the start of it. */
static void test_long(void)
{
    char big[400], buf[ARI_LOG_LINE_MAX * 2], small[32], out[512];
    struct ari_log l;

    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    ari_log_init(&l, buf, sizeof(buf));
    ari_log_line(&l, 5, "%s", big);
    CHECK(ari_log_fill(&l) == ARI_LOG_LINE_MAX);
    drain(&l, out, sizeof(out));
    CHECK(strlen(out) == ARI_LOG_LINE_MAX && out[ARI_LOG_LINE_MAX - 1] == '\n');
    CHECK(strncmp(out, "     0.005 xxxx", 15) == 0);

    ari_log_init(&l, small, sizeof(small));
    ari_log_line(&l, 0, "%s", big);
    CHECK(ari_log_fill(&l) == sizeof(small) && small[sizeof(small) - 1] == '\n');
    ari_log_line(&l, 0, "next");
    CHECK(l.dropped == 1);
    CHECK(drain(&l, out, sizeof(out)) == 16);
    CHECK(strcmp(out, "     0.000 next\n") == 0);

    /* No buffer: nothing happens. */
    ari_log_init(&l, NULL, 0);
    ari_log_line(&l, 0, "x");
    CHECK(ari_log_fill(&l) == 0 && l.lines == 0);
}

/* The write and read positions wrap round the buffer many times. */
static void test_wrap(void)
{
    char buf[100], out[128];
    struct ari_log l;
    uint32_t i, n;

    ari_log_init(&l, buf, sizeof(buf));
    for (i = 0; i < 1000; i++) {
        ari_log_line(&l, i, "%lu", (unsigned long)i);
        if (i % 3 == 2) {
            char want[16];

            n = drain(&l, out, sizeof(out));
            ari_format(want, sizeof(want), " %lu\n", (unsigned long)i);
            CHECK(n > 0 && out[n - 1] == '\n' && strstr(out, want) != NULL);
        }
    }
    n = drain(&l, out, sizeof(out));
    CHECK(n == 15 && strstr(out, " 999\n") != NULL);
    CHECK(l.lines == 1000 && l.dropped == 0);
}

/* ari_log_read() copies across the wrap in one piece, whole lines only. */
static void test_read(void)
{
    char buf[64], out[128];
    struct ari_log l;
    uint32_t n;

    ari_log_init(&l, buf, sizeof(buf));
    ari_log_line(&l, 1, "aaaa");                /* 16 bytes */
    ari_log_line(&l, 2, "bbbb");
    ari_log_line(&l, 3, "cccc");
    CHECK(ari_log_read(&l, out, sizeof(out)) == 48);
    ari_log_line(&l, 4, "dddd");                /* 48..63 */
    ari_log_line(&l, 5, "eeee");                /* wraps: 0..15 */
    CHECK(l.head == 16 && l.tail == 48);
    n = ari_log_read(&l, out, sizeof(out));
    out[n] = 0;
    CHECK(n == 32 && strcmp(out, "     0.004 dddd\n     0.005 eeee\n") == 0);
    CHECK(ari_log_fill(&l) == 0);
    /* Not enough room for a whole line: nothing is taken, nothing lost. */
    ari_log_line(&l, 6, "ffff");
    ari_log_line(&l, 7, "gggg");
    CHECK(ari_log_read(&l, out, 10) == 0 && ari_log_fill(&l) == 32);
    n = ari_log_read(&l, out, 20);
    out[n] = 0;
    CHECK(n == 16 && strcmp(out, "     0.006 ffff\n") == 0);
    n = ari_log_read(&l, out, sizeof(out));
    out[n] = 0;
    CHECK(n == 16 && strcmp(out, "     0.007 gggg\n") == 0 && ari_log_fill(&l) == 0);
}

static void test_resolve(void)
{
    char p[16];

    /* Only letters fold: a control byte is not a digit or a letter. */
    CHECK(ari_log_resolve("\x10", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "\x10") == 0);
    CHECK(ari_log_resolve("\x0f\x0e", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "\x0f\x0e") == 0);
    CHECK(ari_log_resolve("\x19", "T:ARI.log", p, sizeof(p)) == 1);       /* not "9" either */
    CHECK(ari_log_resolve("", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "T:ARI.log") == 0);
    CHECK(ari_log_resolve("1", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "T:ARI.log") == 0);
    CHECK(ari_log_resolve("yes", "T:ARI.log", p, sizeof(p)) == 1);
    CHECK(ari_log_resolve("ON", "T:ARI.log", p, sizeof(p)) == 1);
    CHECK(ari_log_resolve("no", "T:ARI.log", p, sizeof(p)) == 0);
    CHECK(ari_log_resolve("Off", "T:ARI.log", p, sizeof(p)) == 0);
    CHECK(ari_log_resolve("0", "T:ARI.log", p, sizeof(p)) == 0);
    CHECK(ari_log_resolve("RAM:a.log", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "RAM:a.log") == 0);
    CHECK(ari_log_resolve("Work:Logs/ARI.log", "T:ARI.log", p, sizeof(p)) == -1);
    CHECK(ari_log_resolve("\x10", "T:ARI.log", p, sizeof(p)) == 1 && strcmp(p, "\x10") == 0);
}

int main(void)
{
    test_resolve();
    test_format();
    test_lines();
    test_drop();
    test_long();
    test_wrap();
    test_read();
    if (!test_failures)
        printf("test_log: all passed\n");
    return TEST_RESULT();
}
