# Stacks

What each part of ARI runs on, how much of it is used, and how that is
kept measured. Written in Dec 2026 after a report of a crash on an A4000
that pointed at the stack; the measurements below are from before and
after the fix.

## What was found

- A program started from a Shell runs on the Shell's stack, 4 KB by
  default (`Stack`; `Run` and a `User-Startup` line give the same). Until
  this change `C:ARI`, `AriCtl` and `AriPlay` ran on that, with nothing
  said about it. `AriMixer` alone declared libnix's `__stack` (32 KB) —
  and that declaration did nothing: in the AmigaPorts toolchain the swap
  code (`swapstack.o` in `libnix20.a`) is only linked when something
  references it, and nothing does by itself. Every one of those programs
  ran on whatever stack the Shell gave it.
- Measured, none of them had overrun 4 KB in the test scenarios: the
  server peaks at 2.2 KB, `AriCtl` at 2.6 KB. That leaves little margin
  for a slower file system or a user with `Stack 2000`, and no margin for
  `AriMixer`, whose ReAction layout is known to overflow 4 KB
  (`docs/arimixer-design.md`). Nothing measured here explains the A4000
  crash by itself; the fix below removes the stack as a cause.

## The fix

Every program a user runs from a Shell declares `__stack` and takes
`ari_shell_stack()` in CMake, which adds `-Wl,-u,___stkinit` so libnix's
swap code is linked: at start, if the stack the program was given is
smaller than `__stack`, libnix allocates one of that size and moves to it
(and updates `tc_SPLower`/`tc_SPUpper`, so the figures below are of the
new stack). The sizes, each at least three times the measured peak:

| Program | `__stack` | Measured peak | Why this size |
| --- | --- | --- | --- |
| `C:ARI` | 16 KB (`SERVER_STACK`) | 2,152 B | the task everything depends on; the OS's own calls (file systems, `Printf`) land on it |
| `AriCtl` | 8 KB | 2,564 B (`USE`) | `REPORT` and `SAVE`/`USE` read files and walk `DEVS:AHI` with `MatchFirst()` |
| `AriPlay` | 8 KB | 660 B | reads files; the same allowance as `AriCtl` |
| `AriMixer` | 32 KB | not measured here | ReAction lays the window out recursively on it (`arimixer-design.md`) |

`AriStartServer()` (the on-demand start from the library, which `AriPlay`,
`ari.audio` and `ahi.device` use) also passes `NP_StackSize` 16 KB to
`SystemTagList()`, so the shell that runs `C:ARI` has it from the start;
the server's own `__stack` is what guarantees it either way.

`SimplePlay` (the developer example) is left as it is: 100 bytes of its
own plus the library's 200, on the Shell's 4 KB, and the Developer Guide's
one-line build command stays one line.

The server also paints its stack at start (`stack_paint()`, `server/main.c`:
a fill of the unused part with a pattern, once) and reports the high-water
mark on demand: `ARIA_StackSize` and `ARIA_StackUsed` (`docs/api.md`),
which `AriCtl REPORT` prints as `server: running for N s, stack N bytes
used at most of N`, and the exit line `ARI: stack N bytes used at most of
N`. The scan is 4,096 longword compares, only when asked; nothing per
pass. The feature costs 1.3 KB of code with the swap code (`C:ARI` 120,144
to 121,480 bytes).

## Measurements

Two methods, which agree to within a few hundred bytes.

**Run time** (`scripts/stacktest`, the primary figure): the probe build
(`-DARI_STACKPROBE=ON`, never a release; `include/ari/private/stackprobe.h`)
paints each task's stack at its start and writes the high-water mark to
`T:stackprobe.txt` at its end; a library or device call made on the
caller's stack is bracketed in the calling program, so its own need (the
part below the caller's frames) is measured too. The server's figure is
the shipped one. The scenario on `bench-030` (68030/50, OS 3.2, no AHI),
Shell stack set to 4 KB: the server with Paula, null and file outputs and
one that fails, `AHEAD 4`, the event log on; three players; `AriCtl WATCH`,
`LIST`, a set, an error, `SAVE`, `USE`, `REPORT`, `RELEASE`, `RESUME`; a
Settings reload; a second server refused; a client that exits without
closing (owner gone); a write broken with Ctrl-C; AHI programs through
ARI's `ahi.device` with `ENV:ARI/Units` present (low level, a device unit,
a query, an abort); a forced quit; the server started again on demand and
quit. Figures are bytes from the top of the stack.

| Task | Stack | Peak | Share |
| --- | --- | --- | --- |
| `ARI` server (first run, everything above) | 16,384 | 2,152 | 13% |
| `ARI` server (started on demand, `REPORT`, quit) | 16,384 | 2,112 | 12% |
| `ARI log` (the logger process) | 8,192 | 652 | 7% |
| `AriCtl REPORT` | 8,192 | 2,500 | 30% |
| `AriCtl USE` / `SAVE` | 8,192 | 2,564 / 2,372 | 31% / 28% |
| `AriCtl LIST` / `SET` / `QUIT` / `RELEASE` | 8,192 | 2,208 / 1,924 | 26% / 23% |
| `AriCtl START` / `WATCH` | 8,192 | 1,796 / 1,628 | 21% / 19% |
| `AriPlay` | 8,192 | 660 | 8% |
| `ahi.device` puller (low level, player hook) | 16,384 | 520 | 3% |
| `ahi.device` opener (device unit) | 8,192 | 512 | 6% |

| Entry point, on the caller's stack | Needs |
| --- | --- |
| `AriOpenStream`, `AriGetAttrs`, `AriSetAttrsA`, `AriNextObject`, `AriAddNotify` | 196 |
| `AriCloseStream`, `AriRemNotify`, `AriWriteStream` | 112–132 |
| `AriStartServer` (the server not running: `SystemTagList()`) | 560 |
| `AHI_AllocAudio` (reads `ENV:ARI/Units`; 740 without the file) | 1,256 |
| `OpenDevice` on a unit (the same; 648 without the file) | 1,268 |
| `OpenDevice` low level | 404 |
| `AHI_ControlAudio` (play on) | 356 |
| `AHI_GetAudioAttrs`, `CMD_WRITE`, `AbortIO`, `NSCMD_DEVICEQUERY`, `AHI_LoadSound`, `AHI_SetVol`, `AHI_SetSound`, `AHI_FreeAudio`, `CloseDevice` | 100–196 |

Not measured at run time: `AriMixer` (static below; `scripts/mixertest`
exercises it on its 32 KB), the server's hosted-AHI-driver task (`ARI AHI
driver`, 16 KB; static 132 bytes of its own; it needs a card machine),
`ari.audio`'s puller (16 KB; static 200; needs AHI installed) and the mode
requester (`ahi_req_run`, static 1,064 plus whatever GadTools and
Intuition use of the caller's stack; stock AHI's requester does the same).

**Static** (`scripts/stackcheck`): the Amiga build now writes each
function's frame (`-fstack-usage`) and call graph (`-fcallgraph-info`)
beside the objects (the binaries are byte for byte the same with or
without), and the script sums the deepest chain from each root, resolving
calls through function pointers with a table of the callback functions,
and adds an allowance for the OS call at the bottom (1 KB for a task, 256
bytes for an entry point). Deepest chains: `ARI main` 2,116 (`open_output`,
which holds the calibration file's buffers, logging a line);
`AriCtl main` 2,548 (`keep_in`, the prefs parser); `AriPlay main` 420;
`AriMixer main` 1,872; `ahi.device`'s `DevOpen` 1,352, `DevAllocAudioA`
1,340 (`read_unit_prefs` and the parser's 912-byte frame), `DevBeginIO`
948 (a `CMD_WRITE` logging an error); `ari.library` at most 188
(`LibOpenStreamA` with `start_server`). No frame is unbounded.

## Budgets

`scripts/stacktest` fails when a task has used more than half its stack,
when a painted stack was overrun, when `ari.library` needs more than 1 KB
of a caller's or `ahi.device` more than 1.5 KB, or when the server's
REPORT line does not show a 16 KB stack (the swap not linked).
`scripts/stackcheck` fails when a static chain plus its allowance is over
the same budgets (2 KB for `ahi.device`'s entry points, since the static
figure for `AllocAudio` includes the whole parser frame; 4 KB for the
requester). `scripts/itest` checks the REPORT line on every run. The
promises to callers are in `docs/api.md`, "Stack".

## Leads

- The prefs parser's frame (`parse()`, `core/src/prefs.c`: 12 words of 64
  bytes) is the largest single frame on `ahi.device`'s `AllocAudio` and
  `OpenDevice` paths, on the AHI program's stack. Moving the words into a
  scratch area the caller provides (the device already allocates the
  file buffer) would cut those two entry points to about 500 bytes; the
  cost is 768 bytes more per `struct ari_prefs` (the server keeps three).
  Not done: 1.3 KB on a caller's stack is within what AHI's own
  `AHI_AllocAudio` uses to load a driver, and no program is known to
  suffer.
