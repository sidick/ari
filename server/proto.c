/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Commands from ari.library (include/ari/private/protocol.h). The caller
 * waits for the reply, so its tag lists and buffers can be used in place. */

#include <string.h>

#include <proto/exec.h>
#include <proto/utility.h>

#include "server.h"

/* The core keeps its own copies of the public values. */
_Static_assert(ARI_ST_SILENCED == ARIS_SILENCED && ARI_ST_DROPPED == ARIS_DROPPED &&
               ARI_ST_ACTIVE == ARIS_ACTIVE && ARI_ST_REFUSED == ARIS_REFUSED &&
               ARI_ST_STANDBY == ARIS_STANDBY && ARI_ST_RELEASED == ARIS_RELEASED &&
               ARI_ST_TAKEN == ARIS_TAKEN, "ARIS_ values");
_Static_assert(ARI_A_RELEASE == ARIA_Release && ARI_A_DEGRADED == ARIA_Degraded,
               "ARIA_ values");

static struct ari_stream *find_stream(struct server *srv, ULONG id)
{
    struct ari_stream *s;

    for (s = srv->engine.streams; s; s = s->next)
        if (s->id == id)
            return s;
    return NULL;
}

/* Is the stream the caller's? A task may only close its own. */
static int owns(struct ari_stream *s, struct Task *task)
{
    return ((struct client *)s->owner)->task == task;
}

static LONG open_stream(struct server *srv, struct AriCommand *cmd)
{
    struct ari_stream_params p;
    struct TagItem *tags = cmd->ac_Tags, *t;
    struct ari_stream *s;
    struct client *c;
    const struct ari_prefs_stream *saved;
    int32_t err;
    int got_gain = 0, got_mute = 0;

    memset(&p, 0, sizeof(p));
    p.gain = ARI_GAIN_UNITY;
    while ((t = NextTagItem(&tags))) {
        ULONG v = t->ti_Data;

        switch (t->ti_Tag) {
        case ARIA_Format:      p.format = v; break;
        case ARIA_Rate:        p.rate = v; break;
        case ARIA_Name:        p.name = (const char *)v; break;
        case ARIA_Output:      p.output_id = v; break;
        case ARIA_BufferMs:    p.buffer_ms = v; break;
        case ARIA_WatermarkMs: p.watermark_ms = v; break;
        case ARIA_Priority:    p.priority = (LONG)v; break;
        case ARIA_Gain:        p.gain = v; got_gain = 1; break;
        case ARIA_Pan:         p.pan = (LONG)v; break;
        case ARIA_Mute:        p.mute = v; got_mute = 1; break;
        /* Reserved: only the values that mean what 1.0 does anyway. */
        case ARIA_Direction:
            if (v != ARIDIR_PLAYBACK)
                return ARIERR_BADTAG;
            break;
        case ARIA_Input: case ARIA_Compressed: case ARIA_Plugin: case ARIA_Hook:
            if (v != 0)
                return ARIERR_BADTAG;
            break;
        default:                /* hints, ARIA_Error, unknown tags */
            break;
        }
    }

    c = client_get(srv, cmd->ac_Task);
    if (!c)
        return ARIERR_NOMEM;
    p.owner = c;

    /* Settings kept for the stream's name (ENV:ARI/Streams), or for its
     * owner's if it has none, where the client gave none of its own. */
    saved = ari_prefs_find_stream(&srv->prefs, p.name ? p.name : c->name);
    if (saved && saved->has_gain && !got_gain)
        p.gain = saved->gain;
    if (saved && saved->has_mute && !got_mute)
        p.mute = saved->mute;
    p.sigmask = cmd->ac_Arg[0];
    s = ari_engine_open_stream(&srv->engine, &p, &err);
    if (!s) {
        client_put(srv, c);
        return err;
    }
    cmd->ac_Arg[0] = s->id;
    cmd->ac_Result = s->ring;
    return ARIERR_OK;
}

static LONG close_stream(struct server *srv, struct AriCommand *cmd)
{
    struct ari_stream *s = find_stream(srv, cmd->ac_Arg[0]);
    struct client *c;

    if (!s || !owns(s, cmd->ac_Task))
        return ARIERR_NOOBJECT;
    c = s->owner;
    ari_engine_close_stream(&srv->engine, s, 1);
    client_put(srv, c);
    return ARIERR_OK;
}

static void copy_string(STRPTR dst, ULONG len, const char *src)
{
    ULONG i = 0;

    if (!dst || !len)
        return;
    for (; src && src[i] && i < len - 1; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

static LONG get_attrs(struct server *srv, struct AriCommand *cmd)
{
    struct TagItem *tags = cmd->ac_Tags, *t;
    ULONG id = cmd->ac_Arg[0], len = 0, count = 0;
    uint32_t type;
    void *obj = ari_engine_find(&srv->engine, id, &type);

    if (!obj)
        return ARIERR_NOOBJECT;
    while ((t = NextTagItem(&tags))) {
        switch (t->ti_Tag) {
        case ARIA_Error:
            break;
        /* Strings need a buffer: the last ARIA_BufferLen before them. */
        case ARIA_BufferLen:
            len = t->ti_Data;
            break;
        case ARIA_Name: case ARIA_Reason:
            if (len && t->ti_Data) {
                copy_string((STRPTR)t->ti_Data, len,
                            ari_engine_get_string(&srv->engine, id, t->ti_Tag));
                count++;
            }
            break;
        case ARIA_Owner:
            if (type == ARI_OBJ_STREAM && len && t->ti_Data) {
                struct client *c = ((struct ari_stream *)obj)->owner;

                copy_string((STRPTR)t->ti_Data, len, c->name);
                count++;
            }
            break;
        default: {
            uint32_t v;

            if (ari_engine_get(&srv->engine, id, t->ti_Tag, &v) == ARI_E_OK) {
                *(ULONG *)t->ti_Data = v;
                count++;
            }
        }
        }
    }
    cmd->ac_Arg[0] = count;
    return ARIERR_OK;
}

/* ARIA_Release: the shell's, since the driver acts on it. ID 0 is the
 * default output, as elsewhere. */
static LONG set_release(struct server *srv, ULONG id, ULONG on)
{
    struct server_output *so = server_output_find(srv, id);
    ULONG type;

    if (!so)
        return ari_engine_find(&srv->engine, id, &type) ? ARIERR_READONLY : ARIERR_NOOBJECT;
    if (!so->ops->control)
        return ARIERR_READONLY;
    server_release(srv, so, on != 0);
    return ARIERR_OK;
}

static LONG set_attrs(struct server *srv, struct AriCommand *cmd)
{
    struct TagItem *tags = cmd->ac_Tags, *t;
    ULONG id = cmd->ac_Arg[0];
    LONG first = ARIERR_OK;

    while ((t = NextTagItem(&tags))) {
        int32_t err;

        if (t->ti_Tag == ARIA_Error)
            continue;
        if (t->ti_Tag == ARIA_Name)
            err = ari_engine_set_name(&srv->engine, id, (const char *)t->ti_Data);
        else if (t->ti_Tag == ARIA_Release)
            err = set_release(srv, id, t->ti_Data);
        else
            err = ari_engine_set(&srv->engine, id, t->ti_Tag, t->ti_Data);
        if (err && !first)
            first = err;
    }
    return first;
}

static LONG add_notify(struct server *srv, struct AriCommand *cmd)
{
    struct client *c = client_get(srv, cmd->ac_Task);
    struct notify *sn;
    LONG err;

    if (!c)
        return ARIERR_NOMEM;
    sn = notify_add(srv, c, cmd->ac_Tags, &err);
    if (!sn) {
        client_put(srv, c);
        return err;
    }
    cmd->ac_Arg[0] = sn->n->id;
    return ARIERR_OK;
}

static LONG rem_notify(struct server *srv, struct AriCommand *cmd)
{
    struct notify *sn;

    for (sn = (struct notify *)srv->notifies.mlh_Head; sn->node.mln_Succ;
         sn = (struct notify *)sn->node.mln_Succ)
        if (sn->n && sn->n->id == cmd->ac_Arg[0] && sn->client->task == cmd->ac_Task) {
            notify_remove(srv, sn);
            return ARIERR_OK;
        }
    return ARIERR_NOOBJECT;
}

void proto_handle(struct server *srv, struct AriCommand *cmd)
{
    LONG err;

    if (cmd->ac_Version != ARI_PROTOCOL_VERSION) {
        cmd->ac_Error = ARIERR_VERSION;
        return;
    }
    switch (cmd->ac_Command) {
    case ARICMD_OPEN_STREAM:  err = open_stream(srv, cmd); break;
    case ARICMD_CLOSE_STREAM: err = close_stream(srv, cmd); break;
    case ARICMD_NEXT_OBJECT:
        cmd->ac_Arg[0] = ari_engine_next(&srv->engine, cmd->ac_Arg[0], cmd->ac_Arg[1]);
        err = ARIERR_OK;
        break;
    case ARICMD_GET_ATTRS:    err = get_attrs(srv, cmd); break;
    case ARICMD_SET_ATTRS:    err = set_attrs(srv, cmd); break;
    case ARICMD_ADD_NOTIFY:   err = add_notify(srv, cmd); break;
    case ARICMD_REM_NOTIFY:   err = rem_notify(srv, cmd); break;
    case ARICMD_QUIT:
        if (srv->engine.streams && !cmd->ac_Arg[0]) {
            err = ARIERR_BUSY;
        } else {
            srv->quit = 1;
            err = ARIERR_OK;
        }
        break;
    default:                    /* only from a mismatched library */
        err = ARIERR_VERSION;
    }
    cmd->ac_Error = err;
}
