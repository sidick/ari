/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_PREFS_H
#define ARI_CORE_PREFS_H

/*
 * ARI's prefs files (userdocs/Settings-Reference.md), text, one entry per
 * line, '#' to the end of a line a comment. Words are separated by
 * blanks or '='; a word in double quotes may hold either.
 *
 *   ENV:ARI/Settings   the server's settings, its own keywords:
 *                        OUTPUT ahi:0x000A0003,44100
 *                        OUTPUT paula
 *                        RATE 22050   QUANTUM 10   HOLD 3   DITHER YES   RATESNAP YES
 *                        MODE 14      AHEAD 2      PRECEDENCE -90   DEBUG T:ARI.log
 *                      OUTPUT lines in order; the first is the default.
 *   ENV:ARI/Streams    settings kept per stream name:
 *                        "AmigaAMP" GAIN=80 MUTE=NO
 *   ENV:ARI/Units      ahi.device's units and its low-level interface:
 *                        UNIT 0 MODE=00480003 RATE=44100 CHANNELS=4 OUTPUT=paula
 *                        UNIT LOWLEVEL MODE=00480001 RATE=22050
 *
 * Gains are written as a percentage ("80", "80%", "50.5") or in decibels
 * ("-6dB", "+3.5dB"), and held as Q12 (4096 is unity).
 */

#include <stdint.h>

#include <ari/core/engine.h>

/* Limits the outputs hold settings to, so the Settings file accepts only
 * what some output will open: a quantum (the null and file outputs take
 * up to ARI_QUANTUM_MAX_MS, Paula and hosted AHI drivers up to
 * ARI_QUANTUM_DEV_MAX_MS), and the Paula output's blocks mixed ahead. */
#define ARI_QUANTUM_MIN_MS      2
#define ARI_QUANTUM_MAX_MS      200
#define ARI_QUANTUM_DEV_MAX_MS  100
#define ARI_AHEAD_MAX           7

#define ARI_PREFS_OUTPUTS   8
#define ARI_PREFS_SPEC_LEN  64
#define ARI_PREFS_STREAMS   32

/* ahi.device's units: 0 to 3, and the low-level interface (AHI_NO_UNIT),
 * whose entry gives the defaults for AHI_DEFAULT_ID and AHI_DEFAULT_FREQ. */
#define ARI_PREFS_UNITS     5
#define ARI_UNIT_LOWLEVEL   4
#define ARI_UNIT_RATE_MIN   8000
#define ARI_UNIT_RATE_MAX   48000
#define ARI_UNIT_CHANNELS_MAX 32

/* Entries present (ari_prefs_unit.have). */
#define ARI_UNIT_MODE       (1u << 0)
#define ARI_UNIT_RATE       (1u << 1)
#define ARI_UNIT_CHANNELS   (1u << 2)
#define ARI_UNIT_OUTPUT     (1u << 3)

/* Settings present (ari_prefs.have). */
#define ARI_PREF_RATE       (1u << 0)
#define ARI_PREF_QUANTUM    (1u << 1)
#define ARI_PREF_MODE       (1u << 2)
#define ARI_PREF_AHEAD      (1u << 3)
#define ARI_PREF_HOLD       (1u << 4)
#define ARI_PREF_PRECEDENCE (1u << 5)
#define ARI_PREF_DITHER     (1u << 6)
#define ARI_PREF_RATESNAP   (1u << 7)
#define ARI_PREF_DEBUG      (1u << 8)

struct ari_prefs_stream {
    char name[ARI_NAME_LEN];
    uint32_t gain;              /* Q12, if has_gain */
    uint8_t has_gain, mute, has_mute;
};

struct ari_prefs_unit {
    uint32_t have;
    uint32_t mode;              /* an AHI audio mode ID */
    uint32_t rate;              /* Hz */
    uint32_t channels;          /* how many a write is scaled by (devices only) */
    char output[ARI_NAME_LEN];  /* an output's name; empty is the default output */
};

struct ari_prefs {
    /* Settings */
    uint32_t have;
    uint32_t rate, quantum_ms, mode, ahead, hold_s, dither, ratesnap;
    int32_t precedence;
    uint32_t n_outputs;
    char output[ARI_PREFS_OUTPUTS][ARI_PREFS_SPEC_LEN];
    char debug[ARI_PREFS_SPEC_LEN];     /* the event log: a path, YES or NO */
    /* Streams */
    uint32_t n_streams;
    struct ari_prefs_stream stream[ARI_PREFS_STREAMS];
    /* Units */
    struct ari_prefs_unit unit[ARI_PREFS_UNITS];
};

void ari_prefs_init(struct ari_prefs *p);

/* Parse a Settings or a Streams file, replacing what p held of that kind.
 * Bad lines are skipped; the result is the number of the first (from 1),
 * with what is wrong in err, or 0 if every line was good. */
uint32_t ari_prefs_parse_settings(struct ari_prefs *p, const char *text, uint32_t len,
                                  char err[64]);
uint32_t ari_prefs_parse_streams(struct ari_prefs *p, const char *text, uint32_t len,
                                 char err[64]);

/* Parse a Units file, replacing the unit entries. Same results as above. */
uint32_t ari_prefs_parse_units(struct ari_prefs *p, const char *text, uint32_t len,
                               char err[64]);

/* A stream's entry by name, ignoring ASCII case and anything past the
 * ARI_NAME_LEN - 1 characters a name is kept to; NULL if none. */
const struct ari_prefs_stream *ari_prefs_find_stream(const struct ari_prefs *p,
                                                     const char *name);

/* Do two names match as the server keeps them: ignoring ASCII case and
 * anything past ARI_NAME_LEN - 1 characters? */
int ari_prefs_same_name(const char *a, const char *b);

/* Add or update a stream's entry. 0 if the table is full or the name empty. */
int ari_prefs_set_stream(struct ari_prefs *p, const char *name,
                         int has_gain, uint32_t gain, int has_mute, int mute);

/* The Streams file for p into buf (NUL-terminated if size allows). Returns
 * the length the whole file needs, without the NUL. */
uint32_t ari_prefs_write_streams(const struct ari_prefs *p, char *buf, uint32_t size);

/* A yes or no: YES, ON or 1, NO, OFF or 0, ignoring case. 0 if neither. */
int ari_prefs_parse_bool(const char *s, uint32_t *v);

/* A gain word as above to Q12. 0 if malformed or above ARI_GAIN_MAX. */
int ari_prefs_parse_gain(const char *s, uint32_t *q12);

/* A Q12 gain as a percentage with one decimal ("80", "50.1"); buf holds 8. */
void ari_prefs_format_gain(uint32_t q12, char buf[8]);

#endif
