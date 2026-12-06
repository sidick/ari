/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/audiofile.h>
#include <ari/core/engine.h>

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

int main(void)
{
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
