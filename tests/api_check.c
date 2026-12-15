/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Compile-time check of the API headers and their FROZEN layouts
 * (docs/api.md). Built, never run. The layouts are checked for m68k, where
 * they are frozen; on the host this only checks that driver.h compiles. */

#include <stddef.h>

#include <ari/driver.h>

#ifdef __amigaos__
#include <proto/ari.h>
#include <ari/private/protocol.h>
#include <ari/core/ring.h>

#define LAYOUT(cond) _Static_assert(cond, #cond)

/* Public structures. struct Message is 20 bytes on m68k. */
LAYOUT(sizeof(struct AriStream) == 12);
LAYOUT(offsetof(struct AriStream, as_SignalMask) == 8);
LAYOUT(sizeof(struct AriRing) == 48);
LAYOUT(offsetof(struct AriRing, ar_Write) == 16);
LAYOUT(offsetof(struct AriRing, ar_Read) == 20);
LAYOUT(offsetof(struct AriRing, ar_ClientFlags) == 24);
LAYOUT(offsetof(struct AriRing, ar_ServerFlags) == 28);
LAYOUT(sizeof(struct AriNotifyMessage) == 40);
LAYOUT(offsetof(struct AriNotifyMessage, anm_Count) == 36);

/* The core's ring is the same structure. */
LAYOUT(sizeof(struct ari_ring) == sizeof(struct AriRing));
LAYOUT(offsetof(struct ari_ring, client_flags) == offsetof(struct AriRing, ar_ClientFlags));
LAYOUT(ARI_RING_C_DRAIN == ARICF_DRAIN && ARI_RING_CLOSED == ARIRF_CLOSED &&
       ARI_RING_DRAINED == ARIRF_DRAINED);

/* Driver interface. */
LAYOUT(sizeof(struct ari_output_request) == 24);
LAYOUT(offsetof(struct ari_output_request, wake_data) == 20);
LAYOUT(sizeof(struct ari_output_info) == 116);
LAYOUT(offsetof(struct ari_output_info, name) == 84);
LAYOUT(offsetof(struct ari_output_info, reason) == 20);
LAYOUT(sizeof(struct ari_out_block) == 20);
LAYOUT(sizeof(struct ari_driver_ops) == 40);
LAYOUT(offsetof(struct ari_driver_ops, control) == 36);
LAYOUT(offsetof(struct ari_driver_ops, latency_us) == 32);

/* Tag ranges do not overlap. */
LAYOUT(ARIA_Hook == ARIA_Dummy + 70);
LAYOUT(ARIA_Passes == ARIA_Dummy + 27 && ARIA_Uptime == ARIA_Dummy + 30);
LAYOUT(ARIN_Dummy == ARIA_Dummy + 0x1000);

/* Reference every function so a typo in the SFD fails here. */
struct Library *AriBase;

void api_check(void)
{
    struct AriStream *s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO, TAG_DONE);
    ULONG frames, gain;
    APTR buf, n;
    LONG err;

    (void)AriWriteStream(s, NULL, 0, 0);
    (void)AriGetWriteBuffer(s, &buf, &frames);
    AriCommitWrite(s, frames);
    (void)AriDrainStream(s, ARIDF_NOWAIT);
    AriGetAttrs(AriNextObject(ARIOT_STREAM, 0, &err), ARIA_Gain, (ULONG)&gain, TAG_DONE);
    (void)AriSetAttrs(s->as_ID, ARIA_Gain, ARI_GAIN_UNITY, TAG_DONE);
    n = AriAddNotify(ARIN_Events, ARINF_ADDED, TAG_DONE);
    AriRemNotify(n);
    (void)AriErrorText(ARIERR_NOSERVER);
    AriCloseStream(s);
}
#endif
