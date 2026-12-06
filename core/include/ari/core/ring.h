/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_RING_H
#define ARI_CORE_RING_H

/*
 * The stream ring: single producer (the client), single consumer (the
 * server). Same layout as struct AriRing in <libraries/ari.h> (FROZEN,
 * docs/api.md "The ring"); written with portable types so the core can
 * use and test it on the host.
 *
 * Positions are free-running byte counts that wrap at 2^32; the byte at
 * position p is data[p & (size - 1)]. Each index has one writer, and each
 * side stores its data before advancing its index.
 */

#include <stddef.h>
#include <stdint.h>

#define ARI_RING_VERSION 1
#define ARI_RING_C_DRAIN (1u << 0)   /* client: no more data after write */
#define ARI_RING_CLOSED  (1u << 0)   /* server flags */
#define ARI_RING_DRAINED (1u << 1)

struct ari_ring {
    uint16_t version;
    uint16_t header_size;       /* offset of the data from the start */
    uint32_t size;              /* data bytes, a power of two */
    uint32_t frame_size;
    uint32_t watermark;         /* bytes */
    volatile uint32_t write;    /* client */
    volatile uint32_t read;     /* server */
    volatile uint32_t client_flags; /* client: ARI_RING_C_ */
    volatile uint32_t server_flags; /* server: ARI_RING_ */
    uint32_t reserved[4];
};

/* Layout checks against the frozen AriRing (docs/api.md). */
_Static_assert(offsetof(struct ari_ring, write) == 16, "ari_ring layout");
_Static_assert(offsetof(struct ari_ring, read) == 20, "ari_ring layout");
_Static_assert(offsetof(struct ari_ring, server_flags) == 28, "ari_ring layout");
_Static_assert(sizeof(struct ari_ring) == 48, "ari_ring layout");

/* Ring data size for at least `bytes`, rounded up to a power of two that is
 * a multiple of frame_size (frame_size is 1, 2 or 4). 0 if too large. */
uint32_t ari_ring_size_for(uint32_t bytes, uint32_t frame_size);

/* Initialise a header; the data follows it at header_size. */
void ari_ring_init(struct ari_ring *r, uint32_t size, uint32_t frame_size,
                   uint32_t watermark);

static inline uint8_t *ari_ring_data(struct ari_ring *r)
{
    return (uint8_t *)r + r->header_size;
}

static inline uint32_t ari_ring_fill(const struct ari_ring *r)
{
    return r->write - r->read;
}

static inline uint32_t ari_ring_space(const struct ari_ring *r)
{
    return r->size - (r->write - r->read);
}

/* Client side. */

/* Largest contiguous free run at the write position, in bytes. */
uint32_t ari_ring_write_span(const struct ari_ring *r, uint8_t **ptr);
/* Publish `bytes` written into the span. */
void ari_ring_commit(struct ari_ring *r, uint32_t bytes);
/* Copy in up to `bytes`, wrapping as needed; returns bytes copied. */
uint32_t ari_ring_write(struct ari_ring *r, const void *src, uint32_t bytes);

/* Server side. */

/* Copy `bytes` starting `offset` bytes past the read position into dst,
 * wrapping as needed. The caller has checked the fill. */
void ari_ring_peek(const struct ari_ring *r, uint32_t offset, void *dst,
                   uint32_t bytes);
/* Contiguous readable run at the read position: the fill, or less where
 * the data wraps. */
uint32_t ari_ring_read_span(const struct ari_ring *r, const uint8_t **ptr);
/* Consume `bytes`. */
void ari_ring_consume(struct ari_ring *r, uint32_t bytes);

#endif
