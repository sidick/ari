/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* adprobe: Phase 0 probe of audio.device allocation, stealing and locks
 * (throwaway). Two instances run as separate processes:
 *
 *   adprobe hold PREC [lock|nolock] FREEDELAY_MS HOLD_MS
 *       Allocate all four channels at PREC. With "lock", send ADCMD_LOCK and
 *       wait for it to be replied (a steal) for up to HOLD_MS. When stolen,
 *       wait FREEDELAY_MS (simulating cleanup), ADCMD_FREE, then reallocate
 *       with the same key, waiting (no ADIOF_NOWAIT) up to 10 s.
 *       With "nolock", hold for HOLD_MS, then issue a command on the channels
 *       and report what the device says.
 *
 *   adprobe steal PREC HOLD_MS
 *       Allocate all four channels at PREC with ADIOF_NOWAIT, waiting up to
 *       10 s for the reply. Report result and time taken, hold HOLD_MS, free.
 *
 * Every line is stamped with milliseconds of E-clock time, which both
 * processes share. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/audio.h>
#include <devices/timer.h>
#include <exec/memory.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/timer.h>

struct Device *TimerBase;

static struct MsgPort *port;
static struct timerequest *treq;
static ULONG efreq;
static const char *who = "?";

static UBYTE all_channels[] = { 15 };

static ULONG now_ms(void)
{
    struct EClockVal ev;
    unsigned long long t;

    ReadEClock(&ev);
    t = ((unsigned long long)ev.ev_hi << 32) | ev.ev_lo;
    return (ULONG)(t * 1000 / efreq);
}

static void say(const char *msg, long a, long b)
{
    printf("%8lu %-5s %s", (unsigned long)now_ms(), who, msg);
    if (a != -9999)
        printf(" %ld", a);
    if (b != -9999)
        printf(" %ld", b);
    printf("\n");
    fflush(stdout);
}

/* Start io and wait for its reply or ms milliseconds. Returns 1 if it was
 * replied, 0 on timeout (io still pending). */
static int begin_wait(struct IORequest *io, ULONG ms)
{
    ULONG sigs = 1UL << port->mp_SigBit;
    int done = 0;

    BeginIO(io);
    treq->tr_node.io_Command = TR_ADDREQUEST;
    treq->tr_time.tv_secs = ms / 1000;
    treq->tr_time.tv_micro = (ms % 1000) * 1000;
    SendIO(&treq->tr_node);

    for (;;) {
        if (CheckIO(io)) {
            WaitIO(io);
            done = 1;
            break;
        }
        if (CheckIO(&treq->tr_node))
            break;
        Wait(sigs);
    }
    if (!CheckIO(&treq->tr_node))
        AbortIO(&treq->tr_node);
    WaitIO(&treq->tr_node);
    return done;
}

static void delay_ms(ULONG ms)
{
    treq->tr_node.io_Command = TR_ADDREQUEST;
    treq->tr_time.tv_secs = ms / 1000;
    treq->tr_time.tv_micro = (ms % 1000) * 1000;
    DoIO(&treq->tr_node);
}

static struct IOAudio *open_io;  /* the request audio.device was opened with */

/* A request for audio.device; once the device is open, it carries the
 * device pointer from the opening request. */
static struct IOAudio *new_audio(void)
{
    struct IOAudio *io = AllocMem(sizeof(*io), MEMF_PUBLIC | MEMF_CLEAR);

    io->ioa_Request.io_Message.mn_ReplyPort = port;
    io->ioa_Request.io_Message.mn_Length = sizeof(*io);
    if (open_io)
        io->ioa_Request.io_Device = open_io->ioa_Request.io_Device;
    return io;
}

static int allocate(struct IOAudio *io, int prec, int nowait, ULONG timeout)
{
    ULONG t0 = now_ms();

    io->ioa_Request.io_Command = ADCMD_ALLOCATE;
    io->ioa_Request.io_Flags = nowait ? ADIOF_NOWAIT : 0;
    io->ioa_Request.io_Message.mn_Node.ln_Pri = (BYTE)prec;
    io->ioa_Data = all_channels;
    io->ioa_Length = sizeof(all_channels);
    if (!begin_wait(&io->ioa_Request, timeout)) {
        say("allocate: no reply within ms", (long)timeout, -9999);
        AbortIO(&io->ioa_Request);
        WaitIO(&io->ioa_Request);
        return 0;
    }
    if (io->ioa_Request.io_Error) {
        say("allocate: failed, error / after ms", io->ioa_Request.io_Error,
            (long)(now_ms() - t0));
        return 0;
    }
    say("allocate: got unit mask / after ms", (long)(ULONG)io->ioa_Request.io_Unit,
        (long)(now_ms() - t0));
    return 1;
}

static void free_channels(struct IOAudio *io)
{
    io->ioa_Request.io_Command = ADCMD_FREE;
    io->ioa_Request.io_Flags = 0;
    BeginIO(&io->ioa_Request);
    WaitIO(&io->ioa_Request);
    say("free: done, error", io->ioa_Request.io_Error, -9999);
}

static void hold(int prec, int use_lock, ULONG free_delay, ULONG hold_ms)
{
    struct IOAudio *io = new_audio(), *lock = new_audio();
    WORD key;

    say("hold: precedence", prec, -9999);
    if (!allocate(io, prec, 1, 10000))
        return;
    key = io->ioa_AllocKey;

    if (!use_lock) {
        delay_ms(hold_ms);
        /* Any command on channels we no longer own reports it. */
        io->ioa_Request.io_Command = ADCMD_SETPREC;
        io->ioa_Request.io_Flags = 0;
        BeginIO(&io->ioa_Request);
        WaitIO(&io->ioa_Request);
        say("nolock: SETPREC error / unit mask now", io->ioa_Request.io_Error,
            (long)(ULONG)io->ioa_Request.io_Unit);
        if (io->ioa_Request.io_Unit)
            free_channels(io);
        return;
    }

    *lock = *io;
    lock->ioa_Request.io_Command = ADCMD_LOCK;
    lock->ioa_Request.io_Flags = 0;
    if (!begin_wait(&lock->ioa_Request, hold_ms)) {
        say("lock: not stolen within ms", (long)hold_ms, -9999);
        free_channels(io);
        WaitIO(&lock->ioa_Request);
        say("lock: replied after free, error", lock->ioa_Request.io_Error, -9999);
        return;
    }
    say("lock: replied, error (-12 = CHANNELSTOLEN)", lock->ioa_Request.io_Error, -9999);

    delay_ms(free_delay);
    free_channels(io);

    /* Ask for them back with the same key, waiting until they are free. */
    io->ioa_AllocKey = key;
    say("realloc: same key, waiting", key, -9999);
    if (allocate(io, prec, 0, 10000))
        free_channels(io);
}

static void steal(int prec, ULONG hold_ms)
{
    struct IOAudio *io = new_audio();

    say("steal: precedence", prec, -9999);
    if (!allocate(io, prec, 1, 10000))
        return;
    delay_ms(hold_ms);
    free_channels(io);
}

int main(int argc, char **argv)
{
    struct EClockVal ev;

    if (argc < 4) {
        printf("usage: adprobe hold PREC lock|nolock FREEDELAY_MS HOLD_MS\n"
               "       adprobe steal PREC HOLD_MS\n");
        return 20;
    }

    port = CreateMsgPort();
    treq = (struct timerequest *)CreateIORequest(port, sizeof(*treq));
    if (!port || !treq || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &treq->tr_node, 0))
        return 20;
    TimerBase = treq->tr_node.io_Device;
    efreq = ReadEClock(&ev);

    /* Open with no allocation; allocations go through ADCMD_ALLOCATE. */
    open_io = new_audio();
    if (OpenDevice((CONST_STRPTR)AUDIONAME, 0, &open_io->ioa_Request, 0)) {
        printf("adprobe: cannot open audio.device\n");
        return 20;
    }

    if (strcmp(argv[1], "hold") == 0 && argc >= 6) {
        who = "A";
        hold(atoi(argv[2]), strcmp(argv[3], "lock") == 0,
             (ULONG)atol(argv[4]), (ULONG)atol(argv[5]));
    } else if (strcmp(argv[1], "steal") == 0) {
        who = "B";
        steal(atoi(argv[2]), (ULONG)atol(argv[3]));
    } else {
        printf("adprobe: bad arguments\n");
    }

    CloseDevice(&open_io->ioa_Request);
    CloseDevice(&treq->tr_node);
    DeleteIORequest((struct IORequest *)treq);
    DeleteMsgPort(port);
    return 0;
}
