# Phase 4 record

Phase 4 of [proposal.md](proposal.md) ("Phases for release 1.0"):
`ari.audio`, the AHI driver that plays AHI programs through ARI, under
AHI 4 and AHI 6 hosts, with a differential test against stock AHI.
Done so far: the driver, its tests and its latency. Still to do: the
application corpus (see the end).

## What was built

| Part | Where | Notes |
| --- | --- | --- |
| Driver | `ahi/ari_audio.c` | `DEVS:AHI/ari.audio`, `lib_Version` 4, built without startup code like `ari.library` |
| Mode file | `ahi/mkmodefile.py` | Writes `DEVS:AudioModes/ARI` at build time |
| Test program | `ahi/ahiclient.c` | An AHI program with a known signal; also marks for latency |
| Latency probe | `bench/latprobe.c` | A native stream's latency against a mark on Paula channel 3 |
| Tests | `scripts/ahiaudiotest`, `scripts/lattest` | On `machines/toccata-060` and `toccata-030` |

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
  up to a pass and two ticks for the server's own signal. A server that is
  only ahead asks by then and the pass is its own; a starved one does not,
  and the puller mixes anyway. So a unit is never left spinning, and kicks
  do not pile passes into the ring.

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

## Latency

Measured from the moment a sound is started to the moment it is heard,
against a mark on Paula channel 3 started in the same `Disable()` (as
`bench/latprobe` does for native streams). The target for an AHI program
through `ari.audio` is 80 ms (`docs/phase0/targets.md`).

| Path | 68030/50, AHI 4.18 | 68060/50, AHI 4.18 | 68060/50, AHI 6.6 |
| --- | --- | --- | --- |
| Low-level program through `ari.audio` | 57–62 ms | 58–60 ms | 58–60 ms |
| Device unit through `ari.audio` | 54–60 ms | 56–67 ms | 76–87 ms |
| Low-level program, Toccata directly | 68–71 ms | 51–71 ms | 68–71 ms |
| Device unit, Toccata directly | 51–162 ms | 51–162 ms | 51–162 ms |

All at 44.1 kHz on the Toccata. A low-level program meets the target, and
is heard sooner through ARI than on the card directly. A device unit adds
AHI's own 20 ms passes (units never set a player rate, so they mix 50
times a second). Under AHI 6.6 that path just misses 80 ms. The target
names AHI programs, and the low-level figure is the one recorded in
`docs/phase0/verdict.md`.

### Native streams

`scripts/lattest` on `toccata-030`, for `docs/phase0/targets.md`'s 40 ms
native target:

| Output | Latency |
| --- | --- |
| Toccata at 44,100 Hz | 37–40 ms |
| Paula, 8-bit | 30–38 ms |
| Toccata at 22,050 Hz (reported only) | 49–58 ms |

Getting the Toccata there changed the adapter's buffering (from Phase
3's 67–69 ms at 44.1 kHz):

- **Driver buffers of 5 ms**, not 10 (the adapter asks for a player rate
  of 200 Hz).
- **The ring holds two driver buffers and a quantum**, not one buffer and
  two quanta. The server tops the ring up in quanta after each hook call,
  so two buffers leave a whole driver period of slack.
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

- **The application corpus** (proposal, "Testing"): AmigaAMP,
  DeliTracker and HippoPlayer with AHI output, an AHI game, an SDL port,
  two at once, and a native client, each differential against stock AHI.
- **Recording.** `ari.audio` reports no recording; ARI has no capture yet.
- **Volume controls.** `HardwareControl` does nothing. Gain and mute
  belong to the stream, through ARI's controls.
- **Real hardware.** All figures are from Copperline.
