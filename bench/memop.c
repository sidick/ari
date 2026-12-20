/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * memop
 *
 * What one memory operand costs on the CPU it runs on: loops of 1024
 * operations over a buffer (its address is printed: fast RAM is what is
 * meant), each printed as CPU clocks an
 * operation in hundredths, taking the CPU for 50 MHz (the test machines,
 * and volamos --clock-mhz 50). "empty" is the loop with no memory operand.
 * Written to check an emulator's timing of the mix loops' add to the
 * accumulator (docs/phase7.md, "Where the time goes beside stock AHI").
 */
#include <proto/exec.h>
#include <proto/timer.h>
#include <devices/timer.h>
#include <stdio.h>
#include <stdint.h>

struct Device *TimerBase;
#define N 1024          /* operations a pass */
#define PASSES 2000

void addl(void *p, long n);  void addw(void *p, long n);  void split(void *p, long n);
void storel(void *p, long n); void readl(void *p, long n); void addw2(void *p, long n);
void addl16(void *p, long n); void empty(void *p, long n);
__asm__(
"_addl:   move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.l d0,(a1)+\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_addw:   move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.w d0,(a1)+\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_addw2:  move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.w d0,(a1)+\n addq.l #2,a1\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_split:  move.l d2,-(sp)\n move.l 8(sp),a1\n move.l 12(sp),d1\n moveq #3,d0\n1: move.l (a1),d2\n add.l d0,d2\n move.l d2,(a1)+\n subq.l #1,d1\n bne.s 1b\n move.l (sp)+,d2\n rts\n"
"_storel: move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: move.l d0,(a1)+\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_readl:  move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.l (a1)+,d0\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_addl16: move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.l d0,(a1)\n lea 16(a1),a1\n subq.l #1,d1\n bne.s 1b\n rts\n"
"_empty:  move.l 4(sp),a1\n move.l 8(sp),d1\n moveq #3,d0\n1: add.l d0,d0\n subq.l #1,d1\n bne.s 1b\n rts\n"
);

static uint64_t now(void) { struct EClockVal ev; ReadEClock(&ev); return ((uint64_t)ev.ev_hi << 32) | ev.ev_lo; }

static void run(const char *name, void (*f)(void *, long), void *buf, uint32_t efreq)
{
    uint64_t t0 = now(), dt; int i;
    for (i = 0; i < PASSES; i++) f(buf, N);
    dt = now() - t0;
    /* CPU clocks an operation at 50 MHz, in hundredths */
    printf("%-8s %lu\n", name, (unsigned long)(dt * 5000000000ULL / efreq / ((uint64_t)N * PASSES)));
}

int main(void)
{
    static struct timerequest tr; struct EClockVal ev; uint32_t efreq; void *buf;
    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK, (struct IORequest *)&tr, 0)) return 20;
    TimerBase = tr.tr_node.io_Device;
    efreq = ReadEClock(&ev);
    buf = AllocVec(N * 16 + 64, MEMF_PUBLIC | MEMF_CLEAR);
    if (!buf) { CloseDevice((struct IORequest *)&tr); return 20; }
    printf("buf %p\n", buf);
    run("empty", empty, buf, efreq); run("addl", addl, buf, efreq); run("addw", addw, buf, efreq);
    run("addw2", addw2, buf, efreq); run("split", split, buf, efreq); run("storel", storel, buf, efreq);
    run("readl", readl, buf, efreq); run("addl16", addl16, buf, efreq);
    run("addl+2", addl, (char *)buf + 2, efreq);
    FreeVec(buf); CloseDevice((struct IORequest *)&tr);
    return 0;
}
