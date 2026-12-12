/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef AHI_INTERNAL_H
#define AHI_INTERNAL_H

/* What ahi_device.c shares with ahi_requester.c. */

#include <devices/ahi.h>
#include <exec/types.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>

/* The modes the device offers. */
struct ahi_mode_info {
    ULONG id;
    const char *name;
};

ULONG ahi_mode_count(void);
void ahi_mode_info(ULONG index, struct ahi_mode_info *out);

/* Does mode `index` meet tags of the AHI_BestAudioIDA() kind? */
int ahi_mode_fits(ULONG index, struct TagItem *tags);

/* The rates offered, lowest first, and the nearest to a rate. */
ULONG ahi_freq_count(void);
ULONG ahi_freq(ULONG index);
ULONG ahi_freq_index(ULONG freq);

/* Calls a program's hook as AHI does: a0 the hook, a2 the object, a1 the
 * message; the hook keeps only d2-d7/a2-a6. */
ULONG call_hook(struct Hook *h, APTR object, APTR msg);

/* The libraries the requester uses, opened with the device. */
BOOL ahi_req_init(void);
void ahi_req_exit(void);

/* The mode requester. alloc takes the tags of AHI_AllocAudioRequestA(), run
 * those of AHI_AudioRequestA(). */
struct AHIAudioModeRequester *ahi_req_alloc(struct TagItem *tags);
BOOL ahi_req_run(struct AHIAudioModeRequester *req, struct TagItem *tags);
void ahi_req_free(struct AHIAudioModeRequester *req);

#endif
