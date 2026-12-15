/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_CORE_FMT_H
#define ARI_CORE_FMT_H

/*
 * Integer-only formatting for the event log and the bug report, so neither
 * pulls in the C library's printf (and its floating point) on m68k.
 *
 * Conversions: %s %c %% %d %u %x %X, with 'l' for a long argument (%ld %lu
 * %lx), an optional '-' (left-align) or '0' (zero pad) flag and a width.
 * Nothing else: no precision, no floating point, no %p. A NULL %s prints
 * "(null)". The result is NUL-terminated when size > 0; the return value is
 * the length the whole text needs, as for snprintf.
 */

#include <stdarg.h>
#include <stdint.h>

uint32_t ari_vformat(char *buf, uint32_t size, const char *fmt, va_list ap);
uint32_t ari_format(char *buf, uint32_t size, const char *fmt, ...);

#endif
