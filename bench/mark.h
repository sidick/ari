/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * A time mark on Paula channel 3 for latency probes (bench/latprobe,
 * ahi/ahiclient; docs/phase4.md). Channel 3 loops a constant level from
 * chip RAM, and the mark turns its volume up or down, which takes effect
 * at once; the captured paula-3 stem shows when.
 *
 * Channel 3 is driven without asking audio.device: use it only where
 * nothing else plays on channel 3 (ARI's Paula output in 8-bit mode uses
 * channels 0 and 1).
 */

#ifndef ARI_BENCH_MARK_H
#define ARI_BENCH_MARK_H

#include <string.h>

#include <exec/memory.h>
#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include <proto/exec.h>

static UBYTE *mark_level;

static void mark(int on)
{
    volatile struct Custom *hw = (volatile struct Custom *)0xdff000;

    hw->aud[3].ac_vol = on ? 64 : 0;
}

/* Channel 3 playing silently; 0 without chip RAM. */
static int mark_start(void)
{
    volatile struct Custom *hw = (volatile struct Custom *)0xdff000;

    mark_level = AllocMem(8, MEMF_CHIP);
    if (!mark_level)
        return 0;
    memset(mark_level, 0x60, 8);
    mark(0);
    hw->aud[3].ac_ptr = (UWORD *)mark_level;
    hw->aud[3].ac_len = 4;
    hw->aud[3].ac_per = 124;
    hw->dmacon = DMAF_SETCLR | DMAF_AUD3;
    return 1;
}

/* After a successful mark_start() only. */
static void mark_end(void)
{
    volatile struct Custom *hw = (volatile struct Custom *)0xdff000;

    hw->dmacon = DMAF_AUD3;
    mark(0);
    FreeMem(mark_level, 8);
    mark_level = NULL;
}

#endif
