# Paula ring prototype

Purpose: check that the proposal's Paula output design meets the latency
target without dropouts. In that design the mix task mixes ahead into a ring
in fast RAM, and at interrupt time the driver does only a short copy out of
that ring. Pass criteria from the plan: at most 40 ms latency, and no
dropouts under load.

## Method

`proto/paularing/paularing.c`. Paula's four channels are allocated through
`audio.device` at precedence −90, with an `ADCMD_LOCK` held (see
`audio-device.md`). The prototype then drives Paula directly:

- **Mix task** (priority 10): keeps `AHEAD` blocks mixed in an eight-slot
  fast-RAM ring, using the `core/` loops. Each block is one mix quantum. The
  task sleeps until the interrupt signals it.
- **AUD0 interrupt**, installed with `SetIntVector` and restored at the end:
  Paula has just started the block queued last time. The handler copies the
  next ring block into the idle chip-RAM buffer (one per channel), points
  Paula at it, and signals the mix task. If the ring is empty it plays
  silence and counts an underrun.
- **Modes:** 14-bit uses all four channels (coarse at volume 64, fine at
  volume 1). 8-bit stereo uses channels 0 and 1.
- **Channel mapping:** channels 0 and 3 feed the left output and 1 and 2 the
  right, per Copperline's Paula mixer (`src/chipset/paula.rs`); `audio.device`'s
  allocation masks (3, 5, 10, 12, one left and one right channel each)
  agree. The RKRM Devices text read for `audio-device.md` seemed to give 1
  and 2 as left, probably a misreading. To be checked on real hardware. The test tone is the
  same on both sides, so the measurements here cannot tell the two apart.
- **Content:** a 1 kHz sine, plus `LOAD` resampled 16-bit 44.1 kHz noise
  streams at gain 0, as mixing load (the loops have no zero-gain shortcut,
  so the cost is the same and the output is the sine alone). Two of them
  are roughly the stop-condition load.
- **Disturbance:** optionally, a priority-0 process that holds `Forbid()`
  for `FORBID` ms and then sleeps 100 ms, repeatedly.
- **Run time:** a `timer.device` request on the same port as the lock, so
  the run ends even if Paula's interrupts stop.
- **Latency:** measured per block, from the E-clock time its mix finished to
  the time Paula started playing it.
- **Interrupt time:** the E-clock time from entry to exit of the handler,
  including its two `ReadEClock` calls.

Run on `bench-030` (68030/50, OS 3.2.2, Copperline 1.2.0, cycle-exact), 10 s
per configuration:

```sh
scripts/machine run bench-030 Execute ARI:amiga/proto/paularing-scenarios
```

## Results

Period 161 is 22,030 Hz and period 124 is 28,604 Hz (PAL colour clock / period,
rounded). "Forbid" is a priority-0 process that holds `Forbid()` for that
long, then sleeps 100 ms, repeatedly; so 20 ms means about 20 ms in every
120 ms.

| Mode | Rate | Block | Ahead | Load | Forbid | Underruns | Latency (avg/max) | Interrupt (avg/max) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 14 | 22030 | 19.9 ms | 2 | 0 | — | 0 | 56 / 56 ms | 360 / 373 µs |
| 14 | 22030 | 9.9 ms | 2 | 0 | — | 0 | 28 / 28 ms | 209 / 222 µs |
| 14 | 22030 | 9.9 ms | 1 | 0 | — | 0 | 18 / 18 ms | 209 / 217 µs |
| 14 | 22030 | 4.9 ms | 2 | 0 | — | 0 | 13 / 13 ms | 110 / 121 µs |
| 14 | 22030 | 9.9 ms | 2 | 2 | — | 0 | 25 / 25 ms | 209 / 212 µs |
| 14 | 22030 | 9.9 ms | 1 | 2 | — | 0 | 15 / 15 ms | 209 / 215 µs |
| 14 | 22030 | 9.9 ms | 2 | 2 | 10 ms | 0 | 24 / 25 ms | 209 / 222 µs |
| 14 | 22030 | 9.9 ms | 2 | 2 | 20 ms | **31** | 24 / 25 ms | 207 / 222 µs |
| 14 | 22030 | 9.9 ms | 3 | 2 | 20 ms | 0 | 33 / 35 ms | 208 / 221 µs |
| 14 | 22030 | 9.9 ms | 2 | 2 | 40 ms | **153** | 24 / 25 ms | 203 / 212 µs |
| 14 | 22030 | 19.9 ms | 2 | 2 | 40 ms | **20** | 46 / 51 ms | 357 / 398 µs |
| 14 | 28604 | 9.9 ms | 2 | 2 | — | 0 | 24 / 24 ms | 251 / 263 µs |
| 8 | 22030 | 9.9 ms | 2 | 2 | — | 0 | 25 / 25 ms | 123 / 138 µs |
| 8 | 28604 | 9.9 ms | 2 | 2 | — | 0 | 24 / 24 ms | 144 / 156 µs |

**Audio check.** One run (14-bit, 22,030 Hz, 9.9 ms blocks, ahead 2, load 2,
4 s) was captured with Copperline's per-channel stems
(`ARI_COPPERLINE_ARGS="--audio-stems DIR --audio-stems-mode channel"`). The
coarse channels hold 3,945 continuous cycles at 1000.02 Hz, with a worst
period deviation of 15 µs (under one 44.1 kHz stem sample), so there were no
gaps or phase jumps. The same check on the 40 ms `Forbid()` run finds 52
quiet 10 ms windows and a 28.6 ms phase jump, so the checker does detect
dropouts. The checker was a scratch script and is not kept. (The stem runs were made
before the review fixes; those changed the channel mapping, cleanup, rate
rounding and the load gain (from 16/4096 to 0), not the ring or timing.)

## Reading

- **The latency target is met.** The measured figure runs from a block's mix
  to its playback. A native client also waits up to one quantum in its stream
  ring, so the end-to-end latency is about measured + one block:
  - 9.9 ms blocks, ahead 2: 25 + 10 ≈ **35 ms**, within 40.
  - Ahead 3: about 45 ms, over.
  - 4.9 ms blocks, ahead 2: about 18 ms, at the same interrupt CPU share
    (about 2.2%).
- **Latency is roughly (ahead + 1) blocks.** The +1 is the block already
  queued in Paula's location registers. Latency does not depend on mode or
  rate, and load only shifts it slightly, because the mix finishes later in
  the block.
- **Mixing load is not the threat; `Forbid()` is.** With two
  stop-condition-sized load streams (about 35% CPU), nothing underran. A
  priority-0 background task cannot delay a priority-10 mix task, so the
  plan's "50% background load" criterion is met by construction. What
  breaks the ring is a task that stops multitasking:
  - Dropouts start once a `Forbid()` outlasts the audio mixed ahead.
  - 9.9 ms × 2 survives 10 ms but not 20 ms.
  - 9.9 ms × 3 survives 20 ms.
  - 19.9 ms × 2 does not fully survive 40 ms.

  This matches the proposal's statement that ring depth is the only defence,
  and that it is a prefs setting. Tolerance and latency trade directly.
- **Proposed default for Phase 2:** 10 ms blocks with 2 ahead (about 35 ms
  end to end, tolerates `Forbid()`s of about 10 ms). Ahead is a prefs
  setting; 3 tolerates about 20 ms at about 45 ms latency.
- **The interrupt copy is the expensive part.** Copying a block from fast RAM
  into chip RAM costs about 2.1% of the CPU in 14-bit mode and 1.2% in 8-bit
  mode, at any block size. Phase 2 should keep the ring itself in chip RAM:
  the output stage writes the same bytes there, and the interrupt only loads
  Paula's pointers. That removes the copy, and the interrupt shrinks to a few
  microseconds. The interrupt never mixes, either way.
- **Rates.** The true rates (22,030 and 28,604 Hz) come from the period, as
  the proposal requires; the 1 kHz sine measured 1000.02 Hz.

## Not covered here

- Higher-priority CPU hogs (priority above 10, `Disable()`): same failure
  mode as `Forbid()`, but worse, since `Disable()` also delays the interrupt.
- Losing Paula to a steal while playing: the prototype stops on a lock reply
  but does not measure how quickly; `audio-device.md` sets the target.
- The 14-bit calibration table: not applied.
- Real hardware: Copperline only, as for all Phase 0 figures.
