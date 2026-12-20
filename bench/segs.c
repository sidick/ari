/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * segs NAME...
 *
 * Prints where the hunks of running code are, for attributing a Copperline
 * instruction profile to functions (scripts/perf profile): for each NAME,
 * the command a CLI process of that name is running (its cli_Module
 * seglist), or ARI's own ari.library, ahi.device or ari.audio by that name
 * on exec's lists (each keeps its seglist after the Library structure).
 * Any other library or device on exec's lists (stock AHI's ahi.device, a
 * driver) is looked for by its Open vector: see foreign_seg().
 * One line per hunk: "segs NAME hunk N 0xSTART 0xSIZE", or "segs NAME ?"
 * when nothing of that name is found.
 */

#include <dos/dosextens.h>
#include <exec/execbase.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <string.h>

extern struct ExecBase *SysBase;

struct AriLibBase {              /* ari.library, ahi.device and ari.audio alike */
    struct Library lib;
    UWORD pad;
    BPTR seglist;
};

static void hunks(const char *name, BPTR seg)
{
    int n = 0;

    while (seg) {
        ULONG *p = (ULONG *)BADDR(seg);

        Printf((STRPTR)"segs %s hunk %ld 0x%08lx 0x%lx\n", (ULONG)name, (ULONG)n++,
               (ULONG)(p + 1), p[-1] - 8);
        seg = (BPTR)p[0];
    }
}

/* Is the longword after a library's Library structure a seglist of the
 * library's own code? ARI's libraries keep theirs there; another library
 * of the same name (AHI's ahi.device) has something else. The test: a
 * chain of at most 8 hunks of sane length, one of which holds the
 * library's own id string. */
static int lib_seglist_plausible(struct AriLibBase *base)
{
    BPTR seg = base->seglist;
    ULONG id = (ULONG)base->lib.lib_IdString;
    int n = 0, found = 0;

    /* A BPTR to below 0x10000000 (accelerator RAM is at 0x08000000); a
     * plain pointer into that RAM does not pass. */
    if (!seg || ((ULONG)seg & 0xfc000000))
        return 0;
    while (seg && n++ < 8) {
        ULONG *p = (ULONG *)BADDR(seg);
        ULONG len = p[-1];

        if (len < 8 || len > 0x100000 || (p[0] & 0xfc000000))
            return 0;
        if (id >= (ULONG)(p + 1) && id < (ULONG)p + len)
            found = 1;
        seg = (BPTR)p[0];
    }
    return found && !seg;
}

/* The hunk of a library that is not ARI's, by the code its Open vector
 * jumps to: a loaded hunk is an allocation of its length, the BPTR to the
 * next hunk, then the code, and a library's first hunk begins with
 * "moveq #-1,d0; rts". Looked for backwards from the Open function, on
 * AllocMem's 8-byte grid, up to 256 KB. A guess, good enough to tell whose
 * code a profile's samples are in; 0 when nothing fits (Open in a later
 * hunk, or a first hunk that begins otherwise). Called under Forbid(). */
static BPTR foreign_seg(struct Library *lib)
{
    ULONG open, a, low = 0;
    UWORD *vec = (UWORD *)((UBYTE *)lib - 6);
    struct MemHeader *mh;

    if (vec[0] != 0x4ef9)
        return 0;
    open = *(ULONG *)(vec + 1);
    /* Only in the RAM the function is in: not below a ROM library, nor
     * off the bottom of the memory. */
    for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ;
         mh = (struct MemHeader *)mh->mh_Node.ln_Succ)
        if (open >= (ULONG)mh->mh_Lower && open < (ULONG)mh->mh_Upper)
            low = (ULONG)mh->mh_Lower;
    if (!low)
        return 0;
    for (a = open & ~7UL; a >= low && open - a < 0x40000; a -= 8) {
        ULONG *p = (ULONG *)a;

        if (p[2] == 0x70ff4e75 && p[0] > 12 && p[0] <= 0x100000 && !(p[0] & 3) &&
            a + p[0] > open && !(p[1] & 0xfc000000))
            return (BPTR)((a + 4) >> 2);
    }
    return 0;
}

/* The seglist of a process: the command its CLI runs, else its own code
 * (pr_SegList is an array of seglists: element 0 its length, element 3
 * the program's). */
static BPTR proc_seg(struct Task *t)
{
    struct Process *p = (struct Process *)t;
    struct CommandLineInterface *cli;
    ULONG *arr;

    if (t->tc_Node.ln_Type != NT_PROCESS)
        return 0;
    cli = (struct CommandLineInterface *)BADDR(p->pr_CLI);
    if (cli && cli->cli_Module)
        return cli->cli_Module;
    arr = (ULONG *)BADDR(p->pr_SegList);
    return arr && arr[0] >= 3 ? (BPTR)arr[3] : 0;
}

/* Does the CLI process run a command whose file name is NAME? (A command
 * started with Run is a process called "Background CLI"; the command's
 * name is in its CLI structure, as a BSTR, with its path.) */
static int runs(struct Task *t, const char *name)
{
    struct Process *p = (struct Process *)t;
    struct CommandLineInterface *cli;
    UBYTE *cmd;
    int len, n = strlen(name), i;

    if (t->tc_Node.ln_Type != NT_PROCESS || !p->pr_CLI)
        return 0;
    cli = (struct CommandLineInterface *)BADDR(p->pr_CLI);
    cmd = (UBYTE *)BADDR(cli->cli_CommandName);
    if (!cmd || (len = cmd[0]) < n)
        return 0;
    for (i = 0; i < n; i++) {
        int a = cmd[1 + len - n + i], b = name[i];

        if (a >= 'A' && a <= 'Z')
            a += 0x20;
        if (b >= 'A' && b <= 'Z')
            b += 0x20;
        if (a != b)
            return 0;
    }
    return len == n || cmd[len - n] == '/' || cmd[len - n] == ':';
}

/* Every process running a command of that name (a program started twice
 * is loaded twice), else the task or library of that name. */
static int find(const char *name)
{
    struct Task *t;
    struct Node *nd;
    struct List *lists[2];
    BPTR seg, segs[8];
    int i, n = 0;

    /* The seglists are collected under Forbid() and printed after it:
     * Printf() can wait, which would break it. */
    Forbid();
    lists[0] = &SysBase->TaskReady;
    lists[1] = &SysBase->TaskWait;
    for (i = 0; i < 2; i++)
        for (nd = lists[i]->lh_Head; nd->ln_Succ; nd = nd->ln_Succ)
            if (n < 8 && runs((struct Task *)nd, name) && (seg = proc_seg((struct Task *)nd)))
                segs[n++] = seg;
    if (!n) {
        t = FindTask((STRPTR)name);
        seg = 0;
        if (t)
            seg = proc_seg(t);
        if (!seg) {                 /* no task, or one made without a seglist (a device's own) */
            nd = FindName(&SysBase->LibList, (STRPTR)name);
            if (!nd)
                nd = FindName(&SysBase->DeviceList, (STRPTR)name);
            if (nd && lib_seglist_plausible((struct AriLibBase *)nd))
                seg = ((struct AriLibBase *)nd)->seglist;
            else if (nd)
                seg = foreign_seg((struct Library *)nd);
        }
        if (seg)
            segs[n++] = seg;
    }
    Permit();
    for (i = 0; i < n; i++)
        hunks(name, segs[i]);
    return n;
}

int main(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++)
        if (!find(argv[i]))
            Printf((STRPTR)"segs %s ?\n", (ULONG)argv[i]);
    return 0;
}
