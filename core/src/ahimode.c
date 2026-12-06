/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/ahimode.h>

#define TAG_DONE 0u
#define TAG_MORE 2u
#define TAG_SKIP 3u

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int is_id(const uint8_t *p, const char *id)
{
    return memcmp(p, id, 4) == 0;
}

/* A NUL inside [start, end)? */
static int terminated(const uint8_t *start, const uint8_t *end)
{
    return start < end && memchr(start, 0, (size_t)(end - start)) != NULL;
}

/* Check a mode's tag list: whole TagItems up to TAG_DONE, nothing that
 * would chain elsewhere, and in-chunk strings for relocatable tags. */
static int valid_tags(const uint8_t *chunk, uint32_t size)
{
    uint32_t off;

    for (off = 0; off + 8 <= size; off += 8) {
        uint32_t tag = be32(chunk + off), data = be32(chunk + off + 4);

        if (tag == TAG_DONE)
            return 1;
        if (tag == TAG_MORE || tag == TAG_SKIP)
            return 0;
        if ((tag & ARI_AHI_TAGBASE_R) == ARI_AHI_TAGBASE_R &&
            (data >= size || !terminated(chunk + data, chunk + size)))
            return 0;
    }
    return 0;
}

int ari_ahi_parse(const uint8_t *file, uint32_t size, struct ari_ahi_file *out)
{
    uint32_t off, form;

    memset(out, 0, sizeof(*out));
    if (size < 12 || !is_id(file, "FORM") || !is_id(file + 8, "AHIM"))
        return 0;
    form = be32(file + 4);
    if (form < 4 || form > size - 8)
        return 0;
    size = form + 8;
    for (off = 12; off + 8 <= size;) {
        const uint8_t *id = file + off, *body = file + off + 8;
        uint32_t len = be32(file + off + 4);

        if (len > size - off - 8)
            return 0;
        if (is_id(id, "AUDN")) {
            if (len == 0 || len > sizeof(out->driver) || !terminated(body, body + len))
                return 0;
            memcpy(out->driver, body, len);
        } else if (is_id(id, "AUDD")) {
            out->data = body;
            out->data_size = len;
        } else if (is_id(id, "AUDM")) {
            if (!valid_tags(body, len))
                return 0;
            if (out->count < ARI_AHI_MAX_MODES) {
                struct ari_ahi_mode *m = &out->modes[out->count++];

                m->chunk = body;
                m->size = len;
                m->id = ari_ahi_tag(m, ARI_AHIDB_AUDIOID, 0);
            }
        }
        off += 8 + len + (len & 1);
    }
    return out->driver[0] != 0;
}

uint32_t ari_ahi_tag(const struct ari_ahi_mode *m, uint32_t tag, uint32_t dflt)
{
    uint32_t off;

    for (off = 0; off + 8 <= m->size; off += 8) {
        uint32_t t = be32(m->chunk + off);

        if (t == TAG_DONE)
            break;
        if (t == tag)
            return be32(m->chunk + off + 4);
    }
    return dflt;
}

const char *ari_ahi_string(const struct ari_ahi_mode *m, uint32_t tag)
{
    uint32_t off = ari_ahi_tag(m, tag, ~0u);

    /* Offsets were checked when the file was parsed. */
    return off < m->size ? (const char *)m->chunk + off : NULL;
}

const struct ari_ahi_mode *ari_ahi_find(const struct ari_ahi_file *f, uint32_t id)
{
    uint32_t i;

    for (i = 0; i < f->count; i++)
        if (f->modes[i].id == id)
            return &f->modes[i];
    return NULL;
}
