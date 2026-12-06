/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/ring.h>

uint32_t ari_ring_size_for(uint32_t bytes, uint32_t frame_size)
{
    uint32_t size = frame_size < 4 ? 4 : frame_size;

    while (size < bytes) {
        if (size >= 0x40000000u)
            return 0;
        size <<= 1;
    }
    return size;
}

void ari_ring_init(struct ari_ring *r, uint32_t size, uint32_t frame_size,
                   uint32_t watermark)
{
    memset(r, 0, sizeof(*r));
    r->version = ARI_RING_VERSION;
    r->header_size = sizeof(*r);
    r->size = size;
    r->frame_size = frame_size;
    r->watermark = watermark;
}

uint32_t ari_ring_write_span(const struct ari_ring *r, uint8_t **ptr)
{
    uint32_t off = r->write & (r->size - 1);
    uint32_t space = ari_ring_space(r);
    uint32_t run = r->size - off;

    *ptr = (uint8_t *)r + r->header_size + off;
    return space < run ? space : run;
}

void ari_ring_commit(struct ari_ring *r, uint32_t bytes)
{
    r->write += bytes;
}

uint32_t ari_ring_write(struct ari_ring *r, const void *src, uint32_t bytes)
{
    const uint8_t *s = src;
    uint32_t done = 0;

    while (done < bytes) {
        uint8_t *dst;
        uint32_t run = ari_ring_write_span(r, &dst);

        if (run == 0)
            break;
        if (run > bytes - done)
            run = bytes - done;
        memcpy(dst, s + done, run);
        ari_ring_commit(r, run);
        done += run;
    }
    return done;
}

void ari_ring_peek(const struct ari_ring *r, uint32_t offset, void *dst,
                   uint32_t bytes)
{
    const uint8_t *data = (const uint8_t *)r + r->header_size;
    uint32_t off = (r->read + offset) & (r->size - 1);
    uint32_t run = r->size - off;

    if (run > bytes)
        run = bytes;
    memcpy(dst, data + off, run);
    memcpy((uint8_t *)dst + run, data, bytes - run);
}

uint32_t ari_ring_read_span(const struct ari_ring *r, const uint8_t **ptr)
{
    uint32_t off = r->read & (r->size - 1);
    uint32_t fill = ari_ring_fill(r);
    uint32_t run = r->size - off;

    *ptr = (const uint8_t *)r + r->header_size + off;
    return fill < run ? fill : run;
}

void ari_ring_consume(struct ari_ring *r, uint32_t bytes)
{
    r->read += bytes;
}
