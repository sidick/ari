/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/prefs.h>

#include "test.h"

static struct ari_prefs p;
static char err[64];

static uint32_t settings(const char *text)
{
    return ari_prefs_parse_settings(&p, text, (uint32_t)strlen(text), err);
}

static uint32_t streams(const char *text)
{
    return ari_prefs_parse_streams(&p, text, (uint32_t)strlen(text), err);
}

static uint32_t gain(const char *s)
{
    uint32_t q = 0xffffffffu;

    return ari_prefs_parse_gain(s, &q) ? q : 0xffffffffu;
}

static uint32_t units(const char *text)
{
    return ari_prefs_parse_units(&p, text, (uint32_t)strlen(text), err);
}

static void test_units(void)
{
    ari_prefs_init(&p);
    CHECK(units("# ahi.device\n"
                "UNIT 0 MODE 00480003 RATE 44100 CHANNELS 8 OUTPUT paula\n"
                "unit=1 rate=11025\n"
                "UNIT LOWLEVEL MODE=0x00480002 OUTPUT=\"ahi:0x000A0003,44100\"\n"
                "UNIT 0 CHANNELS 2\n") == 0);
    CHECK(p.unit[0].have == (ARI_UNIT_MODE | ARI_UNIT_RATE | ARI_UNIT_CHANNELS | ARI_UNIT_OUTPUT));
    CHECK(p.unit[0].mode == 0x00480003 && p.unit[0].rate == 44100);
    CHECK(p.unit[0].channels == 2);     /* a later line changes only what it names */
    CHECK(strcmp(p.unit[0].output, "paula") == 0);
    CHECK(p.unit[1].have == ARI_UNIT_RATE && p.unit[1].rate == 11025);
    CHECK(p.unit[2].have == 0 && p.unit[3].have == 0);
    CHECK(p.unit[ARI_UNIT_LOWLEVEL].have == (ARI_UNIT_MODE | ARI_UNIT_OUTPUT));
    CHECK(p.unit[ARI_UNIT_LOWLEVEL].mode == 0x00480002);
    CHECK(strcmp(p.unit[ARI_UNIT_LOWLEVEL].output, "ahi:0x000A0003,44100") == 0);

    /* Parsing again starts empty; bad lines are skipped and the first is
     * reported, with its reason. */
    CHECK(units("UNIT 7\nUNIT 2 RATE 1000\nUNIT 2 CHANNELS 99\nUNIT 2 MODE xyz\n"
                "UNIT 2 RATE\nUNIT 2 BOGUS 1\nSTREAM 2\nUNIT 3 RATE 22050\n") == 1);
    CHECK(strcmp(err, "the unit is 0 to 3 or LOWLEVEL") == 0);
    CHECK(p.unit[0].have == 0 && p.unit[2].have == 0);
    CHECK(p.unit[3].have == ARI_UNIT_RATE && p.unit[3].rate == 22050);
    CHECK(units("UNIT 1 RATE 99999\n") == 1 && strcmp(err, "value out of range") == 0);
    CHECK(units("UNIT 1 MODE 123456789\n") == 1 && strcmp(err, "the mode is a hex ID") == 0);
    CHECK(units("UNIT 1 RATE\n") == 1 && strcmp(err, "a value is missing") == 0);
    CHECK(units("UNIT 1 NOISE 3\n") == 1);
    CHECK(strcmp(err, "expected MODE, RATE, CHANNELS or OUTPUT") == 0);
    CHECK(units("UNIT\n") == 1);
    CHECK(units("UNIT LOWLEVEL CHANNELS 2\n") == 1);
    CHECK(strcmp(err, "CHANNELS is for units 0 to 3") == 0);
    CHECK(p.unit[ARI_UNIT_LOWLEVEL].have == 0);
    /* Nothing of an earlier parse is left in a unit that is not given. */
    CHECK(units("UNIT 0 MODE 1 OUTPUT old\n") == 0 && units("UNIT 1 RATE 11025\n") == 0);
    CHECK(p.unit[0].have == 0 && p.unit[0].mode == 0 && p.unit[0].output[0] == 0);
    CHECK(units("") == 0 && p.unit[3].have == 0);
}

static void test_ratesnap_pref(void)
{
    ari_prefs_init(&p);
    CHECK(settings("RATESNAP yes\n") == 0 && p.ratesnap == 1 && p.have == ARI_PREF_RATESNAP);
    CHECK(settings("RATESNAP=off\n") == 0 && p.ratesnap == 0 && p.have == ARI_PREF_RATESNAP);
    CHECK(settings("RATESNAP maybe\nHOLD 2\n") == 1);
    CHECK(strcmp(err, "RATESNAP is YES or NO") == 0);
    CHECK(p.have == ARI_PREF_HOLD && p.ratesnap == 0);
    CHECK(settings("") == 0 && p.have == 0);
}

static void test_debug_pref(void)
{
    ari_prefs_init(&p);
    CHECK(settings("DEBUG T:ARI.log\n") == 0 && p.have == ARI_PREF_DEBUG &&
          strcmp(p.debug, "T:ARI.log") == 0);
    CHECK(settings("debug=\"Work:ARI logs/ari.log\"\nHOLD 2\n") == 0 &&
          strcmp(p.debug, "Work:ARI logs/ari.log") == 0 && p.have == (ARI_PREF_DEBUG | ARI_PREF_HOLD));
    CHECK(settings("DEBUG YES\n") == 0 && strcmp(p.debug, "YES") == 0);
    CHECK(settings("DEBUG\n") == 1 && strcmp(err, "no value") == 0 && p.have == 0);
    CHECK(settings("DEBUG a b\n") == 1 && strcmp(err, "one value only") == 0);
}

static void test_settings(void)
{
    ari_prefs_init(&p);
    CHECK(settings("# ARI settings\n"
                   "OUTPUT ahi:0x000A0003,44100\n"
                   "output=paula   # Paula second\n"
                   "\n"
                   "RATE 44100\r\n"
                   "QUANTUM=20\n"
                   "MODE 14\n"
                   "AHEAD 3\n"
                   "HOLD 0\n"
                   "PRECEDENCE -90\n"
                   "DITHER yes") == 0);
    CHECK(p.n_outputs == 2);
    CHECK(strcmp(p.output[0], "ahi:0x000A0003,44100") == 0);
    CHECK(strcmp(p.output[1], "paula") == 0);
    CHECK(p.rate == 44100 && p.quantum_ms == 20 && p.mode == 14 && p.ahead == 3);
    CHECK(p.hold_s == 0 && p.precedence == -90 && p.dither == 1);
    CHECK(p.have == (ARI_PREF_RATE | ARI_PREF_QUANTUM | ARI_PREF_MODE | ARI_PREF_AHEAD |
                     ARI_PREF_HOLD | ARI_PREF_PRECEDENCE | ARI_PREF_DITHER));

    /* Parsing again replaces the settings; the bad lines are skipped and
     * the first is reported. */
    CHECK(settings("HOLD 5\nRATE 100\nFOO 1\nMODE 12\nDITHER maybe\nHOLD\n"
                   "OUTPUT \"file:RAM:a b.wav\"\nRATE 1 2\nOUTPUT \"x\n") == 2);
    CHECK(strcmp(err, "value out of range") == 0);
    CHECK(p.have == ARI_PREF_HOLD && p.hold_s == 5);
    CHECK(p.n_outputs == 1 && strcmp(p.output[0], "file:RAM:a b.wav") == 0);

    CHECK(settings("FOO 1\n") == 1 && strcmp(err, "unknown setting") == 0);
    CHECK(settings("HOLD\n") == 1 && strcmp(err, "no value") == 0);
    CHECK(settings("OUTPUT \"x\n") == 1 && strcmp(err, "no closing quote") == 0);
    CHECK(settings("HOLD 3601\n") == 1);
    CHECK(settings("PRECEDENCE -129\n") == 1);
    /* Only values some output accepts: a quantum of 2-200 ms, AHEAD 1-7. */
    CHECK(settings("QUANTUM 1\n") == 1 && strcmp(err, "value out of range") == 0);
    CHECK(settings("QUANTUM 2\nQUANTUM 200\n") == 0 && p.quantum_ms == 200);
    CHECK(settings("QUANTUM 201\n") == 1);
    CHECK(settings("AHEAD 7\n") == 0 && p.ahead == 7);
    CHECK(settings("AHEAD 8\n") == 1);
    CHECK(settings("AHEAD 0\n") == 1);
    CHECK(settings("OUTPUT a\nOUTPUT b\nOUTPUT c\nOUTPUT d\nOUTPUT e\nOUTPUT f\n"
                   "OUTPUT g\nOUTPUT h\nOUTPUT i\n") == 9);
    CHECK(p.n_outputs == ARI_PREFS_OUTPUTS);
    {
        char line[200];

        memset(line, 'x', sizeof(line));
        memcpy(line, "OUTPUT ", 7);
        CHECK(ari_prefs_parse_settings(&p, line, sizeof(line), err) == 1);
        CHECK(strcmp(err, "word too long") == 0);
    }
    CHECK(settings("") == 0 && p.have == 0 && p.n_outputs == 0);
}

static void test_gain(void)
{
    char buf[8];

    CHECK(gain("100") == 4096);
    CHECK(gain("100%") == 4096);
    CHECK(gain("50") == 2048);
    CHECK(gain("0") == 0);
    CHECK(gain("50.5") == 2068);
    CHECK(gain("799.9") == 32764);
    CHECK(gain("800") == 0xffffffffu);          /* above ARI_GAIN_MAX */
    CHECK(gain("-5") == 0xffffffffu);
    CHECK(gain("5.55") == 0xffffffffu);
    CHECK(gain("") == 0xffffffffu);
    CHECK(gain("abc") == 0xffffffffu);
    CHECK(gain("0dB") == 4096);
    CHECK(gain("+0dB") == 4096);
    CHECK(gain("-6dB") == 2053);                /* 4096 * 10^(-6/20) = 2052.9 */
    CHECK(gain("+6dB") == 8173);                /* 8172.6 */
    CHECK(gain("-20dB") == 410);                /* 409.6 */
    CHECK(gain("-3.5db") == 2738);              /* 2737.5 */
    CHECK(gain("+18dB") == 32536);              /* 32535.7 */
    CHECK(gain("+19dB") == 0xffffffffu);
    CHECK(gain("-60dB") == 4);
    CHECK(gain("-61dB") == 0xffffffffu);
    CHECK(gain("dB") == 0xffffffffu);

    ari_prefs_format_gain(4096, buf);
    CHECK(strcmp(buf, "100") == 0);
    ari_prefs_format_gain(0, buf);
    CHECK(strcmp(buf, "0") == 0);
    ari_prefs_format_gain(2068, buf);
    CHECK(strcmp(buf, "50.5") == 0);
    ari_prefs_format_gain(2053, buf);
    CHECK(strcmp(buf, "50.1") == 0);
    ari_prefs_format_gain(ARI_GAIN_MAX, buf);
    CHECK(strcmp(buf, "800") == 0);
    ari_prefs_format_gain(41, buf);
    CHECK(strcmp(buf, "1") == 0);
}

static void test_streams(void)
{
    const struct ari_prefs_stream *s;
    char buf[256];
    uint32_t n;

    ari_prefs_init(&p);
    CHECK(streams("\"AmigaAMP\" GAIN=80 MUTE=NO\n"
                  "HippoPlayer gain -6dB\n"
                  "\"AHI device unit\" MUTE=YES\n") == 0);
    CHECK(p.n_streams == 3);
    s = ari_prefs_find_stream(&p, "amigaamp");
    CHECK(s && s->has_gain && s->gain == 3277 && s->has_mute && !s->mute);
    s = ari_prefs_find_stream(&p, "HippoPlayer");
    CHECK(s && s->has_gain && s->gain == 2053 && !s->has_mute);
    s = ari_prefs_find_stream(&p, "AHI device unit");
    CHECK(s && !s->has_gain && s->has_mute && s->mute);
    CHECK(ari_prefs_find_stream(&p, "AHI") == NULL);

    /* A long name is kept to 31 characters, and matches by those. */
    CHECK(ari_prefs_set_stream(&p, "A player with a very long name - track 1", 1, 100, 0, 0));
    s = ari_prefs_find_stream(&p, "a player with a very long name - track 1");
    CHECK(s && s->gain == 100 && strlen(s->name) == ARI_NAME_LEN - 1);
    CHECK(ari_prefs_find_stream(&p, "A player with a very long name") == NULL);
    CHECK(ari_prefs_set_stream(&p, "A player with a very long name - track 2", 1, 200, 0, 0));
    CHECK(p.n_streams == 4 && s->gain == 200);   /* the same 31 characters */
    p.n_streams = 3;
    CHECK(ari_prefs_same_name("A player with a very long name - track 1",
                              "a PLAYER with a very long name "));
    CHECK(!ari_prefs_same_name("AmigaAMP", "AmigaAMP2"));
    CHECK(!ari_prefs_same_name("AmigaAM", "AmigaAMP"));

    CHECK(ari_prefs_set_stream(&p, "hippoplayer", 0, 0, 1, 1));
    CHECK(ari_prefs_set_stream(&p, "AriPlay", 1, 4096, 0, 0));
    CHECK(!ari_prefs_set_stream(&p, "", 1, 4096, 0, 0));
    CHECK(p.n_streams == 4);

    n = ari_prefs_write_streams(&p, buf, sizeof(buf));
    CHECK(n == strlen(buf));
    CHECK(strcmp(buf, "# ARI: settings kept per stream name\n"
                      "\"AmigaAMP\" GAIN=80 MUTE=NO\n"
                      "\"HippoPlayer\" GAIN=50.1 MUTE=YES\n"
                      "\"AHI device unit\" MUTE=YES\n"
                      "\"AriPlay\" GAIN=100\n") == 0);

    /* What it writes reads back the same. */
    CHECK(streams(buf) == 0 && p.n_streams == 4);
    s = ari_prefs_find_stream(&p, "HippoPlayer");
    CHECK(s && s->gain == 2052 && s->mute);

    /* Too small a buffer: truncated, terminated, and the full length. */
    CHECK(ari_prefs_write_streams(&p, buf, 10) == n);
    CHECK(strlen(buf) == 9);

    CHECK(streams("x GAIN=900\n") == 1 && strcmp(err, "bad gain") == 0);
    CHECK(streams("x LOUD=1\n") == 1 && strcmp(err, "expected GAIN or MUTE") == 0);
    CHECK(streams("x MUTE=perhaps\n") == 1);
    CHECK(streams("x GAIN\n") == 1);
    CHECK(p.n_streams == 0);
}

static void test_full(void)
{
    char text[64 * 40];
    uint32_t i, n = 0;

    for (i = 0; i < ARI_PREFS_STREAMS + 1; i++) {
        text[n++] = 's';
        text[n++] = (char)('A' + i / 26);
        text[n++] = (char)('a' + i % 26);
        text[n++] = '\n';
    }
    CHECK(ari_prefs_parse_streams(&p, text, n, err) == ARI_PREFS_STREAMS + 1);
    CHECK(strcmp(err, "too many streams") == 0);
    CHECK(p.n_streams == ARI_PREFS_STREAMS);
}

/* The one yes/no reading the files, AriCtl and AriMixer share. */
static void test_bool(void)
{
    uint32_t v = 7;

    CHECK(ari_prefs_parse_bool("YES", &v) && v == 1);
    CHECK(ari_prefs_parse_bool("on", &v) && v == 1);
    CHECK(ari_prefs_parse_bool("1", &v) && v == 1);
    CHECK(ari_prefs_parse_bool("No", &v) && v == 0);
    CHECK(ari_prefs_parse_bool("OFF", &v) && v == 0);
    CHECK(ari_prefs_parse_bool("0", &v) && v == 0);
    v = 7;
    CHECK(!ari_prefs_parse_bool("FALSE", &v) && v == 7);
    CHECK(!ari_prefs_parse_bool("", &v));
    CHECK(!ari_prefs_parse_bool("NO ", &v));
    CHECK(!ari_prefs_parse_bool("YESS", &v));
}

int main(void)
{
    test_settings();
    test_ratesnap_pref();
    test_debug_pref();
    test_units();
    test_bool();
    test_gain();
    test_streams();
    test_full();
    return TEST_RESULT();
}
