# Phase 4 record

Phase 4 of [proposal.md](proposal.md) ("Phases for release 1.0"):
`ari.audio`, the AHI driver that plays AHI programs through ARI, under
AHI 4 and AHI 6 hosts, with a differential test against stock AHI.
Done so far: the driver, its tests, its latency and the application
corpus. The corpus has no AHI game and no SDL port yet (see the end).

## What was built

| Part | Where | Notes |
| --- | --- | --- |
| Driver | `ahi/ari_audio.c` | `DEVS:AHI/ari.audio`, `lib_Version` 4, built without startup code like `ari.library` |
| Mode file | `ahi/mkmodefile.py` | Writes `DEVS:AudioModes/ARI` at build time |
| Test program | `ahi/ahiclient.c` | An AHI program with a known signal; also marks for latency |
| Latency probe | `bench/latprobe.c` | A native stream's latency against a mark on Paula channel 3 |
| Tests | `scripts/ahiaudiotest`, `scripts/lattest` | On `machines/toccata-060` and `toccata-030` |
| Application corpus | `scripts/corpustest` | On `machines/corpus-060` (`toccata-060` with reqtools) |

### Modes

Hardware ID `0x48`, free in AHI's registry (which ends at `0x47`) and in
AROS's (`docs/phase0/ahi-prefs.md`):

| ID | Name |
| --- | --- |
| `0x00480001` | ARI:16 bit stereo++ |
| `0x00480002` | ARI:16 bit mono |
| `0x00480003` | ARI:HiFi 16 bit stereo++ |
| `0x00480004` | ARI:HiFi 16 bit mono |

The 16-bit modes come first, as the ones for a 68020 or 68030. Rates are
8,000 to 48,000 Hz in seven steps; the driver rounds a request to the
nearest. The modes report realtime and no recording, and are listed with
no server running.

## How the driver works

How `ahi.device` treats its drivers was worked out from the driver
autodoc and from reading AHI's 4.18-era and 6.0 sources, as for Phase 3.
The driver contains nothing from AHI and builds against the toolchain
SDK's `libraries/ahi_sub.h`.

- **One stream per allocation.** Each `AHI_AllocAudio()` becomes its own
  ARI stream with its own gain, mute and meter. A low-level program is a
  stream named after the program; a device unit is one stream, "AHI device
  unit", for all its users. Nothing in `ahi.device` stops a driver from
  having several allocations at once; all the driver's state hangs off the
  allocation.
- **AHI mixes, the driver paces.** Allocation returns `MIXING`, `TIMING`,
  `KNOWSTEREO` and `KNOWHIFI`. On start, a puller process per allocation
  opens the stream and calls AHI's hooks, in the autodoc's order: player,
  pre-timer, mixer (unless the pre-timer says skip), post-timer. It writes
  each pass to the stream, then waits until the server signals that the
  stream is below its 20 ms watermark. HiFi passes (32-bit) are cut to
  16-bit.
- **Both hosts.** Only the v4 interface is used: the raw `PreTimer` and
  `PostTimer` function pointers, which AHI 4 and AHI 6 both fill in. The
  v6 hook fields do not exist in a v4 control structure. The pass length
  (`ahiac_BuffSamples`) is read after the player hook on every pass, as a
  program may change the player rate while playing.
- **Disable and Enable** are `Forbid()` and `Permit()`, and the puller
  mixes under `Forbid()`. AHI changes channel data between them from any
  task, including from inside the player hook, with no other lock. AHI
  also allows `AHI_SetVol()`, `AHI_SetFreq()` and `AHI_SetSound()` from
  interrupts, and `Forbid()` does not keep those out of a pass: a change
  from an interrupt can land in the middle of one. Mixing under
  `Disable()` would block interrupts for milliseconds, so this stays as
  AHI's own `device.audio` has it.
- **No server, no allocation.** The library opens without the server, so
  AHI prefs and `AHI_GetAudioAttrs()` work. Allocation fails if the
  server's port is missing. If the server quits during play, the puller
  keeps calling AHI's hooks in real time and discards the result, so the
  program carries on unheard; an AHI 4.18 device unit would otherwise
  stop the machine (below).

### AHI 4.18's device units and the puller's priority

`ahi.device` 4.180 (October 1997, the version on Aminet) runs each unit
in a process at priority 50. With the puller at the server's priority 10,
the first write to a unit stopped the machine. The unit process had
started the sound and never waited again, so nothing below 50 ran.
AHI's source from December 1998 has, at that point, a busy-wait until the
mixer has begun the sound, commented out and replaced by a `Wait()`; the
1997 binary behaves as if it still has it (not disassembled). Drivers such
as `toccata.audio` mix in an interrupt or at priority 127, so it never
mattered to them.

Two changes were needed:

- **The puller runs at 60**, above AHI's unit processes. `device.audio`,
  AHI's own loop driver, uses 127.
- **Enable kicks the puller.** The puller normally waits for the server's
  watermark signal, and the server (priority 10) is starved too while the
  unit spins. So when Enable comes from a task above the server's
  priority, other than the puller, the puller may mix one pass ahead
  without the server. A later kick before the server next signals waits
  up to a pass and 40 ms for the server's own signal, on a `timer.device`
  request so that the signal is heard at once (see "Application
  corpus"). A server that is only ahead asks by then and the pass is its
  own; a starved one does not, and the puller mixes anyway. So a unit is
  never left spinning, and kicks do not pile passes into the ring.

The cost: when the CPU runs short, AHI programs win and ARI's outputs
run dry, as they would under native AHI with a card mixing at 127.

## Tests

`scripts/ahiaudiotest [v4|v6] [MACHINE]`, by default on
`machines/toccata-060` (`toccata-030` on a 68060). At 44.1 kHz a 68030/50
has no CPU left for ARI, AHI's mixer and the card together, and this is a
correctness test. `v4` uses the machine's AHI 4.18. `v6` fetches AHI 6.0's
`ahi.device` (6.6) from Aminet into `build/ahi6`, checks its hash, installs
it and flushes the one loaded at boot. The script checks which version
opened. Under both hosts:

- **Without the server** both stereo modes are listed and report realtime,
  and allocation fails cleanly.
- **Differential.** The same AHI program plays the same signal through
  `ari.audio` (to ARI's Toccata output, `ahi:0x000A0003,44100`) and on the
  Toccata directly (`0x000A0001`, `0x000A0007`, and unit 1 set to
  `0x000A0001`). Half a second from the middle of each `ari.audio` run is
  aligned in the direct run by cross-correlation and compared by error
  energy. Threshold 60 dB below the signal.

  | Path | Under AHI 4.18 | Under AHI 6.6 |
  | --- | --- | --- |
  | Low-level, 16-bit | identical | identical |
  | Low-level, HiFi | identical | identical |
  | Device unit, 16-bit | identical | identical |

  The signal is a sine plus noise, so it lines up at one place only. ARI's
  output passes 16-bit stereo at the output's rate through at unity gain,
  so the samples reaching the card are the same. In one check, aligned
  one period of the loop later, a HiFi run differed by at most 1 LSB
  (-72 dB).
- **Two programs at once** each get their own stream (`AriCtl LIST`), and
  their mix is 1.4 times one program's level.
- **No underruns** on ARI's output.
- **The server quits under a device unit** (`AriCtl QUIT FORCE` while it
  plays) and the machine carries on.

## Application corpus

`scripts/corpustest [MACHINE]`, by default on `machines/corpus-060`
(68060/50, AHI 4.18, the Toccata). Real AHI programs, unmodified, each
play the same material through `ari.audio` (to ARI's Toccata output) and
then on the Toccata directly, and the card's output is compared as in
`ahiaudiotest`: half a second from the middle of each `ari.audio` run,
aligned in the direct run by cross-correlation, error energy at least
60 dB below the signal. The programs are fetched from Aminet into
`build/corpus` and checked against pinned SHA-256 hashes; nothing
third-party is in the tree. The test material is generated by the
script (an 8-second WAV, a sine on each side plus noise, and a
four-channel ProTracker module from synthetic samples), except the MP3.
Everything is driven from a Shell script: arguments, prefs files written
by the script, `HiP QUIT` and ARexx. No program needs a mouse click, so
AmiPilot is not used.

| Program | Version | Aminet | AHI path | Driven by | Through `ari.audio` against direct |
| --- | --- | --- | --- | --- | --- |
| Play16 | 1.10 | `mus/play/Play16.lha` | Low-level, mode as an argument | Arguments | Identical |
| HippoPlayer (MIT) | 2.67 | `mus/play/hippoplayerupdate.lha` | Low-level, its PS3M mixer | A prefs file with AHI on and the mode; `HiP QUIT` | Identical |
| DeliTracker (freeware) with AHI-NotePlayer (PD) | 2.32, 1.8 | `mus/play/DeliTracker232.lha` | Low-level, through the noteplayer | ARexx; the noteplayer's prefs file | Identical |
| AmigaAMP, with mpega.library 2.4 and asyncio.library 39.2 | 2.25 | `mus/play/AmigaAMP.lha` | Device unit 0 (1 directly) | `ENV:AmigaAMP.prefs`; ARexx `QUIT` | Identical |
| AmigaAMP, HippoPlayer and `AriPlay` at once | | | Two `ari.audio` streams and a native one | | No underruns or dropouts |

The MP3 is `mods/boray/01-IAmCreated.mp3` (44.1 kHz stereo). Besides
the differential, every program's stream must show in `AriCtl LIST`
under its own name with a non-zero peak and no underruns ("AHI device
unit" for AmigaAMP, "AHI-NotePlayer" for DeliTracker's noteplayer), ARI's
output must not underrun or miss a buffer, and no run may hold 64 or more frames of
digital silence. At once, the mix must be louder than any one program
alone. HippoPlayer's prefs layout is from its source (`puu016.s` at
v2.67); AHI-NotePlayer's (24 bytes, read from `ENV:DeliConfig`) is from
its disassembly. DeliTracker picks the cheapest noteplayer, which is its
built-in Paula one, so the script removes that genie over ARexx and
loads AHI-NotePlayer as the only external one.

CPU at 44.1 kHz on the 68060/50 (`bench/idlecpu`, idle baseline
12,377,825 passes/s):

| Program | Through `ari.audio` | Toccata directly |
| --- | --- | --- |
| Play16 | 32.3% | 16.8% |
| HippoPlayer | 34.6% | 19.1% |
| DeliTracker | 32.8% | 17.2% |
| AmigaAMP | 74.7% | 57.7% |
| AmigaAMP, HippoPlayer and `AriPlay` at once | 96.3% | |

What the corpus found:

- **The puller heard the server up to a tick late.** After a second
  kick, the puller waited for the server's signal by polling it between
  `Delay(1)` calls, so it saw the signal up to 20 ms late and the stream
  ran dry meanwhile. With the original driver, AmigaAMP's stream
  underran 9 times in 8 seconds (12 gaps of about 820 frames in the
  capture, and a differential of +1.2 dB), DeliTracker's once, and the
  three at once 7 times. The puller now waits on a `timer.device`
  request and the server's signal together, so it wakes as soon as the
  server signals. With that, every program is identical to its direct
  run and nothing underruns.
- **A decoder at the server's priority.** AmigaAMP decodes at priority 10
  by default, the server's priority. The two then share the CPU in
  round-robin turns of up to 80 ms, longer than an output's buffer, and
  ARI's output underran 126–128 times in a run. The server now sets its
  own priority while streams are open (`adjust_pri` in `server/main.c`):
  11 as soon as streams open; above a task at its priority found ready
  on three wakes in a row (not a file system's burst); and, if an output
  still falls behind with no such task, one step, at most once a second.
  Never 20 or more (`input.device`), and back to where it was when no
  streams are open. A hosted driver's task runs at 19, so taking a card
  never waits for a task the server has risen above. The corpus runs AmigaAMP's decoder at its
  default of 10, and `AriPlay` at 10 too: a client below a decoder that
  takes nearly all the CPU is starved like any program, and its own
  priority is the client's to set.
- **AmigaAMP at low memory.** With the MP3 (4.7 MB) and the WAV in `RAM:`,
  the machine's 8 MB of fast RAM was nearly gone (under 1 MB in one
  block). AmigaAMP 2.25 then opened its unit and never played: its
  decoder ran at full CPU without writing to the unit, through ARI and
  on the Toccata directly alike, and at priority 5 the Shell running the
  test never ran again. ARI was healthy throughout (the server mixing,
  the puller writing its 882-frame passes, the stream's ring moving at
  44.1 kHz). The corpus plays the MP3 from `ARI:`.
- **A stale Toccata buffer.** Now and then one program's differential
  failed (Play16 at −3.9 dB in one run), a different program each time
  and not every run. The capture held 220
  frames that the card had already played, 660 frames earlier, and
  everything after was 220 frames late. That is one of ARI's driver
  buffers, not the program's: Play16's buffers are 0.74 s and AHI's passes
  882 frames, and ARI's hook pads a short ring with silence, so neither
  can repeat audio. `toccata.audio` turns three mix buffers. When the
  card has taken one it moves on and signals a priority-127 process to
  mix the next, which calls ARI's hook. If that process runs only after
  the card has moved on twice, the card plays a buffer the hook never
  filled again, and the stream shifts by one buffer. ARI's hook now
  counts this: the driver hands it its buffers in turn, and one out of
  turn is a buffer missed. The run with Play16 at −3.9 dB had 3. A
  `Forbid()` is what holds the process off: adding a 12 ms spin under
  `Forbid()` to every tenth `ari.audio` pass gave 492 missed buffers in
  40 s, each with the same 220-frame shift; 3 ms on every pass, or under
  `Disable()`, gave none. `ari.audio`'s own pass takes 0.3–2 ms under
  `Forbid()`, so the long ones come from elsewhere, and the program and
  its timing only decide where one lands. The adapter's buffering
  predates raising the server's priority, and the server from before
  that is as fragile: with a 6 ms spin every tenth pass it underran 69
  times in 40 s and the stream shifted. On the Toccata directly AHI's buffers are 882 frames, so a
  `Forbid()` has four times the room.

  The fix is in ARI's output, not `ari.audio`: below 128 frames
  `toccata.audio` mixes in the card's interrupt as it takes a buffer, and
  no `Forbid()` delays that. The adapter now asks for a player rate that
  gives buffers of at most 120 frames (368 Hz at 44.1 kHz, so 120-frame
  buffers; still 200 Hz, 110 frames, at 22,050 Hz). The ring keeps the
  same buffering in time, four 5 ms periods and a quantum less the
  driver's two buffers, so the latency is unchanged; the hook wakes the
  server only when it has room for a quantum, as it is now called up to
  400 times a second. With the same 6 ms spin there are no misses and no
  underruns, and with 12 ms no misses (the server's ring, 10 ms of slack,
  then underruns, as it should). ARI prints the count when it quits
  (`ARI: output 1, 0 underruns, 0 buffers missed`) and the corpus fails
  on any.

  With the hook in an interrupt, the server lost the turns that process
  had been giving it. A task woken by a higher one's signal runs only
  after the task it preempted has finished its turn, unless it is above
  it; the priority-127 process, waking 200 times a second, put AmigaAMP's
  decoder (at 10, the server's priority) back behind the server each
  time. Without it, the decoder kept the CPU for its whole turn when it
  started, and ARI's output underran 30 times in a row, about 100 ms.
  The server now treats the first wake with streams open as falling
  behind and rises at once above any task at its priority (`DF0` at 10
  on these machines, so to 11), rather than after finding one sharing
  turns, which needs turns to find.
- **A direct run's start.** Once DeliTracker on the Toccata directly
  played 70 frames, then 2180 of digital silence, then the module. The
  corpus counted that as a dropout, and aligned from the first frames,
  so the differential failed too (+0.9 dB). The direct runs are the
  reference, played by AHI without ARI, so the corpus now takes a run's
  onset as the end of the last silence of 64 frames or more in its first
  second, aligns from the two onsets, and counts a direct run's dropouts
  from its onset. Every dropout through `ari.audio` still counts, and the
  differential still fails on a stale buffer (the capture with Play16 at
  −3.9 dB fails as before).
- **The ILBM datatype.** The machine's boot runs `AddDataTypes REFRESH`,
  but only the built-in types end up registered, so AmigaAMP's skin
  (ILBM) would not load. The script adds `DEVS:DataTypes/ILBM` itself.

## Latency

Measured from the moment a sound is started to the moment it is heard,
against a mark on Paula channel 3 started in the same `Disable()` (as
`bench/latprobe` does for native streams). The target for an AHI program
through `ari.audio` is 80 ms (`docs/phase0/targets.md`).

| Path | 68030/50, AHI 4.18 | 68060/50, AHI 4.18 | 68060/50, AHI 6.6 |
| --- | --- | --- | --- |
| Low-level program through `ari.audio` | 57–62 ms | 64–67 ms | 64–67 ms |
| Device unit through `ari.audio` | 54–60 ms | 52–71 ms | 81–91 ms |
| Low-level program, Toccata directly | 68–71 ms | 51–71 ms | 68–71 ms |
| Device unit, Toccata directly | 51–162 ms | 51–162 ms | 51–162 ms |

All at 44.1 kHz on the Toccata. A low-level program meets the target, and
is heard sooner through ARI than on the card directly. A device unit adds
AHI's own 20 ms passes (units never set a player rate, so they mix 50
times a second). Under AHI 6.6 that path just misses 80 ms. The target
names AHI programs, and the low-level figure is the one recorded in
`docs/phase0/verdict.md`.

The 68060 columns are from after the stale-buffer fix (shorter driver
buffers, above), which added about 5 ms through `ari.audio`: before it,
58–60 ms for a low-level program under both hosts, and 56–67 and 76–87 ms
for a device unit. The cause is not found. It is not the hook waking
the server less often, nor the server's priority (each put back on its
own changed nothing). Total buffering on the output is unchanged, and
native streams got faster. The 68030 column is from before the fix.

### Native streams

`scripts/lattest` on `toccata-030`, for `docs/phase0/targets.md`'s 40 ms
native target:

| Output | Latency |
| --- | --- |
| Toccata at 44,100 Hz | 33–37 ms (37–40 ms before the stale-buffer fix) |
| Paula, 8-bit | 30–38 ms |
| Toccata at 22,050 Hz (reported only) | 50–58 ms |

Getting the Toccata there changed the adapter's buffering (from Phase
3's 67–69 ms at 44.1 kHz):

- **Driver buffers of 5 ms**, not 10 (the adapter asks for a player rate
  of 200 Hz). Since the corpus, at most 120 frames, which at 44.1 kHz is
  2.7 ms (see "A stale Toccata buffer" above).
- **The ring holds two 5 ms periods and a quantum**, not one buffer and
  two quanta. The server tops the ring up in quanta after each hook call,
  so two periods leave a whole driver period of slack. With the shorter
  buffers the ring holds more, so the total stays the same.
- **CPU.** One 44.1 kHz stream on the 68030/50 went from 57.0% to 59.9%.

At 22,050 Hz the Toccata misses 40 ms. `toccata.audio`'s two 512-byte swap
buffers and the board's 1 KB FIFO are fixed in bytes, so they hold twice
as long at half the rate, and ARI cannot change them. At that rate
`toccata.audio` also calls the hook from a software interrupt, as its
buffers are below 128 frames, and that works.

## CPU on a 68030/50

Idle counter at priority −128 (`bench/idlecpu`, baseline 1,827,353
passes/s), Toccata and ARI at 22,050 Hz, one AHI channel looping a 16-bit
sample at the mixing rate, AHI 4.18:

| Load | CPU |
| --- | --- |
| AHI program on the Toccata directly | 13.8% |
| AHI program through `ari.audio`, 16-bit, to the Toccata | 35.0% |
| The same, HiFi | 49.9% |
| Two AHI programs through `ari.audio`, 16-bit, to the Toccata | 48.2% |
| AHI program through `ari.audio`, 16-bit, to Paula (14-bit) | 34.2% |

An AHI program through `ari.audio` costs ARI's one stream (31.1% on the
Toccata in Phase 3) plus AHI's mixer for its own pass. HiFi adds about 15
points, as Phase 0 measured for AHI's HiFi mixer. That is why the 16-bit
modes come first.

## Left for later

- **An AHI game and an SDL port** for the corpus (proposal, "Testing").
  None was found that is freely redistributable, complete on Aminet,
  fits AGA with 8 MB of Zorro II fast RAM, and makes sound without input.
  ADoom 1.4.1 (`game/shoot`) is the nearest candidate: its demo loop
  plays sound effects unattended, but it needs a WAD, which Aminet does
  not have. A game's sound depends on its timing, so the check would be
  the fallback (a stream in `AriCtl LIST`, no underruns, a plausible
  level), not a differential.
- **A fixed server priority** as a setting (for example 15, or above
  `input.device` on a fast machine), in place of the automatic one, for
  consistent timing in tests and for those who prefer it.
- **Executive** (Aminet `util/misc/Executive`), a scheduler that sets
  tasks' priorities from their CPU use, may lower the server. Direct
  support for it, if wanted, comes later.
- **Recording.** `ari.audio` reports no recording; ARI has no capture yet.
- **Volume controls.** `HardwareControl` does nothing. Gain and mute
  belong to the stream, through ARI's controls.
- **Real hardware.** All figures are from Copperline.
