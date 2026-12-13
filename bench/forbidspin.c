/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * A program that stops the OS the way a game does, for scripts/forbidtest
 * (docs/optimisation.md, "Forbid() tolerance"):
 *
 *   forbidspin MS forbid|disable SECS
 *
 * At priority 0, spins for MS ms under Forbid() or Disable(), then sleeps
 * 100 ms, repeatedly, for SECS seconds (the same disturbance as
 * proto/paularing's). MS 0 only sleeps.
 */

#include <devices/timer.h>
#include <exec/exec.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Device *TimerBase;

static ULONG eclock(void)
{
    struct EClockVal ev;

    ReadEClock(&ev);
    return ev.ev_lo;
}

int main(int argc, char **argv)
{
    struct MsgPort *port;
    struct timerequest *treq;
    ULONG ms, secs, efreq, rounds, i;
    int disable;

    if (argc != 4 || (strcmp(argv[2], "forbid") && strcmp(argv[2], "disable"))) {
        printf("usage: forbidspin MS forbid|disable SECS\n");
        return 20;
    }
    ms = (ULONG)atol(argv[1]);
    disable = !strcmp(argv[2], "disable");
    secs = (ULONG)atol(argv[3]);
    if (ms > 1000 || !secs) {
        printf("forbidspin: MS is 0 to 1000, SECS at least 1\n");
        return 20;
    }

    port = CreateMsgPort();
    treq = port ? (struct timerequest *)CreateIORequest(port, sizeof(*treq)) : NULL;
    if (!treq || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &treq->tr_node, 0)) {
        printf("forbidspin: no timer.device\n");
        if (treq)
            DeleteIORequest((struct IORequest *)treq);
        if (port)
            DeleteMsgPort(port);
        return 20;
    }
    TimerBase = treq->tr_node.io_Device;
    {
        struct EClockVal ev;
        efreq = ReadEClock(&ev);
    }

    SetTaskPri(FindTask(NULL), 0);
    rounds = secs * 1000 / (ms + 100);
    for (i = 0; i < rounds; i++) {
        ULONG t0, ticks = ms * efreq / 1000;

        if (ms) {
            if (disable)
                Disable();
            else
                Forbid();
            t0 = eclock();
            while (eclock() - t0 < ticks)
                ;
            if (disable)
                Enable();
            else
                Permit();
        }
        Delay(5);
    }
    printf("forbidspin: %lu x %lu ms %s\n", (unsigned long)rounds, (unsigned long)ms,
           disable ? "Disable()" : "Forbid()");

    CloseDevice(&treq->tr_node);
    DeleteIORequest(&treq->tr_node);
    DeleteMsgPort(port);
    return 0;
}
