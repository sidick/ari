/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The built-in null and file outputs (include/ari/driver.h). Neither has
 * hardware to pace it, so both take a block whenever one is due by the
 * clock at the output rate: the server wakes on its timer and fills every
 * block that is due. The file output writes a 16-bit stereo WAV.
 */

#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <ari/core/audiofile.h>
#include <ari/core/prefs.h>

#include "server.h"

struct ari_driver {
    ULONG next_us;              /* when the next block is due */
    ULONG quantum_us;
    ULONG quantum;
    int16_t *block;
    BPTR file;                  /* file output only */
    ULONG bytes;
    LONG failed;
    ULONG rate;
};

static uint32_t open_common(struct ari_driver **out, const struct ari_output_request *req,
                            struct ari_output_info *info)
{
    struct ari_driver *d;
    ULONG rate = req->rate, quantum, ms = req->quantum_ms ? req->quantum_ms : 20;

    if (rate < ARI_RATE_MIN || rate > ARI_RATE_MAX) {
        strcpy(info->reason, "rate out of range");
        return ARI_DRV_REFUSED;
    }
    if (ms < ARI_QUANTUM_MIN_MS || ms > ARI_QUANTUM_MAX_MS) {
        strcpy(info->reason, "quantum out of range (2-200 ms)");
        return ARI_DRV_REFUSED;
    }
    quantum = rate * ms / 1000;
    d = AllocVec(sizeof(*d), MEMF_PUBLIC | MEMF_CLEAR);
    if (d)
        d->block = AllocVec(quantum * 4, MEMF_PUBLIC | MEMF_CLEAR);
    if (!d || !d->block) {
        if (d)
            FreeVec(d);
        strcpy(info->reason, "out of memory");
        return ARI_DRV_FAILED;
    }
    d->rate = rate;
    d->quantum = quantum;
    d->quantum_us = (ULONG)((uint64_t)quantum * 1000000 / rate);
    info->rate = rate;
    info->quantum = quantum;
    info->latency_us = d->quantum_us;
    info->layout = ARI_OUT_S16_STEREO;
    *out = d;
    return ARI_DRV_ACTIVE;
}

static void close_common(struct ari_driver *d)
{
    FreeVec(d->block);
    FreeVec(d);
}

static int32_t start(struct ari_driver *d)
{
    d->next_us = server_now_us();
    return 0;
}

static void stop(struct ari_driver *d)
{
    (void)d;
}

static int32_t get_block(struct ari_driver *d, struct ari_out_block *blk)
{
    ULONG now = server_now_us();
    LONG late = (LONG)(now - d->next_us);

    if (late < 0)
        return 0;
    /* Far behind (the machine was busy): skip ahead rather than catch up. */
    if (late > (LONG)(4 * d->quantum_us))
        d->next_us = now;
    d->next_us += d->quantum_us;
    blk->plane[0] = d->block;
    blk->plane[1] = blk->plane[2] = blk->plane[3] = NULL;
    blk->frames = d->quantum;
    return 1;
}

static uint32_t latency_us(struct ari_driver *d)
{
    return d->quantum_us;
}

/* ---- null --------------------------------------------------------------- */

static uint32_t null_open(struct ari_driver **out, const struct ari_output_request *req,
                          struct ari_output_info *info)
{
    return open_common(out, req, info);
}

static void null_commit(struct ari_driver *d)
{
    (void)d;
}

const struct ari_driver_ops out_null_ops = {
    ARI_DRIVER_VERSION, sizeof(struct ari_driver_ops), "null",
    null_open, close_common, start, stop, get_block, null_commit, latency_us, NULL
};

/* ---- file --------------------------------------------------------------- */

static uint32_t file_open(struct ari_driver **out, const struct ari_output_request *req,
                          struct ari_output_info *info)
{
    uint8_t hdr[ARI_WAV_HEADER_SIZE];
    uint32_t st;

    if (!req->args || !req->args[0]) {
        strcpy(info->reason, "no FILE given");
        return ARI_DRV_REFUSED;
    }
    st = open_common(out, req, info);
    if (st != ARI_DRV_ACTIVE)
        return st;
    (*out)->file = Open((STRPTR)req->args, MODE_NEWFILE);
    ari_wav_header(hdr, req->rate, 2, 0);
    if (!(*out)->file || Write((*out)->file, hdr, sizeof(hdr)) != sizeof(hdr)) {
        snprintf(info->reason, sizeof(info->reason), "cannot write %s (error %ld)",
                 req->args, (long)IoErr());
        if ((*out)->file)
            Close((*out)->file);
        close_common(*out);
        *out = NULL;
        return ARI_DRV_FAILED;
    }
    return ARI_DRV_ACTIVE;
}

static void file_commit(struct ari_driver *d)
{
    ULONG n = d->quantum * 4;

    if (d->failed)
        return;
    ari_wav_s16le(d->block, d->quantum * 2);
    if (Write(d->file, d->block, n) != (LONG)n) {
        d->failed = IoErr();
        Printf((STRPTR)"ARI: file output: write failed (error %ld); "
               "the rest is not recorded\n", d->failed);
    } else
        d->bytes += n;
}

/* Rewrite the header with the final size. */
static void file_close(struct ari_driver *d)
{
    uint8_t hdr[ARI_WAV_HEADER_SIZE];

    ari_wav_header(hdr, d->rate, 2, d->bytes);
    if (Seek(d->file, 0, OFFSET_BEGINNING) >= 0)
        Write(d->file, hdr, sizeof(hdr));
    Close(d->file);
    close_common(d);
}

const struct ari_driver_ops out_file_ops = {
    ARI_DRIVER_VERSION, sizeof(struct ari_driver_ops), "file",
    file_open, file_close, start, stop, get_block, file_commit, latency_us, NULL
};
