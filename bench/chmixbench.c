/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * chmixbench PASSES [VOICES [TYPE [FREQ [HIFI [c]]]]]
 *
 * The channel mixer alone (core/src/chmix.c), as ahi.device would run it:
 * VOICES channels (default 4) each looping a one-second sound of TYPE
 * (s16s default, s16m, s8s, s8m) at FREQ Hz (default 44100), mixed to a
 * 22,050 Hz output in 441-frame passes, then the 16-bit output stage;
 * HIFI 0 plays the nearest frame instead of interpolating. The
 * same load as docs/phase0/ahi-mixer-cost.md measured for AHI 4.18. No OS
 * calls in the loop, so volamos --clock-mhz gives cycles per pass.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ari/core/chmix.h>

#define OUT_RATE 22050
#define QUANTUM  441
#define MAXVOICES 16

static int16_t snd[44100 * 2];
static int32_t acc[QUANTUM * 2];
static int16_t out[QUANTUM * 2];
static struct ari_channel ch[MAXVOICES];
static struct ari_ch_sound sounds[1];

int main(int argc, char **argv)
{
    long passes = argc > 1 ? atol(argv[1]) : 100;
    unsigned voices = argc > 2 ? (unsigned)atoi(argv[2]) : 4;
    const char *type = argc > 3 ? argv[3] : "s16s";
    uint32_t freq = argc > 4 ? (uint32_t)atol(argv[4]) : 44100;
    int hifi = argc > 5 ? atoi(argv[5]) : 1;
    const struct ari_mix_ops *ops = argc > 6 && !strcmp(argv[6], "c") ? &ari_mix_ops_c
                                                                      : ARI_MIX_OPS_BEST;
    unsigned t = !strcmp(type, "s16s") ? ARI_CHS_S16 : !strcmp(type, "s16m") ? ARI_CHS_M16
               : !strcmp(type, "s8s") ? ARI_CHS_S8 : ARI_CHS_M8;
    uint32_t frames = 44100;            /* one second at 44.1 kHz */
    struct ari_chmix cm;
    unsigned c;
    long i;
    int32_t sum = 0;

    if (voices > MAXVOICES)
        voices = MAXVOICES;
    for (i = 0; i < 44100 * 2; i++)
        snd[i] = (int16_t)(i * 37);
    if (!voices || ari_chmix_init(&cm, ops, OUT_RATE, 4096 / voices, ch,
                                  (uint16_t)voices, sounds, 1)) {
        printf("chmixbench: setup failed\n");
        return 20;
    }
    cm.hifi = (uint8_t)hifi;
    ari_chmix_load(&cm, 0, (uint8_t)t, snd, frames);
    for (c = 0; c < voices; c++) {
        ari_chmix_set_vol(&cm, (uint16_t)c, 0x10000, 0x8000, ARI_CH_IMM);
        ari_chmix_set_freq(&cm, (uint16_t)c, freq, ARI_CH_IMM);
        ari_chmix_set_sound(&cm, (uint16_t)c, 0, 0, (int32_t)frames, ARI_CH_IMM);
    }
    for (i = 0; i < passes; i++) {
        memset(acc, 0, sizeof(acc));
        ari_chmix_mix(&cm, acc, QUANTUM);
        ari_out_s16(out, acc, QUANTUM);
        sum += out[(i * 7) % (QUANTUM * 2)];
    }
    printf("chmixbench: %ld passes, %u voices, checksum %ld\n", passes, voices, (long)sum);
    return 0;
}
