/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_AHIMODE_H
#define ARI_CORE_AHIMODE_H

/*
 * AHI audio mode files (DEVS:AudioModes/), for hosting AHI drivers
 * (docs/phase3.md). An IFF FORM AHIM holding:
 *   AUDN  the driver's base name, NUL-terminated ("toccata" for
 *         DEVS:AHI/toccata.audio);
 *   AUDD  optional driver data, opaque, passed as AHIDB_Data;
 *   AUDM  one per mode: a big-endian TagItem list ending in TAG_DONE.
 *         Tags with bit 15 set (AHI_TagBaseR) hold an offset from the
 *         start of the chunk instead of a pointer.
 * The parser checks everything a host relies on before it relocates a
 * mode's tags into a live list: whole chunks, terminated tag lists, and
 * offsets that name NUL-terminated strings inside their chunk.
 */

#include <stdint.h>

#define ARI_AHI_TAGBASE     0x80000000u         /* TAG_USER */
#define ARI_AHI_TAGBASE_R   0x80008000u         /* offsets into the chunk */
#define ARI_AHIDB_AUDIOID   (ARI_AHI_TAGBASE + 100)
#define ARI_AHIDB_STEREO    (ARI_AHI_TAGBASE + 105)
#define ARI_AHIDB_HIFI      (ARI_AHI_TAGBASE + 106)
#define ARI_AHIDB_NAME      (ARI_AHI_TAGBASE_R + 109)

#define ARI_AHI_MAX_MODES   32

struct ari_ahi_mode {
    uint32_t id;                /* AHIDB_AudioID */
    const uint8_t *chunk;       /* the AUDM body: its tag list */
    uint32_t size;
};

struct ari_ahi_file {
    char driver[32];            /* AUDN */
    const uint8_t *data;        /* AUDD body, or NULL */
    uint32_t data_size;
    uint32_t count;
    struct ari_ahi_mode modes[ARI_AHI_MAX_MODES];
};

/* Parse a mode file held in memory. 0 if it is not a valid AHIM file;
 * modes beyond ARI_AHI_MAX_MODES are ignored. */
int ari_ahi_parse(const uint8_t *file, uint32_t size, struct ari_ahi_file *out);

/* A mode's tag value, or `dflt` if the tag is absent. */
uint32_t ari_ahi_tag(const struct ari_ahi_mode *m, uint32_t tag, uint32_t dflt);

/* A string tag (AHI_TagBaseR) as a pointer into the chunk, or NULL. */
const char *ari_ahi_string(const struct ari_ahi_mode *m, uint32_t tag);

/* The mode with this ID, or NULL. */
const struct ari_ahi_mode *ari_ahi_find(const struct ari_ahi_file *f, uint32_t id);

#endif
