/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_PRIVATE_PROTOCOL_H
#define ARI_PRIVATE_PROTOCOL_H

/*
 * Private protocol between ari.library and the ARI server. Not part of the
 * public API: both ship together, and a version mismatch fails cleanly with
 * ARIERR_VERSION. See docs/api.md, "Client and server".
 *
 * ari.library sends an AriCommand to the server's public port ARI_PORTNAME
 * and waits for the reply. The server reads the caller's tag lists and
 * buffers directly while it holds the message (one address space), and
 * copies anything it keeps.
 */

#include <exec/ports.h>
#include <exec/tasks.h>
#include <utility/tagitem.h>
#include <libraries/ari.h>

#define ARI_PORTNAME        "ARI"
#define ARI_PROTOCOL_VERSION 1

enum ari_cmd {
    ARICMD_OPEN_STREAM = 1,     /* tags; returns id, ring, signal bit used */
    ARICMD_CLOSE_STREAM,        /* id */
    ARICMD_NEXT_OBJECT,         /* type, previd; returns id */
    ARICMD_GET_ATTRS,           /* id, tags; returns count */
    ARICMD_SET_ATTRS,           /* id, tags */
    ARICMD_ADD_NOTIFY,          /* tags; returns handle id */
    ARICMD_REM_NOTIFY,          /* handle id */
    ARICMD_DRAIN,               /* id: reply when drained (or at once with ARIDF_NOWAIT) */
    ARICMD_QUIT                 /* arg[0]: 1 = force even with streams open */
};

struct AriCommand {
    struct Message ac_Message;
    UWORD   ac_Version;         /* ARI_PROTOCOL_VERSION */
    UWORD   ac_Command;         /* enum ari_cmd */
    LONG    ac_Error;           /* reply: ARIERR_ */
    struct Task *ac_Task;       /* the calling task (owner of streams and notifies) */
    ULONG   ac_Arg[4];          /* command arguments and results */
    struct TagItem *ac_Tags;    /* command tag list, may be NULL */
    APTR    ac_Result;          /* reply: e.g. the struct AriRing * of a new stream */
};

#endif /* ARI_PRIVATE_PROTOCOL_H */
