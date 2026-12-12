/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/audiofile.h>
#include <ari/core/engine.h>
#include <ari/core/swap.h>

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Read up to n bytes; returns the count read (short at the end) or -1. */
static int32_t read_n(const struct ari_reader *r, void *buf, uint32_t n)
{
    uint8_t *p = buf;
    uint32_t done = 0;

    while (done < n) {
        int32_t got = r->read(r->ctx, p + done, n - done);

        if (got < 0)
            return -1;
        if (got == 0)
            break;
        done += (uint32_t)got;
    }
    return (int32_t)done;
}

static int read_all(const struct ari_reader *r, void *buf, uint32_t n)
{
    return read_n(r, buf, n) == (int32_t)n;
}

static int32_t read_at(const struct ari_reader *r, uint32_t offset, void *buf, uint32_t n)
{
    if (r->seek(r->ctx, offset))
        return -1;
    return read_n(r, buf, n);
}

/* The end of a RIFF or FORM from its size field; a size of 0, ~0 or less
 * than the form type means a writer that could not seek back: unknown. */
static uint32_t form_end(uint32_t size, int *unknown)
{
    *unknown = size < 4 || size > 0xffffffffu - 8;
    return *unknown ? 0xffffffffu : size + 8;
}

/* Read the chunk header at *pos and move *pos past it. */
static int32_t chunk_header(const struct ari_reader *r, uint32_t *pos, uint32_t end,
                            int big, uint32_t *id, uint32_t *size)
{
    uint8_t h[8];

    if (end - *pos < 8 || r->seek(r->ctx, *pos) || !read_all(r, h, 8))
        return ARI_AF_EREAD;
    *id = be32(h);
    *size = big ? be32(h + 4) : le32(h + 4);
    *pos += 8;
    return 0;
}

/* Move *pos past a chunk body and its pad byte; never past end, so *pos
 * only grows. */
static int32_t chunk_skip(uint32_t *pos, uint32_t end, uint32_t size)
{
    if (size > end - *pos)
        return ARI_AF_EREAD;
    *pos += size;
    if ((size & 1) && *pos < end)
        (*pos)++;
    return 0;
}

static int set_format(struct ari_audio_info *info, uint32_t bits)
{
    if (info->channels < 1 || info->channels > 2 ||
        info->rate < ARI_RATE_MIN || info->rate > ARI_RATE_MAX)
        return ARI_AF_EFORMAT;
    if (bits == 8)
        info->format = info->channels == 2 ? ARI_FMT_S8_STEREO : ARI_FMT_S8_MONO;
    else if (bits == 16)
        info->format = info->channels == 2 ? ARI_FMT_S16_STEREO : ARI_FMT_S16_MONO;
    else
        return ARI_AF_EFORMAT;
    return 0;
}

/* Chunk walkers: from the first chunk to `end`, the end of the RIFF or FORM. */
static int32_t open_wav(const struct ari_reader *r, struct ari_audio_info *info,
                        uint32_t end, int unknown)
{
    uint32_t pos = 12, bits = 0, block = 0;
    int have_fmt = 0;
    uint8_t fmt[40];

    for (;;) {
        uint32_t id, size;
        int32_t err = chunk_header(r, &pos, end, 0, &id, &size);

        if (err)
            return err;
        if (id == 0x666d7420) {                 /* 'fmt ' */
            uint16_t tag;

            if (size < 16)
                return ARI_AF_EFORMAT;
            if (!read_all(r, fmt, size < 40 ? size : 40))
                return ARI_AF_EREAD;
            tag = le16(fmt);
            /* WAVE_FORMAT_EXTENSIBLE: the subformat GUID starts with the tag. */
            if (tag == 0xfffe)
                tag = size >= 40 ? le16(fmt + 24) : 0;
            if (tag != 1)
                return ARI_AF_EFORMAT;
            info->channels = le16(fmt + 2);
            info->rate = le32(fmt + 4);
            block = le16(fmt + 12);
            bits = le16(fmt + 14);
            have_fmt = 1;
        } else if (id == 0x64617461) {          /* 'data' */
            if (!have_fmt)
                return ARI_AF_EFORMAT;
            err = set_format(info, bits);
            if (err)
                return err;
            if (block != info->channels * bits / 8)
                return ARI_AF_EFORMAT;
            /* A writer that could not seek back leaves the sizes 0 or ~0:
             * the data runs to the end of the file. */
            if ((unknown && size == 0) || size > end - pos)
                size = end - pos;
            info->data_offset = pos;
            info->frames = size / block;
            info->unsigned8 = bits == 8;
            info->little16 = bits == 16;
            return 0;
        }
        err = chunk_skip(&pos, end, size);
        if (err)
            return err;
    }
}

static int32_t open_8svx(const struct ari_reader *r, struct ari_audio_info *info,
                         uint32_t end)
{
    uint32_t pos = 12, chan = 2, frames = 0;
    int have_vhdr = 0;
    uint8_t v[20];

    for (;;) {
        uint32_t id, size;
        int32_t err = chunk_header(r, &pos, end, 1, &id, &size);

        if (err)
            return err;
        if (id == 0x56484452) {                 /* 'VHDR' */
            uint32_t vol;

            if (size < 20)
                return ARI_AF_EFORMAT;
            if (!read_all(r, v, 20))
                return ARI_AF_EREAD;
            frames = be32(v) + be32(v + 4);     /* one-shot and repeat */
            info->rate = be16(v + 12);
            if (v[15] != 0)                     /* sCompression */
                return ARI_AF_EFORMAT;
            vol = be32(v + 16);                 /* Fixed 16.16, 0x10000 = full */
            info->gain = vol >= 0x80000 ? 32767 : vol >> 4;
            have_vhdr = 1;
        } else if (id == 0x4348414e && size >= 4) {     /* 'CHAN' */
            uint8_t c[4];

            if (!read_all(r, c, 4))
                return ARI_AF_EREAD;
            chan = be32(c);
        } else if (id == 0x424f4459) {          /* 'BODY' */
            uint32_t avail = end - pos;

            if (!have_vhdr)
                return ARI_AF_EFORMAT;
            info->channels = chan == 6 ? 2 : 1;
            err = set_format(info, 8);
            if (err)
                return err;
            /* The channel blocks split the BODY as declared; a cut file
             * only shortens the frames. */
            info->channel_bytes = size / info->channels;
            if (frames == 0 || frames > info->channel_bytes)
                frames = info->channel_bytes;
            if (info->channels == 2)
                avail = avail > info->channel_bytes ? avail - info->channel_bytes : 0;
            if (frames > avail)
                frames = avail;
            info->frames = frames;
            info->data_offset = pos;
            info->planar = info->channels == 2;
            return 0;
        }
        err = chunk_skip(&pos, end, size);
        if (err)
            return err;
    }
}

/* The sample rate of a COMM chunk: an 80-bit IEEE extended number, sign and
 * 15-bit exponent then a 64-bit mantissa with its leading one. Whole rates
 * from 1 to 2^31 only; anything else is 0. */
static uint32_t aiff_rate(const uint8_t *x)
{
    uint32_t e = be16(x), hi = be32(x + 2), lo = be32(x + 6), drop;

    if (e & 0x8000 || e < 0x3fff || e > 0x3fff + 31 || !(hi & 0x80000000u))
        return 0;
    drop = 31 - (e - 0x3fff);                   /* bits below the binary point */
    if (lo || (drop && hi << (32 - drop)))
        return 0;
    return hi >> drop;
}

/* Both chunks found: the data's place from the SSND's size and offset, the
 * declared end of the FORM and the frame count. */
static int32_t aiff_data(struct ari_audio_info *info, uint32_t end, uint32_t body,
                         uint32_t size, uint32_t offset, uint32_t frames, uint32_t bits)
{
    uint32_t avail, fs;
    int32_t err = set_format(info, bits);

    if (err)
        return err;
    if (offset > size - 8 || (uint64_t)body + 8 + offset > 0xffffffffu)
        return ARI_AF_EFORMAT;
    fs = info->channels * bits / 8;
    avail = end - body - 8;                     /* a cut file only shortens it */
    if (avail > size - 8)
        avail = size - 8;
    avail = avail > offset ? avail - offset : 0;
    if (frames > avail / fs)
        frames = avail / fs;
    info->frames = frames;
    info->data_offset = body + 8 + offset;
    info->big16 = bits == 16;
    return 0;
}

/* The chunks come in either order; the walk ends when it has both. */
static int32_t open_aiff(const struct ari_reader *r, struct ari_audio_info *info,
                         uint32_t end)
{
    uint32_t pos = 12, frames = 0, bits = 0;
    uint32_t body = 0, ssize = 0, offset = 0;
    int have_comm = 0, have_ssnd = 0;
    uint8_t c[18], s[8];

    for (;;) {
        uint32_t id, size;
        int32_t err = chunk_header(r, &pos, end, 1, &id, &size);

        if (err)
            return err;
        if (id == 0x434f4d4d && !have_comm) {   /* 'COMM' */
            if (size < 18)
                return ARI_AF_EFORMAT;
            if (!read_all(r, c, 18))
                return ARI_AF_EREAD;
            info->channels = be16(c);
            frames = be32(c + 2);
            bits = be16(c + 6);
            info->rate = aiff_rate(c + 8);
            have_comm = 1;
        } else if (id == 0x53534e44 && !have_ssnd) {    /* 'SSND' */
            if (size < 8 || end - pos < 8)
                return ARI_AF_EFORMAT;
            if (!read_all(r, s, 8))
                return ARI_AF_EREAD;
            offset = be32(s);
            body = pos;
            ssize = size;
            have_ssnd = 1;
        }
        if (have_comm && have_ssnd)
            return aiff_data(info, end, body, ssize, offset, frames, bits);
        err = chunk_skip(&pos, end, size);
        if (err)
            return err;
    }
}

int32_t ari_audio_open(const struct ari_reader *r, struct ari_audio_info *info)
{
    uint8_t h[12];
    uint32_t end;
    int unknown;

    memset(info, 0, sizeof(*info));
    info->gain = 4096;
    if (r->seek(r->ctx, 0) || !read_all(r, h, 12))
        return ARI_AF_EREAD;
    if (be32(h) == 0x52494646 && be32(h + 8) == 0x57415645) {       /* RIFF WAVE */
        end = form_end(le32(h + 4), &unknown);
        info->container = ARI_AF_WAV;
        return open_wav(r, info, end, unknown);
    }
    if (be32(h) == 0x464f524d && be32(h + 8) == 0x38535658) {       /* FORM 8SVX */
        end = form_end(be32(h + 4), &unknown);
        info->container = ARI_AF_8SVX;
        return open_8svx(r, info, end);
    }
    if (be32(h) == 0x464f524d && be32(h + 8) == 0x41494646) {       /* FORM AIFF */
        end = form_end(be32(h + 4), &unknown);
        info->container = ARI_AF_AIFF;
        return open_aiff(r, info, end);
    }
    return ARI_AF_EUNKNOWN;
}

int32_t ari_audio_read(const struct ari_reader *r, const struct ari_audio_info *info,
                       uint32_t first, void *dst, uint32_t frames)
{
    uint32_t fs = ari_format_frame_size(info->format), i;
    uint8_t *out = dst;
    int32_t got;

    if (first >= info->frames)
        return 0;
    if (frames > info->frames - first)
        frames = info->frames - first;
    if (frames > 0x7fffffffu / fs)
        frames = 0x7fffffffu / fs;

    if (info->planar) {
        /* The left block goes into the top half of dst in one read; the
         * right block comes through a small buffer, sequentially, and the
         * two interleave forward. Frame i writes dst[2i] and dst[2i + 1],
         * below the left samples still to come at dst[frames + j], j > i. */
        uint8_t tmp[128];
        uint32_t done = 0;

        got = read_at(r, info->data_offset + first, out + frames, frames);
        if (got < 0)
            return ARI_AF_EREAD;
        if ((uint32_t)got < frames) {       /* keep the left block at the top */
            memmove(out + (uint32_t)got, out + frames, (uint32_t)got);
            frames = (uint32_t)got;
        }
        if (r->seek(r->ctx, info->data_offset + info->channel_bytes + first))
            return ARI_AF_EREAD;
        while (done < frames) {
            uint32_t n = frames - done > sizeof(tmp) ? sizeof(tmp) : frames - done;

            got = read_n(r, tmp, n);
            if (got < 0)
                return ARI_AF_EREAD;
            for (i = 0; i < (uint32_t)got; i++) {
                out[2 * (done + i)] = out[frames + done + i];
                out[2 * (done + i) + 1] = tmp[i];
            }
            done += (uint32_t)got;
            if ((uint32_t)got < n)
                break;
        }
        return (int32_t)done;
    }

    got = read_at(r, info->data_offset + first * fs, dst, frames * fs);
    if (got < 0)
        return ARI_AF_EREAD;
    frames = (uint32_t)got / fs;
    if (info->unsigned8) {
        for (i = 0; i < frames * fs; i++)
            out[i] ^= 0x80;
    } else if (info->little16) {
        ari_le16_decode(dst, frames * fs / 2);
    } else if (info->big16) {
        ari_be16_decode(dst, frames * fs / 2);
    }
    return (int32_t)frames;
}

void ari_wav_header(uint8_t *h, uint32_t rate, uint32_t channels, uint32_t data_bytes)
{
    uint32_t block = channels * 2;

    memcpy(h, "RIFF", 4);
    put_le32(h + 4, data_bytes > 0xffffffffu - 36 ? 0xffffffffu : data_bytes + 36);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le32(h + 16, 16);
    h[20] = 1;                          /* PCM */
    h[21] = 0;
    h[22] = (uint8_t)channels;
    h[23] = 0;
    put_le32(h + 24, rate);
    put_le32(h + 28, rate * block);
    h[32] = (uint8_t)block;
    h[33] = 0;
    h[34] = 16;
    h[35] = 0;
    memcpy(h + 36, "data", 4);
    put_le32(h + 40, data_bytes);
}

void ari_wav_s16le(int16_t *samples, uint32_t count)
{
    uint8_t *p = (uint8_t *)samples;
    uint32_t i;

    for (i = 0; i < count; i++) {
        uint16_t v = (uint16_t)samples[i];

        p[2 * i] = (uint8_t)v;
        p[2 * i + 1] = (uint8_t)(v >> 8);
    }
}
