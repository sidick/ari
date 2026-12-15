/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/engine.h>
#include <ari/core/report.h>

#include "test.h"

/* The sink collects lines, newline-separated. */
static char text[4096];
static uint32_t text_len;

static void collect(void *ctx, const char *line)
{
    uint32_t n = (uint32_t)strlen(line);

    (void)ctx;
    if (text_len + n + 2 > sizeof(text))
        return;
    memcpy(text + text_len, line, n);
    text_len += n;
    text[text_len++] = '\n';
    text[text_len] = 0;
}

static const struct ari_report_sink sink = { collect, NULL };

static void reset(void)
{
    text_len = 0;
    text[0] = 0;
}

static void test_cpu(void)
{
    CHECK(strcmp(ari_report_cpu(0), "68000") == 0);
    CHECK(strcmp(ari_report_cpu(ARI_ATTN_68010 | ARI_ATTN_68020 | ARI_ATTN_68030), "68030") == 0);
    CHECK(strcmp(ari_report_cpu(ARI_ATTN_68010 | ARI_ATTN_68020 | ARI_ATTN_68030 |
                                ARI_ATTN_68040 | ARI_ATTN_68060), "68060") == 0);
    CHECK(strcmp(ari_report_fpu(0), "none") == 0);
    CHECK(strcmp(ari_report_fpu(ARI_ATTN_68881 | ARI_ATTN_68882), "68882") == 0);
    CHECK(strcmp(ari_report_fpu(ARI_ATTN_68040 | ARI_ATTN_FPU40), "68040") == 0);
    CHECK(strcmp(ari_report_fpu(ARI_ATTN_68060 | ARI_ATTN_FPU40), "68060") == 0);
}

static void test_system(void)
{
    struct ari_report_system s;

    memset(&s, 0, sizeof(s));
    s.version = "0.9.0";
    s.build = "15.12.2026";
    s.exec_ver = 47;
    s.exec_rev = 115;
    s.gfx_ver = 47;
    s.gfx_rev = 6;
    s.attn = ARI_ATTN_68010 | ARI_ATTN_68020 | ARI_ATTN_68030 | ARI_ATTN_68881 | ARI_ATTN_68882;
    s.chip_free = 1500 * 1024;
    s.chip_total = 2048 * 1024;
    s.fast_free = 60000 * 1024;
    s.fast_total = 65536 * 1024;
    reset();
    ari_report_system(&sink, &s);
    CHECK(strcmp(text,
                 "ARI 0.9.0 (15.12.2026)\n"
                 "exec.library 47.115, graphics.library 47.6\n"
                 "CPU 68030, FPU 68882\n"
                 "chip RAM 1500 KB free of 2048 KB, fast RAM 60000 KB free of 65536 KB\n"
                 "ENV:ARIDEBUG not set\nevent log off\n") == 0);
    s.debug = "";
    s.log = "T:ARI.log";
    reset();
    ari_report_system(&sink, &s);
    CHECK(strstr(text, "ENV:ARIDEBUG \"\"\nevent log on, T:ARI.log\n") != NULL);
    s.debug = "RAM:ari.log";
    s.debug_note = "too long: ignored";
    s.log = NULL;
    reset();
    ari_report_system(&sink, &s);
    CHECK(strstr(text, "ENV:ARIDEBUG \"RAM:ari.log\" (too long: ignored)\nevent log off\n") != NULL);
}

static void test_file(void)
{
    static const char settings[] =
        "# ARI settings\n"
        "OUTPUT paula   # the default\n"
        "\n"
        "   \n"
        "RATE 22050\r\n"
        "HOLD=5";

    static const char streams[] = "\"Track #1\" GAIN=50 # a comment\n\"AmigaAMP\" MUTE=YES\n\"cut";

    reset();
    ari_report_file(&sink, "ENV:ARI/Settings", settings, (uint32_t)strlen(settings), 0);
    CHECK(strcmp(text, "ENV:ARI/Settings:\n  OUTPUT paula\n  RATE 22050\n  HOLD=5\n") == 0);
    reset();
    ari_report_file(&sink, "ENV:ARI/Streams", NULL, 0, 0);
    CHECK(strcmp(text, "ENV:ARI/Streams: missing\n") == 0);
    reset();
    ari_report_file(&sink, "ENV:ARI/Units", "# only comments\n\n", 17, 0);
    CHECK(strcmp(text, "ENV:ARI/Units:\n  (no settings)\n") == 0);
    /* A '#' in quotes is not a comment; a cut file loses its partial last
     * line and says so. */
    reset();
    ari_report_file(&sink, "ENV:ARI/Streams", streams, (uint32_t)strlen(streams), 1);
    CHECK(strcmp(text, "ENV:ARI/Streams:\n  \"Track #1\" GAIN=50\n  \"AmigaAMP\" MUTE=YES\n"
                       "  (the file is longer: the rest is left out)\n") == 0);
    reset();
    ari_report_file(&sink, "ENV:ARI/Streams", streams, (uint32_t)strlen(streams), 0);
    CHECK(strstr(text, "  \"cut\n") != NULL);
}

static void test_output(void)
{
    struct ari_report_output o;

    memset(&o, 0, sizeof(o));
    o.id = 1;
    o.name = "paula";
    o.is_default = 1;
    o.state = ARI_ST_ACTIVE;
    o.rate = 22030;
    o.quantum = 220;
    o.latency_us = 34567;
    o.gain = 4096;
    o.degraded = 0;
    o.underruns = 2;
    o.passes = 1000;            /* 1000 x 220 frames at 22030 Hz: 9986 ms of sound */
    o.mix_ms = 3000;            /* 30.0% */
    reset();
    ari_report_output(&sink, &o);
    CHECK(strcmp(text,
                 "output 1 paula (default): active, 22030 Hz, 220-frame quantum, latency 35 ms, "
                 "gain 100%, degraded 0\n"
                 "  underruns 2, buffers missed 0, passes 1000, mixing 3000 ms (30.0%)\n") == 0);

    o.state = ARI_ST_TAKEN;
    o.reason = "Paula is in use by another program";
    o.mute = 1;
    o.gain = 2048;
    o.degraded = 2;
    o.missed = 7;
    reset();
    ari_report_output(&sink, &o);
    CHECK(strstr(text, "output 1 paula (default): taken (Paula is in use by another program), "
                       "22030 Hz, 220-frame quantum, latency 35 ms, gain 50% muted, degraded 2\n")
          == text);
    CHECK(strstr(text, "buffers missed 7,") != NULL);

    memset(&o, 0, sizeof(o));
    o.id = 2;
    o.name = "ahi:0x000A0002";
    o.state = ARI_ST_REFUSED;
    o.reason = "mode 0x000a0002 is mono: use a stereo mode";
    reset();
    ari_report_output(&sink, &o);
    CHECK(strcmp(text, "output 2 ahi:0x000A0002: refused: mode 0x000a0002 is mono: "
                       "use a stereo mode\n") == 0);
    o.state = ARI_ST_FAILED;
    o.reason = "";
    reset();
    ari_report_output(&sink, &o);
    CHECK(strcmp(text, "output 2 ahi:0x000A0002: failed: no reason given\n") == 0);

    /* No passes yet: no division. */
    memset(&o, 0, sizeof(o));
    o.id = 3;
    o.name = "null";
    o.state = ARI_ST_ACTIVE;
    o.rate = 22050;
    o.quantum = 441;
    o.gain = 4096;
    reset();
    ari_report_output(&sink, &o);
    CHECK(strstr(text, "passes 0, mixing 0 ms (0.0%)\n") != NULL);
    /* Counters the server does not have: the null output has no hardware
     * count; an old server has none of them. */
    o.underruns = o.missed = ARI_REPORT_NA;
    o.passes = 10;
    o.mix_ms = 2;
    reset();
    ari_report_output(&sink, &o);
    CHECK(strstr(text, "  underruns n/a, buffers missed n/a, passes 10, mixing 2 ms (1.0%)\n") != NULL);
    o.passes = o.mix_ms = ARI_REPORT_NA;
    reset();
    ari_report_output(&sink, &o);
    CHECK(strstr(text, "  underruns n/a, buffers missed n/a, passes n/a, mixing n/a ms\n") != NULL);
}

static void test_stream(void)
{
    struct ari_report_stream s;

    memset(&s, 0, sizeof(s));
    s.id = 4;
    s.name = "tone.wav";
    s.owner = "AriPlay";
    s.state = ARI_ST_PLAYING;
    s.format = ARI_FMT_S16_STEREO;
    s.rate = 44100;
    s.gain = 2052;              /* 50.1% */
    s.pan = -2048;
    s.priority = -5;
    s.buffer_ms = 250;
    s.underruns = 1;
    s.latency_us = 261400;
    reset();
    ari_report_stream(&sink, &s);
    CHECK(strcmp(text, "  stream 4 \"tone.wav\" (AriPlay): playing, 16-bit stereo 44100 Hz, "
                       "gain 50.1%, pan -50, priority -5, buffer 250 ms, underruns 1, "
                       "latency 261 ms\n") == 0);
    s.mute = 1;
    s.state = ARI_ST_DROPPED;
    s.format = ARI_FMT_S8_MONO;
    s.pan = 4096;
    s.name = "";
    reset();
    ari_report_stream(&sink, &s);
    CHECK(strstr(text, "  stream 4 \"\" (AriPlay): dropped, 8-bit mono 44100 Hz, gain 50.1% muted, "
                       "pan 100, ") == text);
}

static void test_misc(void)
{
    static const char file[] = "\0\0\x03\xf3junk$VER: ahi.device 4.18 (11.3.2005)\r\nmore";
    static const char nul[] = "ab$VER: x 1.0\0zz";
    char ver[64];
    uint32_t at = 99;

    CHECK(ari_report_find_ver(file, sizeof(file) - 1, ver, sizeof(ver), &at) == 27);
    CHECK(strcmp(ver, "ahi.device 4.18 (11.3.2005)") == 0);
    CHECK(ari_report_find_ver(nul, sizeof(nul) - 1, ver, sizeof(ver), &at) == 5 &&
          strcmp(ver, "x 1.0") == 0);
    CHECK(ari_report_find_ver("no version here", 15, ver, sizeof(ver), &at) == 0 && ver[0] == 0 &&
          at == 15);
    CHECK(ari_report_find_ver("$ not a tag $V", 14, ver, sizeof(ver), &at) == 0 && at == 12);
    /* Cut short: the tag alone, or a string with no end yet: 0 and where it starts. */
    CHECK(ari_report_find_ver("$VER:x", 6, ver, 4, &at) == 0 && at == 0);
    CHECK(ari_report_find_ver("$VER:x\n", 7, ver, 4, &at) == 1 && strcmp(ver, "x") == 0);
    CHECK(ari_report_find_ver("abc$VER: a longer one\n", 22, ver, 4, &at) == 3 &&
          strcmp(ver, "a l") == 0);
    CHECK(ari_report_find_ver("abc$VER", 7, ver, sizeof(ver), &at) == 0 && at == 3);
    CHECK(ari_report_find_ver("abc$VER:", 8, ver, sizeof(ver), &at) == 0 && at == 3);
    CHECK(ari_report_find_ver("abc$VER: ahi.dev", 16, ver, sizeof(ver), &at) == 0 && at == 3 &&
          ver[0] == 0);
    /* An empty tag (a program's own "$VER:" text) is passed over for the real one. */
    CHECK(ari_report_find_ver("$VER:\0$VER: \n$VER: real 1.0\nx", 29, ver, sizeof(ver), &at) == 8 &&
          strcmp(ver, "real 1.0") == 0);
    CHECK(ari_report_find_ver("$VER:\0junk", 10, ver, sizeof(ver), &at) == 0 && at == 10);

    reset();
    ari_report_installed(&sink, "DEVS:ahi.device", "ahi.device 4.1 (15.12.2026)");
    ari_report_installed(&sink, "DEVS:AHI/ari.audio", NULL);
    ari_report_installed(&sink, "DEVS:AHI/toccata.audio", "");
    ari_report_no_server(&sink, "the ARI server is not running");
    CHECK(strcmp(text,
                 "  DEVS:ahi.device: ahi.device 4.1 (15.12.2026)\n"
                 "  DEVS:AHI/ari.audio: missing\n"
                 "  DEVS:AHI/toccata.audio: no version string\n"
                 "server: not running (the ARI server is not running)\n") == 0);

    /* The running server's line, with and without the stack figures (a
     * server older than the tags leaves them unfilled). */
    reset();
    ari_report_server(&sink, 125, 16384, 3120);
    ari_report_server(&sink, 7, ARI_REPORT_NA, ARI_REPORT_NA);
    ari_report_server(&sink, 7, 16384, ARI_REPORT_NA);
    CHECK(strcmp(text,
                 "server: running for 125 s, stack 3120 bytes used at most of 16384\n"
                 "server: running for 7 s\n"
                 "server: running for 7 s\n") == 0);

    CHECK(strcmp(ari_report_state(ARI_ST_STANDBY), "standby") == 0);
    CHECK(strcmp(ari_report_state(99), "?") == 0);
    CHECK(strcmp(ari_report_format(ARI_FMT_S16_MONO), "16-bit mono") == 0);
    CHECK(strcmp(ari_report_format(0), "?") == 0);
}

int main(void)
{
    test_cpu();
    test_system();
    test_file();
    test_output();
    test_stream();
    test_misc();
    if (!test_failures)
        printf("test_report: all passed\n");
    return TEST_RESULT();
}
