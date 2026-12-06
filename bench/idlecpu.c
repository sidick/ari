/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * idlecpu SECS
 *
 * Counts idle time: a process at priority -128 counts loop passes for SECS
 * seconds and the passes per second are printed. Run it with nothing else
 * going for a baseline, then alongside a load; the load's CPU share is
 * 1 - loaded/baseline (the method of proto/ahicost, docs/phase0).
 */

#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/exec.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdlib.h>

static volatile ULONG idle_count;
static volatile int idle_stop;

static void idler(void)
{
    while (!idle_stop)
        idle_count++;
    Forbid();
    idle_stop = 2;      /* the segment may be unloaded once Forbid() breaks */
}

int main(int argc, char **argv)
{
    struct Process *p;
    LONG secs = argc > 1 ? atol(argv[1]) : 5;
    ULONG c0, c1;

    if (secs < 1 || secs > 600)
        secs = 5;
    p = CreateNewProcTags(NP_Entry, (ULONG)idler, NP_Name, (ULONG)"ari idler",
                          NP_Priority, -128, TAG_DONE);
    if (!p) {
        PutStr((STRPTR)"idlecpu: cannot start the idle counter\n");
        return RETURN_FAIL;
    }
    Delay(50);                  /* settle */
    c0 = idle_count;
    Delay(secs * 50);
    c1 = idle_count;
    /* Under a load that takes every cycle the idler would never run to
     * see the flag. */
    SetTaskPri(&p->pr_Task, 0);
    idle_stop = 1;
    while (idle_stop != 2)
        Delay(1);
    Printf((STRPTR)"idlecpu: %lu passes/s over %ld s\n", (c1 - c0) / secs, secs);
    return RETURN_OK;
}
