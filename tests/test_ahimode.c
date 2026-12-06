/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <string.h>

#include <ari/core/ahimode.h>

#include "test.h"

static uint8_t file[512];
static uint32_t len;

static void put32(uint32_t v)
{
    file[len++] = (uint8_t)(v >> 24);
    file[len++] = (uint8_t)(v >> 16);
    file[len++] = (uint8_t)(v >> 8);
    file[len++] = (uint8_t)v;
}

static void put_id(const char *id)
{
    memcpy(file + len, id, 4);
    len += 4;
}

static void put_bytes(const void *p, uint32_t n)
{
    memcpy(file + len, p, n);
    len += n;
    if (n & 1)
        file[len++] = 0;        /* IFF pad */
}

/* A stereo mode: ID, Stereo, Name (an offset to the string after the
 * tags), TAG_DONE. */
static void put_mode(uint32_t id, uint32_t stereo, const char *name)
{
    uint32_t n = (uint32_t)strlen(name) + 1;

    put_id("AUDM");
    put32(32 + n);
    put32(ARI_AHIDB_AUDIOID);
    put32(id);
    put32(ARI_AHIDB_STEREO);
    put32(stereo);
    put32(ARI_AHIDB_NAME);
    put32(32);
    put32(0);
    put32(0);
    put_bytes(name, n);
}

static void build(void)
{
    len = 0;
    put_id("FORM");
    put32(0);
    put_id("AHIM");
    put_id("AUDN");
    put32(8);
    put_bytes("toccata", 8);
    put_id("AUDD");
    put32(3);
    put_bytes("\1\2\3", 3);
    put_mode(0x000A0003, 1, "Toccata:16 bit stereo");
    put_mode(0x000A0005, 0, "Toccata:16 bit mono");
    file[4] = (uint8_t)((len - 8) >> 24);
    file[5] = (uint8_t)((len - 8) >> 16);
    file[6] = (uint8_t)((len - 8) >> 8);
    file[7] = (uint8_t)(len - 8);
}

static void test_parse(void)
{
    struct ari_ahi_file f;
    const struct ari_ahi_mode *m;

    build();
    CHECK(ari_ahi_parse(file, len, &f));
    CHECK(strcmp(f.driver, "toccata") == 0);
    CHECK(f.data_size == 3 && f.data[2] == 3);
    CHECK(f.count == 2);
    m = ari_ahi_find(&f, 0x000A0003);
    CHECK(m && ari_ahi_tag(m, ARI_AHIDB_STEREO, 9) == 1);
    CHECK(m && ari_ahi_tag(m, ARI_AHIDB_HIFI, 9) == 9);
    CHECK(m && strcmp(ari_ahi_string(m, ARI_AHIDB_NAME), "Toccata:16 bit stereo") == 0);
    m = ari_ahi_find(&f, 0x000A0005);
    CHECK(m && ari_ahi_tag(m, ARI_AHIDB_STEREO, 9) == 0);
    CHECK(ari_ahi_find(&f, 0x000A0004) == NULL);
    /* Trailing bytes after the FORM are not part of it. */
    CHECK(ari_ahi_parse(file, len + 4, &f) && f.count == 2);
}

static void test_reject(void)
{
    struct ari_ahi_file f;
    uint32_t first_mode = 12 + 16 + 12;     /* FORM header, AUDN, AUDD (padded) */

    build();
    CHECK(!ari_ahi_parse(file, len - 1, &f));       /* FORM longer than the file */
    CHECK(!ari_ahi_parse(file, 8, &f));
    build();
    memcpy(file + 8, "8SVX", 4);
    CHECK(!ari_ahi_parse(file, len, &f));

    /* The name's offset past its chunk. */
    build();
    file[first_mode + 8 + 20 + 3] = 0xff;
    CHECK(!ari_ahi_parse(file, len, &f));
    /* No TAG_DONE: the terminator overwritten with a tag. */
    build();
    file[first_mode + 8 + 24] = 0x80;
    CHECK(!ari_ahi_parse(file, len, &f));
    /* TAG_MORE would chain out of the file. */
    build();
    file[first_mode + 8 + 16 + 3] = 2;
    file[first_mode + 8 + 16] = 0;
    file[first_mode + 8 + 16 + 1] = 0;
    file[first_mode + 8 + 16 + 2] = 0;
    CHECK(!ari_ahi_parse(file, len, &f));
    /* A chunk longer than the FORM. */
    build();
    file[first_mode + 4] = 0x7f;
    CHECK(!ari_ahi_parse(file, len, &f));
    /* An unterminated driver name. */
    build();
    file[12 + 8 + 7] = 'x';
    CHECK(!ari_ahi_parse(file, len, &f));
}

int main(void)
{
    test_parse();
    test_reject();
    return TEST_RESULT();
}
