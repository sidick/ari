/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_TOOLS_KEEP_H
#define ARI_TOOLS_KEEP_H

/*
 * Stream settings kept for the next time a stream of that name plays
 * (ENV:ARI/Streams, ENVARC:ARI/Streams): AriCtl's SAVE and USE, and
 * AriMixer's Settings menu.
 */

#include <exec/types.h>

#include <ari/core/engine.h>

#define KEEP_MSG_LEN 160

/* RawDoFmt into buf, which the caller makes large enough: exec's
 * formatting, so %ld and %lu for numbers, and %.Ns bounds a string.
 * keep_streams' messages are bounded by the paths, names and parser
 * errors put in them. */
void keep_fmt(char *buf, const char *fmt, ...);

/* A stream's name as kept: its own, else its owner's. */
void keep_stream_name(ULONG id, char name[ARI_NAME_LEN]);

/* The streams' gain and mute into ENV:ARI/Streams, and into
 * ENVARC:ARI/Streams as well if envarc; each file keeps its other entries.
 * 1 on success; else 0, with why in msg (KEEP_MSG_LEN bytes). A file
 * longer than 4 KB, or with a line that cannot be read, is left alone. */
int keep_streams(const ULONG *ids, ULONG n, int envarc, char *msg);

#endif
