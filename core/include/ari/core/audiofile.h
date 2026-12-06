/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_AUDIOFILE_H
#define ARI_CORE_AUDIOFILE_H

/*
 * Sound file readers (WAV PCM and IFF 8SVX) and a WAV header writer, for
 * the play tool and the file output. Byte-level and endian-neutral; file
 * access goes through the caller's read and seek callbacks.
 *
 * WAV: PCM (format 1) or WAVE_FORMAT_EXTENSIBLE with the PCM subformat,
 * 8-bit (unsigned) or 16-bit (little-endian), mono or stereo.
 * 8SVX: uncompressed, mono or stereo (CHAN 6, the left channel's samples
 * then the right's in BODY); with several octaves only the first is read,
 * one-shot and repeat parts together.
 */

#include <stdint.h>

struct ari_reader {
    void *ctx;
    /* Read up to n bytes; return the count read, 0 at the end, < 0 on error. */
    int32_t (*read)(void *ctx, void *buf, uint32_t n);
    /* Move to an absolute offset; 0 on success. */
    int32_t (*seek)(void *ctx, uint32_t offset);
};

#define ARI_AF_WAV   1
#define ARI_AF_8SVX  2

/* Results: 0, or one of these. */
#define ARI_AF_EREAD     (-1)   /* read or seek failed, or the file is short */
#define ARI_AF_EUNKNOWN  (-2)   /* neither WAV nor 8SVX */
#define ARI_AF_EFORMAT   (-3)   /* a WAV or 8SVX this reader does not take */

struct ari_audio_info {
    uint32_t container;         /* ARI_AF_ */
    uint32_t format;            /* ARI_FMT_ (engine.h) */
    uint32_t rate;
    uint32_t channels;
    uint32_t frames;
    uint32_t gain;              /* Q12: from the 8SVX volume, else 4096 */
    uint32_t data_offset;       /* first sample byte */
    uint32_t channel_bytes;     /* 8SVX stereo: bytes per channel block */
    uint8_t planar;             /* 8SVX stereo */
    uint8_t unsigned8;          /* WAV 8-bit */
    uint8_t little16;           /* WAV 16-bit */
};

/* Read the header from offset 0 and fill info. */
int32_t ari_audio_open(const struct ari_reader *r, struct ari_audio_info *info);

/* Read `frames` frames from frame `first` into dst as native signed samples,
 * interleaved, in info->format. Returns frames read (fewer at the end), or
 * ARI_AF_EREAD. */
int32_t ari_audio_read(const struct ari_reader *r, const struct ari_audio_info *info,
                       uint32_t first, void *dst, uint32_t frames);

/* A 44-byte canonical PCM WAV header for 16-bit samples. */
#define ARI_WAV_HEADER_SIZE 44
void ari_wav_header(uint8_t *hdr, uint32_t rate, uint32_t channels,
                    uint32_t data_bytes);

/* Store native 16-bit samples as little-endian, in place. */
void ari_wav_s16le(int16_t *samples, uint32_t count);

#endif
