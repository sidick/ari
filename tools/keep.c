/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <dos/dos.h>
#include <exec/types.h>
#include <proto/ari.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdarg.h>

#include <ari/core/prefs.h>

#include "keep.h"

#define STREAMS_MAX 4096

static struct ari_prefs prefs;
static char text[STREAMS_MAX];

/* RawDoFmt into a buffer: move.b d0,(a3)+; rts. */
static const UWORD stuff_char[] = { 0x16c0, 0x4e75 };

void keep_fmt(char *buf, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    RawDoFmt((STRPTR)fmt, ap, (void (*)())stuff_char, buf);
    va_end(ap);
}

void keep_stream_name(ULONG id, char name[ARI_NAME_LEN])
{
    char owner[ARI_NAME_LEN] = "";

    name[0] = 0;
    AriGetAttrs(id, ARIA_BufferLen, ARI_NAME_LEN, ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, TAG_DONE);
    if (!name[0])
        CopyMem(owner, name, ARI_NAME_LEN);
}

static LONG read_file(const char *path, char *buf, LONG size)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n = 0;

    if (fh) {
        n = Read(fh, buf, size);
        Close(fh);
    }
    return n < 0 ? 0 : n;
}

/* A path under ENV: is read and written as the global variable it is
 * ("ARI/Streams"), through dos.library, which knows how ENV: and ENVARC: fit
 * together on the OS at hand. A binary variable keeps its newlines. */
static LONG read_var(const char *name, char *buf, LONG size)
{
    LONG n = GetVar((STRPTR)name, (STRPTR)buf, size, GVF_GLOBAL_ONLY | GVF_BINARY_VAR);

    if (n >= 0)
        return n;
    /* Missing is empty; any other error (too long for the buffer, say) is
     * reported as a full buffer, which the caller leaves alone. */
    return IoErr() == ERROR_OBJECT_NOT_FOUND ? 0 : size;
}

/* True for a path under ENV: (any case). */
static int ari_in_env(const char *path)
{
    return (path[0] | 0x20) == 'e' && (path[1] | 0x20) == 'n' && (path[2] | 0x20) == 'v' &&
           path[3] == ':';
}

/* Writes path through path.new, so a failed write leaves the old file. Used
 * everywhere but ENV:. */
static int write_file_safe(const char *path, const char *buf, LONG len, char *msg)
{
    BPTR fh;
    char tmp[32];
    LONG n = -1, err = 0, i;

    for (i = 0; path[i]; i++)
        tmp[i] = path[i];
    CopyMem(".new", tmp + i, 5);
    fh = Open((STRPTR)tmp, MODE_NEWFILE);
    if (fh) {
        n = Write(fh, (APTR)buf, len);
        if (n != len)
            err = IoErr();
        Close(fh);
    } else {
        err = IoErr();
    }
    if (n == len) {
        DeleteFile((STRPTR)path);
        if (Rename((STRPTR)tmp, (STRPTR)path))
            return 1;
        err = IoErr();
    }
    DeleteFile((STRPTR)tmp);
    Fault(err ? err : ERROR_DISK_FULL, (STRPTR)path, (STRPTR)msg, KEEP_MSG_LEN);
    return 0;
}

/* Writes the variable name (under ENV:) with SetVar. It used to go through
 * Streams.new, a delete and a rename, but on OS 3.2 that fails ("object
 * already exists") in ENV: when ENVARC: was there at boot, where ENV: is a
 * link to it, and can crash 3.2.3. The server holds off a moment on an empty
 * read (a reload during the write). */
static int write_var(const char *path, const char *name, const char *buf, LONG len,
                     char *msg)
{
    if (SetVar((STRPTR)name, (STRPTR)buf, len, GVF_GLOBAL_ONLY | GVF_BINARY_VAR))
        return 1;
    Fault(IoErr() ? IoErr() : ERROR_DISK_FULL, (STRPTR)path, (STRPTR)msg, KEEP_MSG_LEN);
    return 0;
}

static int write_file(const char *dir, const char *path, const char *buf, LONG len,
                      char *msg)
{
    BPTR lock = Lock((STRPTR)dir, SHARED_LOCK);

    if (!lock)
        lock = CreateDir((STRPTR)dir);
    if (lock)
        UnLock(lock);
    if (ari_in_env(path))
        return write_var(path, path + 4, buf, len, msg);
    return write_file_safe(path, buf, len, msg);
}

static int keep_in(const char *dir, const char *path, const ULONG *ids, ULONG n, char *msg)
{
    ULONG i, len, kept = 0;
    char line[64];

    ari_prefs_init(&prefs);
    len = (ULONG)(ari_in_env(path) ? read_var(path + 4, text, STREAMS_MAX)
                                   : read_file(path, text, STREAMS_MAX));
    if (len == STREAMS_MAX) {
        keep_fmt(msg, "%s is longer than %ld bytes; it is left alone", (ULONG)path,
            (LONG)STREAMS_MAX - 1);
        return 0;
    }
    i = ari_prefs_parse_streams(&prefs, text, len, line);
    if (i) {
        keep_fmt(msg, "%s line %lu: %s; the file is left alone", (ULONG)path, i, (ULONG)line);
        return 0;
    }
    for (i = 0; i < n; i++) {
        char name[ARI_NAME_LEN];
        ULONG gain = ARI_GAIN_UNITY, mute = 0;

        keep_stream_name(ids[i], name);
        if (!name[0])
            continue;
        AriGetAttrs(ids[i], ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute, TAG_DONE);
        if (!ari_prefs_set_stream(&prefs, name, 1, gain, 1, (int)mute)) {
            keep_fmt(msg, "%s: at most %ld streams are kept", (ULONG)path, (LONG)ARI_PREFS_STREAMS);
            return 0;
        }
        kept++;
    }
    if (!kept) {
        keep_fmt(msg, "no named streams to keep");
        return 0;
    }
    len = ari_prefs_write_streams(&prefs, text, STREAMS_MAX);
    if (len >= STREAMS_MAX) {
        keep_fmt(msg, "%s would be too long", (ULONG)path);
        return 0;
    }
    return write_file(dir, path, text, (LONG)len, msg);
}

int keep_streams(const ULONG *ids, ULONG n, int envarc, char *msg)
{
    msg[0] = 0;
    if (envarc && !keep_in("ENVARC:ARI", "ENVARC:ARI/Streams", ids, n, msg))
        return 0;
    return keep_in("ENV:ARI", "ENV:ARI/Streams", ids, n, msg);
}
