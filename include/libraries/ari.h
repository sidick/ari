/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef LIBRARIES_ARI_H
#define LIBRARIES_ARI_H

/*
 * ari.library: the ARI audio server's stream and control API.
 * Reference: docs/api.md. Everything marked FROZEN is fixed from 1.0.
 */

#ifndef EXEC_TYPES_H
#include <exec/types.h>
#endif
#ifndef EXEC_PORTS_H
#include <exec/ports.h>
#endif
#ifndef UTILITY_TAGITEM_H
#include <utility/tagitem.h>
#endif

#define ARINAME     "ari.library"
#define ARI_VERSION 2               /* library version of this header */

/* --- Errors (FROZEN values; new ones are appended) --------------------- */

#define ARIERR_OK           0
#define ARIERR_NOSERVER     1       /* the server is not running */
#define ARIERR_NOMEM        2
#define ARIERR_BADTAG       3       /* a tag value is out of range */
#define ARIERR_FORMAT       4       /* format or rate not supported */
#define ARIERR_NOOBJECT     5       /* no object with that ID */
#define ARIERR_READONLY     6       /* attribute cannot be set */
#define ARIERR_BUSY         7       /* e.g. server asked to quit with streams open */
#define ARIERR_NOSIGNAL     8       /* no free signal bit in the calling task */
#define ARIERR_CLOSED       9       /* the stream was closed by the server */
#define ARIERR_VERSION      10      /* server and library versions disagree */
#define ARIERR_NOOUTPUT     11      /* no such output, or it is not active */
#define ARIERR_BREAK        12      /* a wait was broken with Ctrl-C (version 2) */

/* --- Object types (FROZEN) --------------------------------------------- */

#define ARIOT_OUTPUT        1       /* an output; its gain and mute are the master */
#define ARIOT_STREAM        2
#define ARIOT_INPUT         3       /* reserved (1.1) */
#define ARIOT_MODULE        4       /* reserved (1.4) */

/* --- Sample formats (FROZEN) -------------------------------------------- */

/* Samples are signed, interleaved (left first), native byte order. */
#define ARIFMT_S8_MONO      1
#define ARIFMT_S8_STEREO    2
#define ARIFMT_S16_MONO     3
#define ARIFMT_S16_STEREO   4
#define ARIFMT_S32_MONO     5       /* reserved */
#define ARIFMT_S32_STEREO   6       /* reserved */
#define ARIFMT_F32_MONO     7       /* reserved */
#define ARIFMT_F32_STEREO   8       /* reserved */

/* --- Gain and pan -------------------------------------------------------- */

#define ARI_GAIN_UNITY      4096    /* Q12: 4096 = 1.0 (0 dB); range 0..32767 */
#define ARI_PAN_LEFT        (-4096)
#define ARI_PAN_CENTRE      0
#define ARI_PAN_RIGHT       4096    /* balance law: centre leaves both sides at full gain */

/* --- Attribute and stream-open tags (FROZEN values) ---------------------- */

/* ARIA_ tags use ARIA_Dummy + 1 .. 0xfff, ARIN_ tags ARIN_Dummy + 1 .. 0xfff. */
#define ARIA_Dummy          (TAG_USER + 0x41520000)    /* 'AR' */

/* Set at open (O), get (G), set later (S). */
#define ARIA_Error          (ARIA_Dummy + 1)    /* OG: LONG *, receives an ARIERR_ code */
#define ARIA_ID             (ARIA_Dummy + 2)    /* G: ULONG object ID */
#define ARIA_Type           (ARIA_Dummy + 3)    /* G: ARIOT_ */
#define ARIA_Name           (ARIA_Dummy + 4)    /* OGS: STRPTR; for G, copied into a buffer of ARIA_BufferLen bytes */
#define ARIA_BufferLen      (ARIA_Dummy + 5)    /* G: ULONG, length of the buffer for string attributes */
#define ARIA_Format         (ARIA_Dummy + 6)    /* OG: ARIFMT_ (outputs: the format mixed to) */
#define ARIA_Rate           (ARIA_Dummy + 7)    /* OG: ULONG Hz; outputs report their true rate */
#define ARIA_Output         (ARIA_Dummy + 8)    /* OGS: ULONG output ID, 0 = default output */
#define ARIA_BufferMs       (ARIA_Dummy + 9)    /* OG: ULONG, stream ring length in ms (0 = server's default) */
#define ARIA_WatermarkMs    (ARIA_Dummy + 10)   /* OG: ULONG, signal when less than this is buffered */
#define ARIA_Priority       (ARIA_Dummy + 11)   /* OGS: LONG -128..127, for the overload policy */
#define ARIA_Gain           (ARIA_Dummy + 12)   /* OGS: ULONG Q12 */
#define ARIA_Pan            (ARIA_Dummy + 13)   /* OGS: LONG ARI_PAN_LEFT..ARI_PAN_RIGHT */
#define ARIA_Mute           (ARIA_Dummy + 14)   /* OGS: BOOL */
#define ARIA_PeakLeft       (ARIA_Dummy + 15)   /* G: ULONG 0..32767, peak meter with release */
#define ARIA_PeakRight      (ARIA_Dummy + 16)   /* G: ULONG 0..32767 */
#define ARIA_Latency        (ARIA_Dummy + 17)   /* G: ULONG µs from a write now to it being heard */
#define ARIA_Position       (ARIA_Dummy + 18)   /* G: ULONG frames played (wraps) */
#define ARIA_State          (ARIA_Dummy + 19)   /* G: ARIS_ */
#define ARIA_Default        (ARIA_Dummy + 20)   /* G: BOOL, output is the default */
#define ARIA_Reason         (ARIA_Dummy + 21)   /* G: STRPTR into a buffer, why an output failed or was refused */
#define ARIA_Underruns      (ARIA_Dummy + 22)   /* G: ULONG; outputs: times the hardware found nothing mixed (version 2) */
#define ARIA_Owner          (ARIA_Dummy + 23)   /* G: STRPTR into a buffer, the opening task's name */
#define ARIA_Quantum        (ARIA_Dummy + 24)   /* G: ULONG, output's mix quantum in frames */
#define ARIA_Degraded       (ARIA_Dummy + 25)   /* G: ULONG, overload level, 0 = none */
#define ARIA_Release        (ARIA_Dummy + 26)   /* GS: BOOL, output: free the hardware and keep it free */
/* Read-only figures for bug reports (AriCtl REPORT), version 2; outputs only. */
#define ARIA_Passes         (ARIA_Dummy + 27)   /* G: ULONG, mix passes run for the output */
#define ARIA_MixMs          (ARIA_Dummy + 28)   /* G: ULONG, ms spent in those passes */
#define ARIA_Missed         (ARIA_Dummy + 29)   /* G: ULONG, buffers the hardware played that were never filled */
#define ARIA_Uptime         (ARIA_Dummy + 30)   /* G: ULONG, seconds since the server started */
/* Appended after 0.9.0 (a server without them leaves them unfilled). */
#define ARIA_StackSize      (ARIA_Dummy + 31)   /* G: ULONG, the server task's stack in bytes */
#define ARIA_StackUsed      (ARIA_Dummy + 32)   /* G: ULONG, the most of it used so far (high-water mark) */

/* Reserved for later releases. 1.0 accepts the values that mean what 1.0
 * does anyway and refuses the others with ARIERR_BADTAG (docs/api.md). */
#define ARIA_Direction      (ARIA_Dummy + 64)   /* 1.1: ARIDIR_; 1.0 accepts PLAYBACK */
#define ARIA_Input          (ARIA_Dummy + 65)   /* 1.1: input ID; 1.0 accepts 0 */
#define ARIA_Compressed     (ARIA_Dummy + 66)   /* 1.2: MIME type; 1.0 accepts NULL */
#define ARIA_Requirements   (ARIA_Dummy + 67)   /* 1.3: a hint; 1.0 ignores it */
#define ARIA_Role           (ARIA_Dummy + 68)   /* 1.3: a hint; 1.0 ignores it */
#define ARIA_Plugin         (ARIA_Dummy + 69)   /* 1.4; 1.0 accepts NULL */
#define ARIA_Hook           (ARIA_Dummy + 70)   /* callbacks (struct Hook *); 1.0 accepts NULL */

#define ARIDIR_PLAYBACK     0
#define ARIDIR_CAPTURE      1       /* reserved (1.1) */

/* Stream states (ARIA_State) */
#define ARIS_WAITING        0       /* open, nothing written yet */
#define ARIS_PLAYING        1
#define ARIS_UNDERRUN       2       /* ran out of data; resumes when written to */
#define ARIS_DRAINED        3       /* drained to the end */
#define ARIS_DROPPED        4       /* silenced by the overload policy */
#define ARIS_SILENCED       5       /* playing, but its output has lost the hardware: not heard */

/* Output states (ARIA_State) */
#define ARIS_ACTIVE         16
#define ARIS_FAILED         17      /* driver failed to load or open; see ARIA_Reason */
#define ARIS_REFUSED        18      /* driver refused (not hostable); see ARIA_Reason */
#define ARIS_STANDBY        19      /* hardware freed while idle; taken back when a stream plays */
#define ARIS_RELEASED       20      /* hardware freed by ARIA_Release; streams run silently */
#define ARIS_TAKEN          21      /* another program has the hardware; streams run silently */

/* --- Streams --------------------------------------------------------------- */

/* Returned by AriOpenStreamA(). Clients may read these four fields
 * (FROZEN); the library keeps its private state beyond them. */
struct AriStream {
    UWORD   as_Version;             /* ARI_STREAM_VERSION */
    UWORD   as_FrameSize;           /* bytes per frame */
    ULONG   as_ID;                  /* object ID, for AriGetAttrsA() */
    ULONG   as_SignalMask;          /* signalled when the ring drops below the watermark */
};
#define ARI_STREAM_VERSION  1

/* AriWriteStream() flags */
#define ARIWF_WAIT          (1UL << 0)  /* block until all frames are written */

/* AriDrainStream() flags */
#define ARIDF_NOWAIT        (1UL << 0)  /* only mark the end; do not wait */

/* --- Ring (FROZEN layout, version 1) ---------------------------------------
 * A stream's ring, allocated by the server in MEMF_PUBLIC. ari.library writes
 * it; it is shown here because it is part of the binary interface and for
 * diagnostics. Positions are free-running byte counts (they wrap at 2^32);
 * the byte at position p is at data[p & (ar_Size - 1)]. Each index has one
 * writer: ar_Write the client, ar_Read the server. A writer stores the data
 * before it advances its index. */
struct AriRing {
    UWORD   ar_Version;             /* ARI_RING_VERSION */
    UWORD   ar_HeaderSize;          /* offset of the data from the start */
    ULONG   ar_Size;                /* data bytes, a power of two */
    ULONG   ar_FrameSize;           /* bytes per frame; ar_Size is a multiple */
    ULONG   ar_Watermark;           /* bytes; the client is signalled below this */
    volatile ULONG ar_Write;        /* written by the client */
    volatile ULONG ar_Read;         /* written by the server */
    volatile ULONG ar_ClientFlags;  /* written by the client: ARICF_ */
    volatile ULONG ar_ServerFlags;  /* written by the server: ARIRF_ */
    ULONG   ar_Reserved[4];
    /* data follows at ar_HeaderSize */
};
#define ARI_RING_VERSION    1
#define ARICF_DRAIN         (1UL << 0)  /* no more data: play up to ar_Write, then stop */
#define ARIRF_CLOSED        (1UL << 0)  /* the server has closed the stream */
#define ARIRF_DRAINED       (1UL << 1)  /* drained: everything written has been played */

/* --- Notification ----------------------------------------------------------- */

/* AriAddNotifyA() tags */
#define ARIN_Dummy          (TAG_USER + 0x41521000)
#define ARIN_Port           (ARIN_Dummy + 1)    /* struct MsgPort *: send AriNotifyMessages here */
#define ARIN_Task           (ARIN_Dummy + 2)    /* struct Task *: or signal this task */
#define ARIN_SignalBit      (ARIN_Dummy + 3)    /* BYTE: with ARIN_Task */
#define ARIN_Events         (ARIN_Dummy + 4)    /* ULONG: ARINF_ mask (default all) */
#define ARIN_Types          (ARIN_Dummy + 5)    /* ULONG: mask of 1 << ARIOT_ (default all) */
#define ARIN_Error          (ARIN_Dummy + 6)    /* LONG *: receives an ARIERR_ code */

/* Events */
#define ARINF_ADDED         (1UL << 0)
#define ARINF_REMOVED       (1UL << 1)
#define ARINF_CHANGED       (1UL << 2)  /* an attribute that can be set changed */
#define ARINF_STATE         (1UL << 3)  /* ARIA_State or ARIA_Degraded changed */
#define ARINF_QUIT          (1UL << 4)  /* the server is quitting; the handle is dead */

/* Sent to ARIN_Port; reply it. Until it is replied, further events are
 * merged into the next message instead of being queued. (FROZEN header) */
struct AriNotifyMessage {
    struct Message anm_Message;
    UWORD   anm_Version;            /* ARI_NOTIFY_VERSION */
    UWORD   anm_Reserved;
    ULONG   anm_Events;             /* ARINF_ mask of everything merged in */
    ULONG   anm_ID;                 /* the object, or 0 if several changed: re-enumerate */
    ULONG   anm_Type;               /* ARIOT_ of anm_ID, or 0 */
    ULONG   anm_Count;              /* events merged into this message */
};
#define ARI_NOTIFY_VERSION  1

#endif /* LIBRARIES_ARI_H */
