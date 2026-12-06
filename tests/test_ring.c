/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <stdlib.h>
#include <string.h>

#include <ari/core/overload.h>
#include <ari/core/ring.h>

#include "test.h"

static uint32_t rng = 1;

static uint32_t next(uint32_t n)
{
    rng = rng * 1664525 + 1013904223;
    return (rng >> 8) % n;
}

static void test_size_for(void)
{
    CHECK(ari_ring_size_for(0, 4) == 4);
    CHECK(ari_ring_size_for(5, 1) == 8);
    CHECK(ari_ring_size_for(4096, 4) == 4096);
    CHECK(ari_ring_size_for(4097, 2) == 8192);
    CHECK(ari_ring_size_for(0x40000001u, 4) == 0);
}

/* Full, empty and wrap, with indices started near 2^32 so they wrap too. */
static void test_edges(void)
{
    struct ari_ring *r = calloc(1, sizeof(*r) + 16);
    uint8_t in[16], out[16];
    const uint8_t *rp;
    uint8_t *wp;
    uint32_t i;

    for (i = 0; i < 16; i++)
        in[i] = (uint8_t)(i + 1);
    ari_ring_init(r, 16, 2, 8);
    r->write = r->read = 0xfffffff8u;
    CHECK(ari_ring_fill(r) == 0 && ari_ring_space(r) == 16);
    CHECK(ari_ring_read_span(r, &rp) == 0);
    CHECK(ari_ring_write_span(r, &wp) == 8);     /* to the end of the data */
    CHECK(ari_ring_write(r, in, 20) == 16);
    CHECK(ari_ring_fill(r) == 16 && ari_ring_space(r) == 0);
    CHECK(ari_ring_write(r, in, 2) == 0);
    CHECK(r->write == 8);
    ari_ring_peek(r, 0, out, 16);
    CHECK(memcmp(in, out, 16) == 0);
    ari_ring_peek(r, 6, out, 4);
    CHECK(memcmp(in + 6, out, 4) == 0);
    CHECK(ari_ring_read_span(r, &rp) == 8 && rp[0] == 1);
    ari_ring_consume(r, 10);
    CHECK(ari_ring_read_span(r, &rp) == 6 && rp[0] == 11);
    CHECK(ari_ring_space(r) == 10);
    free(r);
}

/* A writer and a reader take random steps; the reader sees the bytes in
 * order. */
static void test_fuzz(void)
{
    struct ari_ring *r = calloc(1, sizeof(*r) + 64);
    uint8_t buf[64];
    uint32_t written = 0, read = 0, i, round;
    int ok = 1;

    ari_ring_init(r, 64, 1, 32);
    r->write = r->read = 0xffffff00u;
    for (round = 0; round < 20000 && ok; round++) {
        if (next(2)) {
            uint32_t n = next(70), done;

            for (i = 0; i < n && i < sizeof(buf); i++)
                buf[i] = (uint8_t)(written + i);
            done = ari_ring_write(r, buf, n < sizeof(buf) ? n : sizeof(buf));
            if (done > 64 - (written - read))
                ok = 0;
            written += done;
        } else {
            uint32_t n = next(ari_ring_fill(r) + 1);

            ari_ring_peek(r, 0, buf, n);
            for (i = 0; i < n; i++)
                if (buf[i] != (uint8_t)(read + i))
                    ok = 0;
            ari_ring_consume(r, n);
            read += n;
        }
        if (ari_ring_fill(r) != written - read)
            ok = 0;
    }
    CHECK(ok);
    free(r);
}

static void test_overload(void)
{
    struct ari_overload ov = { 0, 0, 0 };
    uint32_t i;

    /* Two slow passes are not enough; a middling one resets the count. */
    ari_overload_pass(&ov, 900, 1000, 3);
    ari_overload_pass(&ov, 900, 1000, 3);
    ari_overload_pass(&ov, 500, 1000, 3);
    ari_overload_pass(&ov, 900, 1000, 3);
    CHECK(ov.level == 0);
    for (i = 0; i < 9; i++)
        ari_overload_pass(&ov, 900, 1000, 2);
    CHECK(ov.level == 2);                       /* capped */
    for (i = 0; i < ARI_OVERLOAD_DOWN_PASSES - 1; i++)
        ari_overload_pass(&ov, 100, 1000, 2);
    CHECK(ov.level == 2);
    ari_overload_pass(&ov, 100, 1000, 2);
    CHECK(ov.level == 1);
    CHECK(ari_overload_pass(&ov, 100, 1000, 0) == 0);
    CHECK(ari_overload_pass(&ov, 5000000, 0, 3) == 0);   /* no quantum: no-op */
}

int main(void)
{
    test_size_for();
    test_edges();
    test_fuzz();
    test_overload();
    if (!test_failures)
        printf("test_ring: all passed\n");
    return TEST_RESULT();
}
