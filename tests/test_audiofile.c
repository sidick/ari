/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/audiofile.h>
#include <ari/core/engine.h>
#include <ari/core/swap.h>

#include "test.h"

/* ---- an in-memory file -------------------------------------------------- */

struct mem {
    uint8_t buf[2048];
    uint32_t size, pos;
};

static int32_t m_read(void *ctx, void *dst, uint32_t n)
{
    struct mem *m = ctx;

    if (m->pos >= m->size)
        return 0;
    if (n > m->size - m->pos)
        n = m->size - m->pos;
    if (n > 5)
        n = 5;                  /* short reads, as a slow device might */
    memcpy(dst, m->buf + m->pos, n);
    m->pos += n;
    return (int32_t)n;
}

static int32_t m_seek(void *ctx, uint32_t offset)
{
    struct mem *m = ctx;

    if (offset > m->size)
        return -1;
    m->pos = offset;
    return 0;
}

static struct mem file;
static const struct ari_reader rd = { &file, m_read, m_seek };

static void put(const void *p, uint32_t n)
{
    memcpy(file.buf + file.size, p, n);
    file.size += n;
}

static void put_le(uint32_t v, int bytes)
{
    while (bytes--) {
        file.buf[file.size++] = (uint8_t)v;
        v >>= 8;
    }
}

static void put_be(uint32_t v, int bytes)
{
    while (bytes--)
        file.buf[file.size++] = (uint8_t)(v >> (bytes * 8));
}

/* A WAV with a fmt chunk of fmt_size bytes (16, 18 or 40), an odd-sized
 * chunk before the data, and the given data. */
static void make_wav(uint16_t tag, uint32_t fmt_size, uint32_t channels, uint32_t rate,
                     uint32_t bits, const void *data, uint32_t bytes)
{
    file.size = file.pos = 0;
    put("RIFF", 4);
    put_le(4 + 8 + fmt_size + 8 + 4 + 8 + bytes, 4);
    put("WAVEfmt ", 8);
    put_le(fmt_size, 4);
    put_le(tag, 2);
    put_le(channels, 2);
    put_le(rate, 4);
    put_le(rate * channels * bits / 8, 4);
    put_le(channels * bits / 8, 2);
    put_le(bits, 2);
    if (fmt_size >= 18)
        put_le(fmt_size - 18, 2);
    if (fmt_size == 40) {
        put_le(bits, 2);
        put_le(3, 4);
        put_le(1, 2);           /* KSDATAFORMAT_SUBTYPE_PCM */
        put("\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 14);
    }
    put("junk", 4);
    put_le(3, 4);
    put("abc\0", 4);            /* 3 bytes and the pad */
    put("data", 4);
    put_le(bytes, 4);
    put(data, bytes);
}

static void test_wav16(void)
{
    static const uint8_t d[] = { 0x01, 0x80, 0xff, 0x7f, 0x34, 0x12, 0xcc, 0xed };
    struct ari_audio_info info;
    int16_t s[8];

    make_wav(1, 16, 2, 22050, 16, d, sizeof(d));
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.container == ARI_AF_WAV && info.format == ARI_FMT_S16_STEREO);
    CHECK(info.rate == 22050 && info.frames == 2 && info.gain == 4096);
    CHECK(ari_audio_read(&rd, &info, 0, s, 4) == 2);
    CHECK(s[0] == -32767 && s[1] == 32767 && s[2] == 0x1234 && s[3] == -4660);
    CHECK(ari_audio_read(&rd, &info, 1, s, 4) == 1 && s[0] == 0x1234);
    CHECK(ari_audio_read(&rd, &info, 2, s, 4) == 0);

    make_wav(0xfffe, 40, 1, 44100, 16, d, 6);
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.format == ARI_FMT_S16_MONO && info.frames == 3);
}

static void test_wav8(void)
{
    static const uint8_t d[] = { 0x00, 0x80, 0xff };
    struct ari_audio_info info;
    int8_t s[4];

    make_wav(1, 18, 1, 8000, 8, d, sizeof(d));
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.format == ARI_FMT_S8_MONO && info.frames == 3);
    CHECK(ari_audio_read(&rd, &info, 0, s, 3) == 3);
    CHECK(s[0] == -128 && s[1] == 0 && s[2] == 127);
}

static void test_wav_refused(void)
{
    static const uint8_t d[8];
    struct ari_audio_info info;

    make_wav(3, 16, 2, 22050, 32, d, sizeof(d));       /* float */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_wav(1, 16, 2, 22050, 24, d, 6);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_wav(1, 16, 3, 22050, 16, d, 6);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_wav(1, 16, 2, 200000, 16, d, 8);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_wav(1, 16, 2, 22050, 16, d, 8);
    file.size = 46;                     /* cut in the junk chunk's body (44..47) */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EREAD);
    make_wav(0xfffe, 40, 2, 22050, 16, d, 8);
    file.buf[20 + 24] = 3;              /* EXTENSIBLE, float subformat */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_wav(1, 16, 2, 22050, 16, d, 8);
    memcpy(file.buf, "XXXX", 4);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EUNKNOWN);
}

/* A writer that cannot seek back leaves the RIFF and data sizes 0 or ~0:
 * the data runs to the end of the file. With a real RIFF size, a data size
 * of 0 is an empty chunk. */
static void test_wav_streamed(void)
{
    static const uint8_t d[8];
    struct ari_audio_info info;
    int16_t s[8];

    make_wav(1, 16, 2, 22050, 16, d, sizeof(d));
    memset(file.buf + 4, 0, 4);
    memset(file.buf + file.size - 12, 0, 4);
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames > 0x10000000u);
    CHECK(ari_audio_read(&rd, &info, 0, s, 8) == 2);
    memset(file.buf + 4, 0xff, 4);
    memset(file.buf + file.size - 12, 0xff, 4);
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(ari_audio_read(&rd, &info, 0, s, 8) == 2);

    make_wav(1, 16, 2, 22050, 16, d, 0);
    put("LIST", 4);
    put_le(8, 4);
    put("INFOabcd", 8);
    file.buf[4] += 16;
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 0);
}

/* A chunk size that would wrap the position back to the start ends the
 * walk instead of looping. */
static void test_wrap(void)
{
    struct ari_audio_info info;

    file.size = file.pos = 0;
    put("RIFF", 4);
    put_le(0xfffffff7u, 4);
    put("WAVEJUNK", 8);
    put_le(0xffffffebu, 4);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EREAD);

    file.size = file.pos = 0;
    put("FORM", 4);
    put_be(0xfffffff7u, 4);
    put("8SVXJUNK", 8);
    put_be(0xffffffebu, 4);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EREAD);
}

static void make_8svx(uint32_t chan, uint32_t compression, uint32_t volume,
                      const void *body, uint32_t bytes, uint32_t oneshot)
{
    file.size = file.pos = 0;
    put("FORM", 4);
    put_be(4 + 8 + 20 + (chan ? 12 : 0) + 8 + bytes + (bytes & 1), 4);
    put("8SVXVHDR", 8);
    put_be(20, 4);
    put_be(oneshot, 4);
    put_be(0, 4);
    put_be(32, 4);
    put_be(16000, 2);
    put_be(1, 1);
    put_be(compression, 1);
    put_be(volume, 4);
    if (chan) {
        put("CHAN", 4);
        put_be(4, 4);
        put_be(chan, 4);
    }
    put("BODY", 4);
    put_be(bytes, 4);
    put(body, bytes);
    if (bytes & 1)
        put("", 1);
}

static void test_8svx(void)
{
    static const int8_t body[] = { 1, 2, 3, 4, 5, -1, -2, -3, -4, -5 };
    struct ari_audio_info info;
    int8_t s[16];

    make_8svx(0, 0, 0x10000, body, 5, 5);
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.container == ARI_AF_8SVX && info.format == ARI_FMT_S8_MONO);
    CHECK(info.rate == 16000 && info.frames == 5 && info.gain == 4096);
    CHECK(ari_audio_read(&rd, &info, 1, s, 16) == 4 && s[0] == 2 && s[3] == 5);

    make_8svx(6, 0, 0x8000, body, 10, 5);
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.format == ARI_FMT_S8_STEREO && info.frames == 5 && info.gain == 2048);
    CHECK(ari_audio_read(&rd, &info, 0, s, 5) == 5);
    CHECK(s[0] == 1 && s[1] == -1 && s[8] == 5 && s[9] == -5);
    CHECK(ari_audio_read(&rd, &info, 3, s, 5) == 2 && s[0] == 4 && s[1] == -4);

    /* Cut after 3 of the right channel's 5 bytes: the split stays at 5. */
    make_8svx(6, 0, 0x10000, body, 10, 5);
    file.size -= 2;
    file.buf[7] -= 2;
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 3);
    CHECK(ari_audio_read(&rd, &info, 0, s, 5) == 3);
    CHECK(s[0] == 1 && s[1] == -1 && s[4] == 3 && s[5] == -3);

    make_8svx(0, 0, 0x10000, body, 9, 0);           /* one-shot 0: the BODY */
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 9);
    make_8svx(0, 1, 0x10000, body, 10, 10);         /* Fibonacci delta */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
}

static void test_wav_writer(void)
{
    int16_t s[4] = { 1, -2, 0x1234, -32768 };
    struct ari_audio_info info;
    int16_t back[4];

    file.size = file.pos = 0;
    ari_wav_header(file.buf, 32000, 2, sizeof(s));
    file.size = ARI_WAV_HEADER_SIZE;
    ari_wav_s16le(s, 4);
    put(s, sizeof(s));
    CHECK(file.buf[44] == 1 && file.buf[45] == 0 && file.buf[46] == 0xfe);
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.format == ARI_FMT_S16_STEREO && info.rate == 32000 && info.frames == 2);
    CHECK(ari_audio_read(&rd, &info, 0, back, 2) == 2);
    CHECK(back[0] == 1 && back[1] == -2 && back[2] == 0x1234 && back[3] == -32768);
}

/* The little-endian word decode, at every length and both word
 * alignments, with the bytes round it left alone. */
static void test_le16_decode(void)
{
    static uint32_t raw[80];
    uint8_t keep[sizeof(raw)];
    uint32_t n, off, i;

    for (n = 0; n < 70; n++)
        for (off = 0; off < 2; off++) {
            uint8_t *start = (uint8_t *)raw + 2 * off;      /* long, then word aligned */
            int ok = 1;

            for (i = 0; i < sizeof(raw); i++)
                ((uint8_t *)raw)[i] = (uint8_t)(i * 37 + n * 11 + 5);
            memcpy(keep, raw, sizeof(raw));
            ari_le16_decode(start, n);
            for (i = 0; i < sizeof(raw); i++) {
                int in = i >= 2 * off && i < 2 * off + 2 * n;

                if (in) {
                    uint32_t w = (i - 2 * off) / 2;
                    int16_t want = (int16_t)(keep[2 * off + 2 * w] | keep[2 * off + 2 * w + 1] << 8);

                    if (((int16_t *)start)[w] != want)
                        ok = 0;
                } else if (((uint8_t *)raw)[i] != keep[i]) {
                    ok = 0;
                }
            }
            CHECK(ok);
        }
}

/* The 80-bit extended sample rate: 22050 is 0x400d, 0x562200... */
static void put_rate(uint32_t rate)
{
    uint32_t e = 0x3fff + 31, m = rate;

    if (!m) {                                   /* an invalid one */
        put_be(0, 2);
        put_be(0, 4);
        put_be(0, 4);
        return;
    }
    while (!(m & 0x80000000u)) {                /* normalise */
        m <<= 1;
        e--;
    }
    put_be(e, 2);
    put_be(m, 4);
    put_be(0, 4);
}

/* An AIFF: a NAME chunk of odd size first, COMM, then SSND with an offset. */
static void make_aiff(uint32_t channels, uint32_t frames, uint32_t bits, uint32_t rate,
                      uint32_t offset, const void *data, uint32_t bytes)
{
    file.size = file.pos = 0;
    put("FORM", 4);
    put_be(4 + 8 + 4 + 8 + 18 + 8 + 8 + offset + bytes, 4);
    put("AIFF", 4);
    put("NAME", 4);
    put_be(3, 4);
    put("abc\0", 4);                            /* 3 bytes and the pad */
    put("COMM", 4);
    put_be(18, 4);
    put_be(channels, 2);
    put_be(frames, 4);
    put_be(bits, 2);
    put_rate(rate);
    put("SSND", 4);
    put_be(8 + offset + bytes, 4);
    put_be(offset, 4);
    put_be(0, 4);
    while (offset--)
        put_be(0xee, 1);
    put(data, bytes);
}

static void test_aiff(void)
{
    static const uint8_t d16[] = { 0x80, 0x01, 0x7f, 0xff, 0x12, 0x34, 0xed, 0xcc };
    static const uint8_t d8[] = { 0x80, 0x7f, 0x00, 0xff, 0x40 };
    struct ari_audio_info info;
    int16_t s[8];
    int8_t b[8];
    uint32_t rate, i;

    make_aiff(2, 2, 16, 22050, 0, d16, sizeof(d16));
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.container == ARI_AF_AIFF && info.format == ARI_FMT_S16_STEREO);
    CHECK(info.rate == 22050 && info.frames == 2 && info.gain == 4096);
    CHECK(ari_audio_read(&rd, &info, 0, s, 4) == 2);
    CHECK(s[0] == -32767 && s[1] == 32767 && s[2] == 0x1234 && s[3] == -4660);
    CHECK(ari_audio_read(&rd, &info, 1, s, 4) == 1 && s[0] == 0x1234);
    CHECK(ari_audio_read(&rd, &info, 2, s, 4) == 0);

    /* The SSND offset, an 8-bit mono file, and a frame count over what is there. */
    make_aiff(1, 9, 8, 44100, 3, d8, sizeof(d8));
    CHECK(ari_audio_open(&rd, &info) == 0);
    CHECK(info.format == ARI_FMT_S8_MONO && info.rate == 44100 && info.frames == 5);
    CHECK(ari_audio_read(&rd, &info, 0, b, 8) == 5);
    CHECK(b[0] == -128 && b[1] == 127 && b[2] == 0 && b[3] == -1 && b[4] == 64);

    /* Every whole rate round-trips through the extended float. */
    for (rate = 4000; rate <= 96000; rate += 1) {
        make_aiff(1, 1, 8, rate, 0, d8, 1);
        if (ari_audio_open(&rd, &info) != 0 || info.rate != rate) {
            CHECK(0);
            break;
        }
    }

    /* Refused: an invalid rate, 24 bits, three channels, a missing COMM, AIFC. */
    make_aiff(1, 1, 8, 0, 0, d8, 1);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_aiff(1, 1, 24, 22050, 0, d16, 3);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_aiff(3, 1, 8, 22050, 0, d8, 3);
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
    make_aiff(1, 1, 8, 22050, 0, d8, 1);
    for (i = 0; i + 4 < file.size; i++)
        if (memcmp(file.buf + i, "COMM", 4) == 0)
            file.buf[i + 3] = 'X';              /* no COMM: the walk runs out */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EREAD);
    make_aiff(1, 1, 8, 22050, 0, d8, 1);
    file.buf[8 + 3] = 'C';                      /* FORM AIFC */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EUNKNOWN);

    /* A rate with a fraction, 22050.5, is refused (the exponent is for 22050.5). */
    make_aiff(1, 1, 8, 22050, 0, d8, 1);
    for (i = 0; i + 4 < file.size; i++)
        if (memcmp(file.buf + i, "COMM", 4) == 0)
            file.buf[i + 8 + 2 + 4 + 2 + 10 - 1] |= 1;  /* a bit in the low mantissa word */
    CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);

    /* SSND before COMM is as good. */
    make_aiff(2, 2, 16, 22050, 0, d16, sizeof(d16));
    {
        uint8_t keep[2048], comm[26], ssnd[8 + 8 + sizeof(d16)];
        uint32_t head = 12 + 8 + 4;             /* FORM, NAME and its body and pad */

        memcpy(keep, file.buf, file.size);
        memcpy(comm, keep + head, 26);
        memcpy(ssnd, keep + head + 26, sizeof(ssnd));
        memcpy(file.buf + head, ssnd, sizeof(ssnd));
        memcpy(file.buf + head + sizeof(ssnd), comm, 26);
        CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 2 && info.rate == 22050);
        CHECK(ari_audio_read(&rd, &info, 0, s, 4) == 2 && s[2] == 0x1234);
    }

    /* A FORM ending inside the SSND header, and an offset that wraps. */
    make_aiff(2, 2, 16, 22050, 0, d16, sizeof(d16));
    for (i = 0; i + 4 < file.size; i++)
        if (memcmp(file.buf + i, "SSND", 4) == 0) {
            uint32_t at = i;

            file.buf[7] = (uint8_t)(at + 8 + 4 - 8);    /* FORM size: end 4 bytes into it */
            CHECK(ari_audio_open(&rd, &info) != 0);
            file.buf[7] = (uint8_t)(file.size - 8);
            file.buf[at + 8] = 0xff;                    /* an offset of ~4G */
            file.buf[at + 9] = 0xff;
            CHECK(ari_audio_open(&rd, &info) == ARI_AF_EFORMAT);
            break;
        }

    /* More frames declared than the SSND holds: the SSND's size rules; a
     * file physically cut short reads fewer frames, not an error. */
    make_aiff(2, 4, 16, 22050, 0, d16, sizeof(d16));
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 2);
    file.size -= 3;
    CHECK(ari_audio_open(&rd, &info) == 0 && info.frames == 2);
    CHECK(ari_audio_read(&rd, &info, 0, s, 4) == 1 && s[0] == -32767);
}

int main(void)
{
    test_aiff();
    test_le16_decode();
    test_wav16();
    test_wav8();
    test_wav_refused();
    test_wav_streamed();
    test_wrap();
    test_8svx();
    test_wav_writer();
    if (!test_failures)
        printf("test_audiofile: all passed\n");
    return TEST_RESULT();
}
