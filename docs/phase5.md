# Phase 5 record

Phase 5 of [proposal.md](proposal.md) ("Phases for release 1.0"): the
Shell command, the mixer window, prefs files, the module state report,
the installer, user and developer documentation with an example client,
and the Aminet archive. Then the failure cases, a soak, the memory
target, and the success criteria checked against the evidence. What is
left needs real hardware, which only Simon has.

## What was built

| Part | Where | Commit |
| --- | --- | --- |
| Prefs files (`ENV:ARI/Settings`, `ENV:ARI/Streams`), watched while the server runs | `core/src/prefs.c`, `server/main.c` | 14f5718 |
| Module state report: outputs that fail or are refused stay listed with a reason, the server runs on | `server/main.c` | 14f5718 |
| On-demand start (`AriStartServer()`), from `AriOpenStream()` and `ari.audio` | `library/library.c`, `ahi/ari_audio.c` | 14f5718 |
| Ctrl-C breaks a blocking write or drain (`ARIERR_BREAK`); owners named for their Shell command | `library/library.c`, `server/clients.c` | 14f5718 |
| AriCtl, the Shell command | `tools/arictl.c` | dee88fb, a6bb113 |
| AriMixer, the mixer window (ReAction commodity) | `tools/arimixer.c` | 752488a |
| Installer, user docs (`userdocs/`, `ARI.guide`), example client, release archive | `dist/`, `userdocs/`, `examples/`, `scripts/release` | b911827 |
| Failure cases and soak | `scripts/failtest`, `scripts/soaktest`, `bench/leaver.c` | this record |

The user documentation is `userdocs/`, published with MkDocs and turned
into `ARI.guide` for the archive by `scripts/docs2guide.py`.
`scripts/release` builds `build/release/ARI.lha` and `ARI.readme` and
uploads nothing.

## Tests

| Test | Machine | What it shows |
| --- | --- | --- |
| `scripts/itest` | `bench-030` | Prefs at start and live, a failed output listed, on-demand start, owners, Ctrl-C, every AriCtl form |
| `scripts/paulatest` | `bench-030` | Paula taken and given back, RELEASE and RESUME, HOLD changed live |
| `scripts/mixertest` | `bench-030` | AriMixer: opens, follows changes, mutes, hotkeys, menus, hides, one instance |
| `scripts/installtest` | `install-030` (fresh OS 3.2.2) | The archive installed and removed by the Installer through every boot and settings path; the installed files play |
| `scripts/failtest` | `bench-030` | The failure cases below |
| `scripts/soaktest` | `toccata-030` | The soak below |

## Failure cases

The proposal's list ("Testing"), with where each is tested. Each leaves
the machine running and the other streams playing.

| Case | Result | Test |
| --- | --- | --- |
| Client exits without closing | Its streams and notifications are closed within a second; free memory after twenty such clients is within 1.5 KB of before (one ring is 86 KB) | `failtest` |
| A Shell command exits without closing, the Shell lives on | Its streams are closed once another command runs | `failtest` |
| Driver that fails to load | A mode whose driver is missing and one whose driver file is damaged are both listed `failed: cannot open DEVS:AHI/....audio`; the server plays on Paula | `failtest` |
| Hosted mode that cannot be hosted | Mono, missing and malformed modes refused with a reason | `ahitest` |
| Overload on a slow CPU setting | Twelve streams on Paula on a 68030/50 degrade the output to level 4–5 and drop streams, never the oldest; with the load stopped it recovers to no degradation | `failtest` |
| `ari.audio` with the server not running | Allocation starts the server; with no `C:ARI` it fails cleanly and the modes are still listed | `ahiaudiotest` |
| Long soak | See below | `soaktest` |

What the failure cases found and fixed:

- **A dead client in a Shell looked alive.** The server knows a client's
  task by its identity and stack. In a Shell the identity was the
  command's seglist, and the next command is usually loaded at the same
  address, so a command that exited without closing kept its streams
  until the Shell ended. The identity now takes in the command's name
  too (`server/clients.c`, `task_ident`). The same command run again
  straight after still looks the same until another command runs, and
  a command that renames itself (`SetProgramName()`) after opening a
  stream is now taken for gone (`api.md`, "Client and server
  lifetime").
- **AriPlay ignored Ctrl-C when it could not keep up.** It only waited,
  and so only saw a break, when its ring was full; a program starved of
  CPU never fills its ring. It now checks for a break after each block.

Seen and not tested:

- **A driver file that is a program but not a library** (a copy of
  `C:List` as `DEVS:AHI/broken.audio`): the driver task's `OpenLibrary()`
  never returned, so the server never finished starting. This is the
  OS, not ARI: opening a program as a library almost always crashes the
  machine, for any caller, stock AHI included. Under Copperline it hung
  rather than crashed. Nothing to fix in ARI; a damaged file, the
  realistic case, fails cleanly.
- **Overload starves the clients too.** In the overload case the server
  raises its priority when behind, and the twelve clients at priority 0
  then cannot fill their rings, so streams underrun though the mix keeps
  up. The policy times only the mix. In `optimisation.md`.

## Soak

`scripts/soaktest` on `toccata-030` (68030/50): the server on the
Toccata at 22,050 Hz and on Paula, a stream looping on Paula throughout,
and in each round SimplePlay for a second on the card, AriPlay for a
second on Paula, two gain changes and a LIST by AriCtl.

| Figure | Result |
| --- | --- |
| Rounds, time | 750 rounds, 1,794 s of emulated time |
| Clients that failed | 0 (every SimplePlay, AriPlay and AriCtl returned 0) |
| Output underruns, buffers missed | 0 and 0 on both outputs |
| The looping stream | Never ran dry (0 underruns) |
| Free memory, after the first round and at the end | 9,951,272 bytes both |
| Server CPU over the run | 39.2% of the mixing time |

The soak found the worst bug of the phase:

- **A live client could be reaped as gone.** Once a second the server
  looks for each client's task in exec's ready and waiting lists. It
  walked them under `Forbid()` alone, and an interrupt can still move a
  task from one list to the other. On the Toccata that happens all the
  time: `toccata.audio` mixes in a priority-127 process of its own, which
  the card's interrupt signals. When the walk of the waiting list stood
  on that process as it moved, the walk followed it into the ready list
  and ended there, never reaching the client further down. The server
  then closed the client's stream and freed its ring while the client
  was still writing into it. SimplePlay waited for ever (the soak hung at
  rounds 56, 301 and 701 in three runs), and in general the freed ring
  could be written over. The lists are now walked under `Disable()`, as
  exec's own `FindTask()` does (`server/clients.c`, `task_exists`); the
  server's other walk, `adjust_pri`, already did. On Paula alone nothing
  is signalled from an interrupt often enough to show it.

## Memory

The target (`phase0/targets.md`): the server and `ari.library`, code and
static data, 64 KB or less, rings excluded. Measured with
`m68k-amigaos-size` on the release build (`-O3`):

| Part | Code | Data and bss | Total |
| --- | --- | --- | --- |
| Server, `C:ARI` | 78,916 | 10,500 | 89,416 |
| `ari.library` | 5,592 | 8 | 5,600 |
| Together | | | 95,016 |

Over by about 31 KB. The largest parts of the server are the AHI host
(13.5 KB), `main.c` (11.1 KB, and 10 KB of static buffers), the engine
(11.0 KB), the Paula output (9.6 KB) and the prefs parser (8.7 KB);
libnix adds about 6 KB. Much of it is what came after the target was
set: prefs files, hosted AHI drivers, several outputs at once, the
module report. Built `-Os` but for the mixing code (`engine.c`, `mix.c`
and `ring.c` kept at `-O3`), the two come to 62.8 KB; what that costs in
CPU was not measured. Simon's decision: record it, and decide at
tuning, not trade speed for size now. Decided at tuning (Dec 2026): the
target is raised to 128 KB (`phase0/verdict.md`, "Changed since").

## Success criteria for 1.0

From the proposal, against the evidence so far.

| Criterion | Evidence | Status |
| --- | --- | --- |
| Two unmodified low-level AHI programs and a native client play at once through a qualified card and through Paula, each with its own gain, mute and meter | `ahiaudiotest` (two AHI programs, each its own stream), `ahitest` (Toccata and Paula at once), `itest` (gain, mute, meters by AriCtl) | Shown in parts under emulation; not in one run, and not on real hardware |
| Two programs sharing an AHI unit play together as that unit's one stream | `ahiaudiotest`, device units | Done under emulation |
| Latency and CPU targets met on the stated machine | `phase4.md`: native 33–37 ms (Toccata 44.1 kHz), 30–38 ms (Paula 8-bit); AHI program 57–62 ms on the 68030; stop condition passed in Phase 0 | Met under emulation, but the Toccata at 22,050 Hz misses 40 ms and an AHI 6.6 device unit misses 80 ms on the 68060; the memory target is not met |
| Differential against stock AHI passes for the corpus at the fixed threshold | `phase4.md`, corpus | Passes; the corpus has no AHI game or SDL port |
| An `audio.device` program can take Paula from the idle server and the server gets it back; the release control frees Paula on demand | `paulatest` | Done under emulation |
| The failure cases leave the machine running and the remaining streams playing | `failtest`, `ahitest`, `ahiaudiotest`, `soaktest` | Done under emulation |
| Everything the mixer window can do is done by the test suite through the control library alone | AriMixer's actions are gain, pan, mute, master gain, release and resume, save and use; `itest` and `paulatest` do each through AriCtl, which uses only the library | Done |
| The core passes its tests unchanged on a little-endian 64-bit host | `ctest --preset host` (9 tests) on the development Mac; the same tests on m68k by `scripts/amiga-test` | Done |

## Left for Simon

1.0 is not released from here: after this phase Simon decided that
AHI programs must play without AHI installed, so ARI's own `ahi.device`
is Phase 6 of 1.0 ([proposal.md](proposal.md), "`ahi.device`"). The
success criteria above are the proposal's as they stood in Phase 5.

- Real hardware (proposal, "Testing"): a stock A1200, and an accelerated
  machine with a qualified sound card. On the A1200, which Paula
  channels are left and right (`phase0/verdict.md`), and 14-bit
  calibration with a real table.
- The memory target: a decision at tuning (above).
- The release itself: the version to 1.0.0, `scripts/release`, the
  upload to Aminet.
- The application corpus still lacks an AHI game and an SDL port
  (`phase4.md`, "Left for later").
- MultiView on `install-030` shows every AmigaGuide file as plain text,
  so `ARI.guide` opening was not seen there; it should be checked on a
  real system.
