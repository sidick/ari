/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_NAMES_H
#define ARI_CORE_NAMES_H

/* The names of states and formats as AriCtl, the report and the server's
 * event log print them. Small, so the server can link them without the
 * report's text (core/src/report.c). */

#include <stdint.h>

const char *ari_report_state(uint32_t state);     /* "playing", "standby", ... */
const char *ari_report_format(uint32_t format);   /* "16-bit stereo", ... */

#endif
