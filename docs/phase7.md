# Phase 7: tuning

Status (Dec 2026): the baseline was taken (below, from commit `afd6b34`);
the tuning is done to where it stops paying, and its log and the result
against the floor target are at the end ("Tuning log", "Result"). The
baseline figures are from `scripts/perf` (they live in `build/perf/*.json`,
not in the repository) on the Release build (`-O3`) of that commit plus the
measuring additions (`scripts/perf`, `machines/bench-020.toml`,
`bench/segs.c`); the tuning figures are from the same script on the commits
that made each change.

Decisions behind it (`phase0/verdict.md`): the minimum CPU is the 68020; a
stock A1200 (68EC020 at 14.19 MHz, 2 MB chip RAM, no fast RAM) is the
floor machine; and the floor has a target, written before it was
measured: two 16-bit stereo streams at the output's own rate (22,050 Hz),
each with a gain other than unity, to Paula's 8-bit mode in 20 ms quanta,
the server's mix using at most half the CPU. The reference machine for
tuning stays the 68030/50, the secondary the 68060/50.

Every change made in this phase is gated on the golden vectors staying
bit-identical (`tests/mix_vectors.h`, `scripts/amiga-test`) and the
existing tests passing, and is measured against the figures here.

## Baseline

### How the figures are taken

`scripts/perf [STEP ...]` reproduces every table below; a later run is
compared figure for figure. Its steps: `kernels` (volamos), `bench`
(Copperline, the server's own "mixing took" line on QUIT and
`bench/idlecpu`), `sizes`, `profile:CASE` (Copperline instruction
sampling), and `corpus`, `latency`, `gaps` for the parts not yet taken.

- **The server's mix share** is what the server prints when it quits:
  the time spent in `ari_engine_mix` and the output stage (`busy_ms`)
  over its run time. In the scenarios the server runs about a second
  before the players start, so "over the streams" divides by the run
  time less one second. It is the figure the floor target names (mix
  time over audio time).
- **Machine CPU** is `bench/idlecpu 10` beside the load: a priority −128
  counter against its idle baseline, so it includes the players, the OS
  and everything else.
- **Clocks.** `scripts/machine` runs every machine at 50 MHz except
  `bench-020`, which `scripts/perf` runs at 14.19 MHz as a 68EC020
  (`ARI_CPU_MHZ`, `ARI_COPPERLINE_ARGS`; the manifest says how).
  From 20 December 2026 a machine with fast RAM is an accelerated A1200
  with the RAM on the accelerator ("The machines' memory", at the end);
  every figure before that was taken with it on a Zorro II board.
  Copperline 1.2.0, `--no-jit`, cycle-exact. volamos 0.25.0 with
  `--clock-mhz` and `--cache`.
- **Test material**: 2 s looping 16-bit stereo WAVs (two tones per
  file, different in the two files) copied to `RAM:` so that no host
  file system is in the measurement; gains 50% and 80%.

### B4. The floor target: missed, by about a factor of two

Copperline, `machines/bench-020` (68EC020 at 14.19 MHz, 2 MB chip RAM,
AGA, OS 3.2.2 with its Workbench screen open), `OUTPUT=paula MODE=8
QUANTUM=20 HOLD=1`, `AriPlay` streams from `RAM:`, 10 s measured
(`bench/idlecpu 10` beside the players; the streams run about 12.5 s):

| Scenario | Server: mixing took | Mix share over the streams | Machine CPU | Streams |
| --- | --- | ---: | ---: | --- |
| One 22,050 Hz stream, gain 50%, 20 ms quanta | 6,459 ms in 13.2 s (48.8%) | 53% | 98.4% | playing, 0 underruns; the server "behind", priority raised to 12, degraded 1 |
| Two streams (gains 50% and 80%), 20 ms quanta | 5,910 ms in 12.6 s (46.6%) | 51% | saturated | the second stream dropped by the overload policy (8 underruns), the first underruns 15 times |

(`scripts/perf bench:floor-2` repeats the two-stream line with the same
result, 48.2% and the second stream dropped; the 10 ms, 14-bit and
44.1 kHz variants are in "B. Server CPU" below.)

**Verdict: missed.** One stream alone costs about half the machine, and
with two the machine is saturated: the server's own share cannot rise
above about 50% because nothing is left, the overload policy drops the
second stream, and the first underruns. Taking the one-stream figure as
the cost per stream, two streams need about 95–105% of the machine for
the server alone, against a target of 50%: missed by about a factor of
two on the current code. The direction of Copperline's error (below)
does not change this.

What the one-stream figure is made of is in the profile ("Profile", the
floor scenario): the output stage (`ari_out_s8`) and the mix loop are
each a third of the server's time, and the clients' own WAV reading
(`AriPlay`'s `ari_audio_read`, 14% of the machine per stream) is as
large as the server's mix loop. Two things the target's wording did not
foresee:

- **The floor's streams are resampled after all.** Paula's period for
  22,050 Hz gives 22,030 Hz (`AriCtl LIST`: "paula: active, 22030 Hz"),
  so a 22,050 Hz stream is not at the output's rate and the engine mixes
  it through the nearest-frame loop (`ari_mix_s16_stereo_nearest`), not
  the direct one. A rate match within a tenth of a percent (a pitch
  error no one hears) would use the direct loop.
- **The quantum.** The Paula output's default is 10 ms blocks; the
  target names 20 ms quanta, which `QUANTUM=20` gives. The 10 ms figure
  is taken as a variant.

### G. Copperline's 68020 and chip-RAM timing: the error band

`phase0/copperline-timing.md` bounded the 68030 and 68060 figures; the
floor needs the same for the 68020 and an A1200's chip RAM. What
Copperline 1.2.0 does (its `docs/internals/cpu.md`, "68020 timing" and
"The chip-access phase", and `timing-test/README.md`, "Real A1200
column"):

- **Instruction times** are the MC68020 User's Manual section 8.2
  tables: the Cache Case entry when every fetch of the instruction hits
  the 256-byte instruction cache, the Worst Case entry otherwise, never
  the Best Case (no execution overlap is modelled). Operand and
  instruction accesses are billed as they happen on the chip bus, and
  only the unconsumed part of the table total is added, so a bus wait
  cannot be hidden by a table entry.
- **Calibration against a real A1200** (stock 68EC020 at 14.19 MHz,
  AGA, 2 MB chip, August 2026, a 32-row timing probe read off the
  machine's own screen): a cached taken `dbra` is 7 clocks when the
  opcode is longword-aligned and 6 otherwise (the manual's 6 plus a
  one-clock pipeline refill); `move`, shift, `mulu`, paired-op and
  divide-under-display rows agree once that clock is accounted for;
  the chip-read loop and the copper-versus-CPU beam row are exact; chip
  writes are posted and drain at the port's two-colour-clock cadence; a
  chip read waits for a colour-clock boundary, a free slot, one colour
  clock of data return and two more clocks, so about ten clocks from the
  boundary it starts on against the manual's three. "Every
  confidently-read row sits within 1% of real hardware." Still open
  against silicon: composite write-plus-poll rows read 3–7% low
  (Copperline fast), and the raw interrupt-phase rows a few colour
  clocks early.
- **DMA contention** is real and present: the floor was measured with
  the OS's Workbench screen open, as a user would have it, so bitplane
  DMA takes its slots from the CPU on every display line, as on the
  machine. Copperline's per-frame records for the floor profile put the
  CPU's chip-bus waits at 4.7% of the time (3.1 points the chip port's
  own turnaround, 1.0 bitplane DMA, 0.5 refresh, audio and copper), the
  CPU holding 24.8% of the bus slots and bitplane DMA 4.0%: on this
  machine the mix is bound by instruction time, not by the bus.

A hand count against the manual for the floor's own loop (the direct
16-bit stereo mix, `ari_mix_s16_stereo` in `core/src/mix.c`, ten
instructions per frame: `subq.l`, `move.w`, `addq.l`, `muls.w (d16,An)`,
`add.l Dn,(An)`, `move.w`, `muls.w (d16,An)`, `add.l Dn,(d16,An)`,
`addq.l`, taken `dbf`) gives 2+2+2+28+6+2+28+7+2+7 = 86 clocks per frame
per stream with the manual's ideal three-clock bus. volamos (the same
tables, flat bus, no DMA) bills about 102 (the loop's entry and the
accumulator clear included), and Copperline on `bench-020` about 121:
the difference is the four chip-RAM reads and two posted writes per frame
and the display's DMA, which is what the calibration above covers.

**Band and direction.** For CPU-bound code like the mix loops the
unmodelled execution overlap makes Copperline read high, by at most the
9% Phase 0 allowed the 68030 (the 68020's overlap is no larger); the
open probe rows make it read low by at most 3–7% on code that writes to
chip RAM and polls, which the output stage into the Paula ring does.
Taken together the floor figures are read as **−9% / +7%**: one stream's
48.8% (53% over the streams) is 44–52% (48–57%), two streams about
95–105% (86–112%). The floor verdict, missed by about a factor of two,
stands at the favourable end of the band. The same probe rows were
already within 1% of the silicon, so the band is loose; it is the
pre-release check on real hardware that will close it.

### A. The mixing kernels under volamos (cycles)

volamos `--clock-mhz` with `--cache` (the 256-byte instruction cache),
2 s of audio for `mixbench`, 500-pass differences for the others, so
setup cancels. "68020/14.19" is a flat bus (every access three clocks);
"68020/14.19 chip" adds `--mem-wait 7,1`: seven extra clocks per data
read and one per write, Copperline's own no-contention A1200 model
translated (a read is about ten clocks from the colour-clock boundary
against three; writes are posted). It is not calibrated against
Copperline, whose `bench-020` figure for the first row below is 52.0%,
between the two volamos columns (volamos charges every read in full; on
the machine many reads overlap the posted write before them and the
loop's own clocks).

`bench/mixbench`, share of the CPU for 20 ms quanta (worst quantum in
µs in `build/perf/kernels.json`):

| Configuration | 68020/14.19 | 68020/14.19 chip | 68030/50 | 68060/50 |
| --- | ---: | ---: | ---: | ---: |
| 2x s16 stereo 22,050 → 22,050, s16 out (direct: the floor's loop) | 46.0% | 58.3% | 13.0% | 1.7% |
| 2x s8 mono 22,050 → 22,050, s8 out (direct) | 47.9% | 58.0% | 13.5% | 2.1% |
| 1x s16 stereo 44,100 → 22,050, s16 out | 59.3% | 71.4% | 16.8% | 3.0% |
| 2x s16 stereo 44,100 → 22,050, s16 out (the Phase 0 stop condition) | 102.6% | 124.0% | 29.1% | 5.1% |
| 2x s16 stereo 44,100 → 22,050, s8 truncate | 104.5% | 125.9% | 29.6% | 5.3% |
| 2x s16 stereo 44,100 → 22,050, s8 TPDF dither | 115.7% | 137.1% | 32.8% | 6.0% |
| 2x s16 stereo 44,100 → 28,867, Paula 14-bit | 140.1% | 168.4% | 39.7% | 7.0% |
| 4x s16 stereo 44,100 → 22,050, s16 out | 189.2% | 229.1% | 53.7% | 9.3% |

The 68030 and 68060 columns are the Phase 0 figures again within a
tenth of a point (`phase0/mixer-bench.md`: 32.5% and 6.2% for the stop
condition at `-O2` then, 29.1% and 5.1% at `-O3` now).

`bench/enginebench`: the whole engine for one 16-bit stereo stream and
one output stage, cycles per 441-frame (20 ms) pass and the share of the
CPU that is:

| Stage, source rate | 68020/14.19 | 68020/14.19 chip | 68030/50 | 68060/50 |
| --- | ---: | ---: | ---: | ---: |
| s16, 22,050 (direct) | 109,662 (38.6%) | 135,607 (47.8%) | 109,651 (11.0%) | 16,775 (1.7%) |
| s8 (Paula 8-bit), 22,050 | 115,478 (40.7%) | 141,483 (49.9%) | 115,467 (11.5%) | 19,041 (1.9%) |
| s8 with dither, 22,050 | 147,246 (51.9%) | 173,260 (61.0%) | 147,235 (14.7%) | 26,084 (2.6%) |
| Paula 14-bit, 22,050 | 123,035 (43.4%) | 149,968 (52.8%) | 123,024 (12.3%) | 19,483 (1.9%) |
| Paula 14-bit calibrated, 22,050 | 133,235 (46.9%) | 166,366 (58.6%) | 133,224 (13.3%) | 21,682 (2.2%) |
| s16, 44,100 (linear) | 198,673 (70.0%) | 239,068 (84.2%) | 198,662 (19.9%) | 35,443 (3.5%) |

(The 68020 and 68030 cycle counts are the same because both run the
same MC68020UM tables with no data-cache model on a flat bus; only the
clock differs.) The engine costs far more than its mix loop: on the flat
68020 the direct s16 pass is 109,662 cycles, of which volamos's
`--profile` gives 21,049 to the mix loop, 20,334 to `ari_out_s16` (the
clip-and-store of 882 samples: 46 cycles each), 10,277 to
`ari_engine_mix`'s own code, 2,430 to clearing the accumulator, and the
rest to the ring reads. The output stage is as dear as the mix.

`bench/chmixbench`: the channel mixer of ARI's `ahi.device`
(`core/src/chmix.c`), 16-bit stereo voices looping a one-second sound at
44.1 kHz into a 22,050 Hz output, cycles per 20 ms pass and share, per
voice (from the 4 and 8 voice runs):

| Quality | 68020/14.19 | 68020/14.19 chip | 68030/50 | 68060/50 |
| --- | ---: | ---: | ---: | ---: |
| Interpolating (`hifi`) | 124,134 (43.7%) | 150,646 (53.1%) | 124,110 (12.4%) | 21,069 (2.1%) |
| Nearest frame | 51,150 (18.0%) | 64,841 (22.8%) | 51,129 (5.1%) | 4,733 (0.5%) |

The 68030 figures are Phase 6's (12.4% and 5.1%).

### E. Sizes

`m68k-amigaos-size` on the Release build (`-O3`), bytes:

| Part | text | data | bss | total |
| --- | ---: | ---: | ---: | ---: |
| `C:ARI` | 82,052 | 320 | 10,900 | 93,272 |
| `ari.library` | 5,592 | 0 | 8 | 5,600 |
| `ahi.device` | 54,044 | 0 | 92 | 54,136 |
| `ari.audio` | 7,200 | 0 | 12 | 7,212 |

The server has grown 3.1 KB of code since Phase 5 (78,916 then); server
and library together are 98.9 KB; the 64 KB target was raised to 128 KB
after tuning (`phase0/verdict.md`, "Changed since").

### B. Server CPU (Copperline)

`scripts/perf bench`, `HOLD=1`, the players looping 2 s WAVs from `RAM:`,
`bench/idlecpu 10` beside them where it could run (on the saturated floor
machine `idlecpu`'s idler at priority −128 never runs, so there is no
machine figure: the machine is simply full):

| Scenario | Machine | Server: mixing took | Over the streams | Machine CPU | Output underruns | Streams |
| --- | --- | --- | ---: | ---: | ---: | --- |
| B4: two 22,050 Hz streams, Paula 8-bit, 20 ms quanta (the floor target) | bench-020 | 7,276 ms in 15.0 s (48.2%) | 52.0% | full | 0 | second dropped (12 underruns), first 14 underruns; degraded 2, priority 12 |
| One 22,050 Hz stream, Paula 8-bit, 20 ms quanta | bench-020 | 6,459 ms in 13.2 s (48.8%) | 52.9% | 98.4% | 0 | playing, 0 underruns; degraded 1, priority 12 |
| Two streams, Paula 8-bit, the default 10 ms quanta | bench-020 | 7,222 ms in 14.9 s (48.3%) | 52.0% | full | 1 | second dropped (33), first 44 underruns; priority up to 15 |
| Two streams, Paula 14-bit, 20 ms quanta | bench-020 | 7,426 ms in 15.0 s (49.2%) | 53.0% | full | 0 | second dropped (18), first 29 underruns; degraded 2 |
| Two 44.1 kHz streams resampled, Paula 8-bit, 20 ms quanta | bench-020 | 6,429 ms in 15.2 s (42.0%) | 45.3% | full | 0 | second underruns (30), first 35; degraded 2 |
| B1: three streams (22,050 Hz s16, 11,025 Hz 8-bit mono, 22,050 Hz s16) to Paula 14-bit and null | bench-030 | 5,639 ms in 12.3 s (45.6%) | 49.9% | 67.4% | 0 | all playing, 0 underruns; priority 12 once |
| B2: one 44.1 kHz stream to the Toccata | toccata-030 | 3,228 ms in 11.3 s (28.4%) | 31.3% | 58.7% | 0 | playing, 0 underruns |
| B2: one 44.1 kHz stream to the Toccata | toccata-060 | 751 ms in 11.5 s (6.4%) | 7.2% | 27.6% | 0 | playing, 0 underruns |
| B3: twelve 22,050 Hz streams to Paula (the `failtest` overload) | bench-030 | 15,387 ms in 28.1 s (54.6%) | 56.8% | full | 0 | 5 playing, 4 underrun, 3 dropped (39–61 underruns each); degraded 5, priority 14 |

Against the record: three streams on the 68030/50 were 47.6% of the
server's time in Phase 5 (45.6% here); one 44.1 kHz stream to the
Toccata on the 68030/50 took 57–60% of the machine in Phase 4 (58.7%
here, of which the server's mix is 28–31% and the rest is the player,
the card's driver and the OS); on the 68060/50 the same is 27.6% of the
machine, the server's mix 6–7%. On the floor machine the server's share
is the same whatever is asked of it, about 48–53%: it is what is left
once the players and the OS have had theirs, which is why the two-stream
and 14-bit lines do not read higher than the one-stream line, and why
the resampled 44.1 kHz line reads lower (its players, converting twice
the data, leave the server less). The floor machine cannot run two
streams of any kind on this code.

### C. The corpus CPU table

Not rerun; the Phase 6 table stands (`phase6.md`, "Application
corpus"): on the 68060/50 at 44.1 kHz through ARI's `ahi.device`, Play16
39.0%, HippoPlayer 46.0%, DeliTracker 45.9%, AmigaAMP 77.7%, and
AmigaAMP, HippoPlayer and AriPlay at once 79.0% with AmigaAMP silent
(through `ari.audio` 32.3 / 34.6 / 32.8 / 74.7 / 96.3%; directly on the
Toccata 18.1 / 19.0 / 17.2 / 57.9%).

### D. Latency

Not rerun; the figures on record: native streams `lattest` (Toccata at
44.1 kHz 33–37 ms, Paula 8-bit 30–38 ms, Toccata at 22,050 Hz 50–58 ms,
`phase4.md`), an AHI program through `ari.audio` 57–62 ms on the
68030/50 and 64–67 ms on the 68060/50, through ARI's `ahi.device` 63–67 ms
low-level and 41–70 ms through a unit on the 68060/50 (`phase6.md`).

### F. The Phase 6 gaps

Not run (two real low-level programs together through ARI's device, and
real programs together through Paula); `scripts/perf gaps` is written
for them.

Caveat on the "over the streams" figures (the second number beside a
server mix share, e.g. 53% against 48.8%): `scripts/perf` takes the time the
streams played as the server's run less one second, which is right when the
players start within the guest's `Wait 1`, and overstates the idle part on the
slower machines where the players need seconds to open and read their WAV.
Those figures are approximate; the server's own "mixing took N ms (X%)" line,
over its whole run, is the one the targets use.

## Profile

Copperline's instruction sampling (`profile.start` with `samples`:
every retired instruction's PC and cost in colour clocks, plus its
chip-bus wait), 50 frames (1 s) from the moment the guest script marks
the scenario running, with the players a few seconds in. Attribution:
`bench/segs` prints the hunk addresses of the running programs and of
ARI's libraries (the OS's `Run` names every command "Background CLI",
so it matches the command's own name); functions come from the
toolchain's `nm` (statics placed through each object file's globals);
OS code from the live LVO table Copperline records at a capture's stop,
so an OS entry is the nearest exported function below the sampled
address, which inside the ROM's internals is only a locality. A
capture cannot be stopped from outside in Copperline 1.2.0 (a second
client, a breakpoint and `wait_ms` all fail to interrupt `continue`),
so one capture is one machine run, and the server's quit line of a
profiled run is not recorded. Shares are of the sum of the samples'
costs. Two cautions on the costs: a sample's cost is whole colour clocks
(one is 4 CPU clocks on the 68020/14, 14 on the 68030/50), and the sum
over a capture exceeds the frames' length by 11% on the floor and 14% on
the 68030/50, so a share is approximate to about that order and short
instructions weigh more on the 68030/50 than they should. The samples'
"bus" column is the instruction's bus-cycle time (memory accesses as
against internal execution), not arbitration: the per-frame records put
the chip-bus waits of the whole 68030/50 capture at 516 colour clocks in
3.55 million.

### The floor scenario (bench-020, two 22,050 Hz streams to Paula 8-bit)

Both players running, the server behind. By area:

| Area | Share |
| --- | ---: |
| Server: output stage (`ari_out_s8`) | 18.1% |
| Server: mix loop (`ari_mix_s16_stereo_nearest`) | 16.4% |
| Server: engine (`ari_engine_mix` itself 9.7%, the accumulator `memset` 2.7%) | 13.1% |
| Server: main loop, clients, Paula output, protocol | 6.5% |
| `AriPlay`, first (`ari_audio_read`: the WAV's little-endian words to the ring) | 13.6% |
| `AriPlay`, second (the same loop, loaded at another address) | 14.6% |
| `exec.library` (`CopyMem` 6.1%: the ring writes; the rest scheduling, signals, messages) | 10.6% |
| `timer.device`, `dos.library`, `ram-handler`, the rest of the OS | 7.1% |
| Idle | none |

The server is 54.5% of the machine; the two clients 28.2%; the OS 17%.
The machine retired 1.84 million instructions a second, 7.7 clocks each
on average.

Top functions:

| Module | Function | Share |
| --- | --- | ---: |
| ARI | `ari_out_s8` | 18.1% |
| ARI | `ari_mix_s16_stereo_nearest` | 16.4% |
| AriPlay (×2) | `ari_audio_read` | 28.2% (13.6 + 14.6) |
| ARI | `ari_engine_mix` (own code) | 9.7% |
| exec | `CopyMem` | 6.1% |
| ARI | `memset` (the accumulator) | 2.7% |
| exec | scheduler and task switch (nearest symbols `InitStruct`, `Signal`, `Wait`) | about 2.5% |
| timer.device | its interrupt and request handling | 1.6% |
| ARI | `main` (the wake loop) | 1.4% |
| ARI | `task_exists` (the per-client liveness walk) | 1.1% |
| ARI | `paula_control`, `paula_get_block`, `driver_state`, `op_now`, `server_now_us`, `poll` | 2.9% |

What dominates: three things of about equal size, the 8-bit output
stage, the nearest-frame mix loop, and the clients' own conversion of
the WAV to the ring, then the engine's per-pass code. Note what is not
there: resampling arithmetic (the nearest loop does none), the Paula
interrupt, the ring. `ari_out_s8` is a loop of two clips and two byte
stores per frame; on the 68020 it costs as much as the whole mix. The
engine's own 9.7% is the per-pass walk over the streams and outputs
(gains, overload accounting, the notifications) for two streams and 50
passes a second: about 11,000 cycles a pass, a tenth of the pass.

### One 44.1 kHz stream to the Toccata (toccata-030, 68030/50)

By area:

| Area | Share | of which bus cycles |
| --- | ---: | ---: |
| Server: output stage (`ari_out_s16`) | 22.1% | 14.8% |
| Server: mix loop (`ari_mix_s16_stereo`, direct) | 12.8% | 4.4% |
| Server: engine (`ari_engine_mix` 11.4%, `memset` 1.8%) | 13.2% | 8.1% |
| Server: AHI host hook, main loop, clients, timing | 6.2% | 2.4% |
| `AriPlay` (`ari_audio_read`) | 16.7% | 10.4% |
| Code in RAM that is not ARI's: a four-instruction loop at `$3193b0` (13.1%) and small others | 15.9% | 3.2% |
| `exec.library` (`CopyMem` 5.7%) | 8.6% | 2.4% |
| `timer.device` and the rest of the OS | 4.5% | 1.5% |
| Idle (exec's loop) | none seen |

The server is 54.3% of the capture, the player 16.7%, the OS 13%, and
16% is code in RAM that is neither (the four-instruction loop at
`$3193b0`, below `AriPlay`'s hunks, is most likely the card driver or
the host-file-system handler polling; `bench/segs` names only ARI's own
code, and this one is open). That is more than `bench/idlecpu`'s 58.7%
for the whole machine in the same scenario and more than the server's
own 28–31%: the capture is one second, three seconds after the player
started, its costs sum to 14% more than its frames, and whatever loop
that is at `$3193b0` ran in it. The order of the costs is the point of
the profile, and it is the floor's order again: the output stage
first, then the mix loop and the engine's own code, then the player's
conversion, with `ari_out_s16` costing more than the mix loop it
follows and two thirds of its time in bus cycles (it reads 32-bit
accumulators and writes 16-bit samples: four accesses a frame; the mix
loop's bus share is 4.4 of 12.8).

### What the profiles show, in order of size

1. **The output stage.** 18% of the floor machine for 8-bit, 22% of
   the 68030/50 for 16-bit: in each case as much as or more than the mix
   loop it follows. The C is a clip and a store per sample; on the 68020
   GCC's clip is two compare-and-branch pairs around an `asr.l` and the
   loop runs about 46 cycles a sample. An assembler stage that clips
   with the manual's cost, writes longwords, and (for Paula) splits the
   stereo pair once per frame is the first lever, and it must stay
   bit-identical (the golden vectors cover the stages).
2. **The clients' WAV reading.** `AriPlay`'s `ari_audio_read` costs
   14% of the floor machine per stream, as much as the server mixes it
   for. It is ARI's own tool and the floor target's "half for the
   programs" is meant for the program that makes the sound; a tool that
   converts little-endian words one at a time with a C loop is not that
   program. A word-swap loop in assembler, or reading straight into the
   ring, cuts it; a program that writes native frames pays only the
   `CopyMem`.
3. **The mix loop**, 16% (floor) and 13% (68030/50 at 44.1 kHz): the
   known lever (`optimisation.md`, assembler for the loops), smaller
   than the first two on both machines. On the floor it is the
   nearest-frame loop because of the 22,030 Hz period rounding; the
   direct loop would be cheaper still.
4. **The engine's own per-pass code**, 10–11%: `ari_engine_mix` walks
   outputs, streams, gains, overload and notifications on every pass.
   Fewer passes (20 ms quanta already halve it against 10 ms) and a
   leaner walk.
5. **`CopyMem`**, 6%, the ring writes and reads through exec; and the
   OS's scheduling at about 3%.

## Not done

- The heavy corpus case on the 68060/50 (`scripts/perf
  profile:corpus-device-all` and the `-amp`, `-hip` and `corpus-audio-*`
  cases, written but not run; on the 68060 a frame may hold more
  instructions than the sampler's 262,144-record buffer, which the
  `samples_dropped` count will show), the two Phase 6 gaps
  (`scripts/perf gaps`, written but not run), latency (`scripts/perf
  latency` runs `scripts/lattest`), and the corpus CPU table (not to be
  rerun: Phase 6's stands).
- Naming the loop at `$3193b0` in the Toccata profile (`bench/segs`
  could take the card driver's and the handlers' names once their
  seglists are found).
- The pre-release check of the floor figures on a real A1200.

## Tuning log

Each change: what, bit-identical to what, the gates it passed, and the
figures before and after (volamos cycles per 441-frame pass of
`bench/enginebench`, one 22,050 Hz stream; and the floor scenario in
Copperline with one stream at 20 ms quanta, server mix share, with only that
change between the two runs).

### 1. The output stages in 68020 assembler (`core/src/mix_m68020.c`)

`ari_out_s16` and `ari_out_s8` (without dither) as hand-written 68020
routines behind a new `ari_mix_ops_m68020` table, which is the C table with
those two entries replaced; the engine, the server and `ahi.device` take it
on the m68k (`ARI_MIX_OPS_BEST`). The 8-bit one uses clip16(acc >> 12) >> 8
== clamp(acc >> 20): the accumulator's high word shifted by four, a byte if
its low byte sign-extended is itself. The 16-bit one packs a stereo frame
into one longword store. The compiled C was about seven instructions a
sample with two compare-and-branch pairs and a bit-field extract.

Gates: `tests/test_mix_m68020.c` compares both with the C routines byte for
byte, for random and boundary accumulators (the clip boundaries and their
neighbours), lengths 0 to 1,023, destinations at every alignment, with guard
bytes (and with dither the C routine runs, with the same state), on volamos's
68020, 68030 and 68060; it was checked to fail for three deliberate faults in
the assembler. `test_engine` runs through the assembler on the m68k; blocks over 65,535
frames (which the wrappers take in pieces) are tested too. The assembler
and its test are m68k-only, so `ctest --preset host` does not run them:
`scripts/amiga-test` does, and should be run on 68020, 68030 and 68060
(`ARI_TEST_CPU`).
`itest` (the WAV from the file output byte for byte), `paulatest`,
`devtest` and `mixertest` pass.

| Figure | Before | After |
| --- | ---: | ---: |
| enginebench s8, 68020/14.19 flat (cycles a pass; share of the CPU) | 115,478 (40.7%) | 100,188 (35.3%) |
| enginebench s8, 68020 with chip-RAM waits | 141,483 (49.9%) | 126,251 (44.5%) |
| enginebench s16, flat | 109,662 (38.6%) | 97,509 (34.4%) |
| enginebench s16, with chip-RAM waits | 135,607 (47.8%) | 123,093 (43.4%) |
| Floor, one stream, Copperline: server mix share | 46.3% | 41.5% |
| Floor, one stream: the machine busy | 80.7% | 75.4% |

The 8-bit stage is about 37% faster (some 17 cycles a sample). Next on the
profile: the nearest-frame mix loop, the engine's per-pass code and the
accumulator clear.

### 2. The direct 16-bit stereo mix loop in assembler

`ari_mix_s16_stereo` (the source at the output's own rate): a 68020 loop,
unrolled four frames, with the two 16x16 multiplies a frame that the 68020's
28-cycle `muls.w` makes the floor of any bit-identical version (56 of the
~85 cycles). 42,100 -> 37,100 cycles a pass (-12%), from `volamos
--profile` of `enginebench`.

### 3. The linear-interpolation 16-bit stereo mix loop in assembler

`ari_mix_s16_stereo_linear`: per channel `a + (((b - a) >> 1) * (frac >> 1)
>> 14)` then the gain, with the 16.16 position kept as a 16-bit fraction
and a frame index advanced together by `add.w` and `addx.l` (the carry is
exact), the samples loaded into address registers (a word move to an address
register sign-extends), and one address calculation a frame. 122,500 ->
99,900 cycles a pass (-18%): about 227 cycles a frame, of which four
multiplies are 112.

Gates for 2 and 3: `test_mix_m68020` compares both with the C on random and
extreme data, positions, steps (from 1/65536 to 24 frames a frame) and gains
(including 0, -32768, 32767), lengths 0 to 2,199, and the final position, on
volamos's 68020, 68030 and 68060; `test_engine` through the assembler;
`itest`, `paulatest`, `devtest`, `ahiaudiotest v4` (the three differentials
still -200 dB) pass. `mixbench`, `chmixbench` and `enginebench` now run the
best table, and the C with a last argument `c` (`mixbench SECS ONLY c`,
`chmixbench ... HIFI c`, `enginebench PASSES RATE OUT c`).

`mixbench`, 68020/14.19 flat (share of the CPU), C -> assembler:

| Case | C | Assembler |
| --- | ---: | ---: |
| 2x s16 stereo 44,100 -> 22,050, s16 out (the Phase 0 stop condition) | 102.6% | 83.4% |
| 1x s16 stereo 44,100 -> 22,050 | 59.3% | 47.4% |
| 2x s16 stereo 22,050 -> 22,050, s16 out, direct | 46.0% | 39.1% |

### What the floor scenario is really running

Found while measuring 3: **Paula cannot make 22,050 Hz.** Its period rounds
to 22,030 Hz, so a "22,050 Hz" stream on the floor's output is not at the
output's rate and goes through the interpolating loop, not the direct one the
target had in mind ("so nothing is resampled"). The Phase 7 baseline never
saw that, because the overloaded server had already degraded to the
nearest-frame loop (which is why `floor-1` read 46.3% and the profile showed
`ari_mix_s16_stereo_nearest`). A healthy server would run
`ari_mix_s16_stereo_linear`: 122,500 cycles a pass in C, 181,000 for the whole
engine, 64% of the CPU for one stream before this work.

Floor scenario in Copperline after changes 1 to 3 (20 ms quanta, the same
script): one stream, server mix 61.0% (the server now keeps the full
interpolating loop instead of degrading: a better sound at more cost); two
streams, 54.9% with both streams playing and the output without an underrun
or missed buffer (before, the second stream was dropped). The two AriPlay
clients, whose WAV-to-ring conversion is as large as the server's mix on this
machine, still underrun: that is the test player's cost.

So the target as written (two streams in at most half the CPU) is not met,
and it cannot be on the interpolating loop: two streams there cost about 90%
of the CPU (volamos, flat bus) however well the loop is written, because
four multiplies a frame a stream are 112 cycles. Closing the gap needs the
direct loop, which brings a **decision for Simon**: let a stream whose rate
is within about 0.2% of its output's play at the output's rate (the
22,050 Hz stream on Paula's 22,030 Hz would play 0.09% slow, 1.6 cents,
below hearing, with no resampling artefact), which makes the common Paula
case direct and about a third of the cost; or keep the exact resampling
everywhere and accept that the floor target is for a Toccata-like exact
rate only. Everything else in the list (the nearest-frame loop in
assembler, the engine's per-pass code, the accumulator clear, packed byte
stores in the 8-bit stage) is bit-identical work and continues either way.

### 4. RATESNAP: the rate tolerance, as a setting (decided)

AHI's Paula driver resamples exactly by default and offers the other choice
as `AHIpaulaFakeMixFreq` (read from its driver source, not copied). Simon
chose the same for ARI: **exact by default**, a `RATESNAP YES` setting (or the
server's `RATESNAP` switch) as the opt-in, revisitable later. With it on, a
stream within 0.2% of its output's rate (`ARI_SNAP_TOL`) plays at the output's
rate through the direct loop. It applies to the streams playing now as well
as new ones, live from `ENV:ARI/Settings` like `DITHER`, per output.

Floor scenario in Copperline (bench-020, 20 ms quanta, assembler loops):

| | exact (default) | RATESNAP |
| --- | ---: | ---: |
| one stream, server mix | 61.0% | 40.4% (CPU otherwise idle 74%) |
| two streams, server mix | 54.9% | 53.6% |

One stream is now inside the floor target's half of the CPU. With two the
server's own figure barely moves because the machine is saturated by the
two AriPlay clients (their WAV-to-ring conversion costs as much as the
server's mix), so the clients, not the mixer, underrun; that is the test
player, not a server cost. Tests: `test_ratesnap` (engine: default exact,
live on and off, moves between outputs, a stream 2% away never snaps) and
`test_ratesnap_pref`; `itest`, `paulatest`, `devtest` unchanged.

### 5. The meters' scans in assembler

Measured by turning the scans off (stride 100,000): the two meter scans (the
accumulator's and a 16-bit stereo source's, every fourth frame) cost 20,600
cycles a pass, 17% of an engine pass at the output's own rate, in C. They are
now ops-table entries (`peak_acc`, `peak_s16_stereo`, ops version 4; the C
the reference) in assembler. `|x >> 12|` rises with x above zero and falls
with it below, so a loop keeps only each channel's greatest and least raw
value (two compares and not-taken branches a channel, a new extreme set out
of line) and shifts once at the end: bit-identical, and the test compares
random and extreme data at every length from 0 to 47 and then to 4,200
(`test_peaks`; a deliberate wrong-register fault fails thousands of checks,
two others fail `test_engine` and `test_mix_m68020`). Other source formats
keep the C scan.

Engine pass, 68020/14.19, chip waits: 36.74M -> 35.36M cycles over 300
passes, -4,600 a pass (3.8%): each scan is now about 8,100 cycles, which is
the model's price of the two compares and branches (73 cycles an iteration)
more than the arithmetic. Floor scenario (Copperline): one stream 61.0% ->
59.2% exact, 40.4% -> 38.6% with RATESNAP.

Tried and dropped: clearing the accumulator with a 13-register `movem`
instead of `memset` saved 900 cycles a pass of 5,900 (under 1%); not worth
the assembler. The clear can go entirely if the first stream's mix writes the
accumulator instead of adding to it, which changes the mix loops' contract
(a "store" variant of each): recorded as a lead.

### 6. The 8-bit output stage, a block at a time

`ari_out_s8` (Paula's 8-bit output and the floor's) was 35 cycles a sample
with a clamp test on each. Now four frames at a time: each value is biased by
2^27 and the eight ORed together, so one compare says whether any is outside
the 8-bit range (a biased value is below 2^28 exactly when it is in range); the
byte is then bits 27..20 of the biased value, with its top bit flipped
(`eor.b #0x80`). A block with a sample out of range is rewound and done by the
old exact per-sample code, as are the frames over after the last block, so
the output is bit-identical (the dither path is still C). 11.43M -> 9.10M
cycles over 300 passes of `enginebench` (68020/14.19, chip waits): -20% of the
stage, -7,800 cycles a pass. Four deliberate faults (the rewind distance, the
bias, the range limit, the sign flip) each fail `test_mix_m68020`.

Floor scenario (Copperline), one stream: 59.2% -> 57.7% exact, 38.6% -> 36.7%
with RATESNAP.

The boundaries a biased range check can get wrong (2^27 - 1, 2^27, -2^27,
-2^27 - 1, and the int32 extremes where the bias wraps) are in
`test_mix_m68020`'s edge table, with random jitter, mixed into blocks of
in-range samples. Cost of clipping: a block with a sample out of range pays
the fast pass and then the exact one (about 1.8x the old per-sample time for
that block), so a mix that clips on most blocks is slower than before, not
faster; the output is exact either way. Normal levels do not clip.

Not done: packing the four bytes of a block into one longword store for chip
RAM (saves the chip waits of three of four stores, about 5,000 cycles a pass,
at a cost of about as many instructions assembling it).

### 7. The clients: little-endian words in assembler, and AIFF

`AriPlay`'s `ari_audio_read` was 14% of the machine a stream (the baseline
profile): a C loop turning each little-endian WAV word into a native one.
`ari_le16_decode` (`core/src/swap.c`) does two words a longword in assembler
on m68k (C elsewhere); `test_audiofile` compares it with the byte formula at
every length to 69 and both word alignments, on host and on volamos's three
CPUs.

Simon's suggestion: measure the server with audio in the Amiga's own byte
order. The reader gained **AIFF** (`FORM AIFF`: `COMM` with the 80-bit
extended rate, `SSND` with its offset; 8- and 16-bit signed big-endian, mono
or stereo; refused: AIFC, other depths, more than two channels). On m68k its
samples are read straight into the ring with no conversion. `scripts/perf`
writes the floor's two tones as AIFFs and has `floor-1-aiff`, `floor-2-aiff`
and `-snap` scenarios.

Floor scenario (Copperline, 20 ms quanta, assembler throughout), server mix
and whole-machine CPU busy:

| | exact, server (machine) | RATESNAP, server (machine) |
| --- | ---: | ---: |
| one stream, AIFF | 58.0% (79%) | 36.8% (55%) |
| two streams, AIFF | 60.3% (92%), degraded | 57.4% (88%), not degraded |

The server's marginal cost for a second direct stream is 20.6 points, not the
16 I had estimated from `volamos` (the 68020's chip RAM contention and the
interrupts that land inside a pass are in Copperline's wall clock and not in
volamos's model), so **the floor target (two streams in half the CPU) is not
met: 57.4% with RATESNAP, 7 points over.** One stream with RATESNAP is met
(36.8%). With the clients' conversion gone and no underruns the machine is
still 88% busy with two streams: the rest (about 30%) is the clients'
`Read()` through the RAM: handler and the OS, outside ARI.

What remains, all bit-identical but small: the first-stream store variant (the
accumulator clear and a load a sample, about 6,000 cycles a pass, 2 points),
packed chip stores (about 5,000, uncertain), and, if Simon agrees, a meter
stride of 8 (about 8,000, 3 points, changes the meter values). Together
about 7 points, which is the gap: the target is borderline reachable and
not without the meter change.

### 8. The first stream stores instead of adding

The accumulator was cleared (`memset`, 5,900 cycles a pass) and then every
stream added into it (a read and a write a sample). The engine now clears
lazily: the first stream to mix a whole quantum through a loop that **stores**
(`mix_s16_stereo_store`, `mix_s16_stereo_linear_store`, ops version 5) writes
the accumulator directly, and the clear is not done. Any other first stream
(mono, 8-bit, the nearest-frame loop, a short drain tail) clears first and
adds as before, and a pass in which no stream mixes clears at the end, so the
sums are exactly the old ones. The assembler is the same macro instantiated
with `move.l` and with `add.l`.

Tests: C store = clear + add on junk-filled accumulators with nothing past n
touched (`test_mix`); assembler store = C store on random and extreme data,
steps and lengths, all three CPUs (`test_mix_m68020`); and an engine test runs
seven first-stream cases (direct, resampled, mono, 44.1 kHz, an underrun, a
second stream that adds, silence) through the table with the store loops and
without, and the outputs are identical (`test_store_equivalence`). Two
deliberate faults (a store loop that adds) fail it.

Engine pass at the output's own rate: 33.07M -> 28.33M cycles over 300 passes,
-15,800 cycles a pass (-14%). Floor scenario (Copperline, AIFF, server mix and
machine busy):

| | exact | RATESNAP |
| --- | ---: | ---: |
| one stream | 52.3% (72%) | 30.6% (48%) |
| two streams | 60.0% (92%), degraded | **51.1%** (79%) |

The two-stream target (half the CPU) is 1.1 points off with RATESNAP.

### Packed chip-RAM stores: analysed, not built

Writing the 8-bit stage's four bytes of a block as one longword. On the
A1200's 16-bit chip bus a byte store is one bus cycle and a longword two, so
packing saves about two bus cycles for four samples (about 2 cycles a
sample); assembling the longword (a rotate and a byte move a sample) costs
about 5. A net loss, so not built. (Analysis, not a measurement.)

## Result

The floor target (a stock A1200: two 16-bit stereo 22,050 Hz streams at
non-unity gain to Paula 8-bit in 20 ms quanta, the server's mix at most half
the CPU), measured in Copperline from AIFF files so that the player does no
conversion, server mix share of the time (whole machine busy in brackets):

| | Baseline | After Phase 7, exact resampling (default) | After, with RATESNAP |
| --- | ---: | ---: | ---: |
| one stream | 46-49% (overloaded, degraded) | 52.3% (72%) | **30.6%** (48%) |
| two streams | saturated, one dropped | 60.0% (92%), degraded | **51.1%** (79%) |

- With `RATESNAP YES` one stream is well inside the target and two streams
  are 1.1 points over, which is within the measurement's error band (section
  G: Copperline's chip-RAM timing is approximate): the target is **met to
  within the measurement** on the floor machine, with the setting on.
- With the default, exact resampling, the interpolating loop (four 28-cycle
  multiplies a frame a stream) sets a floor that two streams cannot get under
  half the CPU on a 14 MHz 68020: the server degrades the streams to
  nearest-frame under overload, as designed. One stream is a little over half.
  This was Simon's decision (`RATESNAP` off by default, as AHI's
  `AHIpaulaFakeMixFreq` is) and can be revisited.
- Any 68030 or better has plenty to spare: the reference machine's figures
  in the baseline were already comfortable and are lower again.

What was done: the output stages, the 16-bit stereo direct and linear loops,
the meters' scans and the first-stream store in assembler or restructured
(bit-identical, gated on the comparison tests); the 8-bit stage a block at a
time; the WAV word swap and an AIFF reader in the player; and the `RATESNAP`
setting. The engine's whole pass (441 frames, `enginebench`, 68020/14.19,
chip waits, `--cache`) is now 94,400 cycles at the output's own rate and
164,100 interpolating at 22,030 Hz; each change's own before and after is in
the log above (the early figures there were taken under other `volamos`
options, so they are not summed here).

What was not done, and why: further tuning of the floor machine. The
remaining bit-identical items (mono and 8-bit mix loops, the nearest-frame
loop in assembler, a store variant for them) help tracker and AHI sources
and overload, not this scenario, and are recorded in `optimisation.md`;
they are worth doing only when a measurement shows a need. A reduced-quality
path for slow machines (8-bit interpolation, skipping the gain multiply at
unity) would change samples and needs Simon's decision; it is not needed for
the target. Simon's direction: the floor machine is supported where that is
reasonable, but ARI is not to be shaped around it: faster machines are the
recommendation.

### 9. Paula 14-bit output in assembler

`ari_out_paula14` and `ari_out_paula14_cal` (the default `MODE 14`, plain and
through a calibration table) were the largest output stages still in C: volamos
`--profile` of `enginebench` put the plain one at 51,293 cycles a 441-frame
pass, 51% of it. Both are now assembler (`core/src/mix_m68020.c`), by the
range trick of the 8-bit stage: with a bias of 2^27 added, a sample is in range
if it is below 2^28 as unsigned, and then `u = (acc + 2^27) >> 12` is the
16-bit sample plus 32,768, so the high byte is `u >> 8` with its top bit flipped and
the low is `(u >> 2) & 0x3f`; the calibrated one indexes its tables by `u` with
the top bit flipped. Out-of-range samples (out of line) take u = 0 or 65,535,
undoing the bias to find the sign as adding it can wrap.

Bit-identical to the C routines: `test_mix_m68020` compares all four planes,
plain and calibrated (random tables), on random and boundary accumulators,
every length from 0 to 1,023 and odd plane addresses, on the 68020, 68030 and
68060 under volamos. volamos 68030/50 with `--cache`, `enginebench 200 22050`,
cycles a pass:

| | before | after |
| --- | ---: | ---: |
| Paula 14-bit, the stage | 51,293 | 35,873 |
| Paula 14-bit, the whole pass | 99,855 | 84,636 |
| calibrated, the stage | 59,690 | 35,897 |
| calibrated, the whole pass (table build apart) | 108,270 | 84,707 |

Copperline, `bench-020` (68EC020/14.19, chip RAM only), `enginebench 1000
22050 p14` (the mix alone, `ari_engine_mix`): 9,012 us a pass with the C stage,
8,093 with the assembler. In the
server, one 14-bit stream at 20 ms quanta (`floor-14-1`): 13,152 us a pass
against 12,268 (the machine 91.2% busy against 86.1%); with RATESNAP 8,469
against 7,564. `scripts/paulatest` passes. The two-stream `floor-14` scenario
reads the other way (9,566 ms against 7,492) and must not be compared: it sits
on the overload budget, and the C stage's slower passes drop a stream (level 2)
while the assembler's keep both playing (level 1), so the server mixed more.
`scripts/perf` now records the level (`optimisation.md`).

### 10. The dithered 8-bit output in assembler

`ari_out_s8` with a dither state was the last output stage in C (79,067 cycles
a 441-frame pass on volamos 68030/50 with `--cache`, `enginebench 200 22050
s8d`, 62% of the pass). Now `ari_out_s8_dither_asm`: the xorshift32 step a
frame, the left noise byte 3 minus byte 2 and the right byte 1 minus byte 0,
`(acc >> 12) + noise` and `>> 8` clamped to a byte (clip16 then `>> 8` is the
same as `>> 8` then clamp). The state goes in and out through the pointer, so
a block in pieces carries on; 65,535 frames are the most one call takes.

Bit-identical to the C routine, planes and state after: `test_mix_m68020`
runs nine states (the noise bytes at 0x00 and 0xff, 1, 0xffffffff, ...), every
length to 1,023, odd plane addresses and the boundary accumulators, and a
block past the chunk, on the 68020, 68030 and 68060. Two ways of getting the
noise were measured and the plain moves won: four `bfextu` 65,418 cycles a
pass, byte moves 61,890, both noises as two lanes of one subtraction 63,212
(its immediates cost more than the instructions it saves). Cycles a pass:

| | before | after |
| --- | ---: | ---: |
| the stage | 79,067 | 61,890 |
| the whole pass, one 22,050 Hz stream, `DITHER YES` | 127,710 | 110,600 |

On Copperline (`bench-020`), one dithered stream with RATESNAP: 10,248 us a
pass with the C stage, 9,434 with the assembler; two dithered streams, both
runs at level 2: 12,153 against 11,430.

A 22% gain, not the half the other stages gave: about 42 instructions a frame
remain (the three xorshift lines, the noise, and two clamps), so a further
step needs a cheaper noise or a different clamp rather than better scheduling.

### 11. The nearest-frame loop in assembler, with a store variant

After the output stages, `ari_mix_s16_stereo_nearest` (C) was 35.5% of the
floor machine in the floor scenario's profile (two resampled streams at
overload level 1 play the nearest frame), with the accumulator's `memset`
another 2.7%: the nearest loop had no store variant, so the clear always ran.
Now `ari_mix_s16_stereo_nearest_asm` and `..._nearest_store_asm` (ops version
6, `mix_s16_stereo_nearest_store`; the C `ari_mix_s16_stereo_nearest_store` in
`core/src/mix.c`): the linear loop's position arithmetic (a 16-bit fraction and
a whole index, `add.w` and `addx.l`), two multiplies a frame, four frames a
turn, through the linear loops' wrapper (the same pieces and step limit).

Bit-identical: `test_mix` (C store = clear + add, nothing past n touched),
`test_mix_m68020` (assembler = C at the linear loops' steps, random lengths,
blocks past one call, on the 68020, 68030 and 68060), and `test_engine`'s store
equivalence with two cases at level 1; each was checked to fail for a
deliberate fault. `itest` and `paulatest` pass.

| | before | after |
| --- | ---: | ---: |
| volamos 68030/50, cycles a voice a 441-frame pass (`chmixbench 100 4 s16s 44100 0`) | 44,793 | 38,780 |
| volamos 68020/14.19, the same | 49,652 | 41,534 |
| Copperline `floor-2` (two WAV streams, level 1, both playing): server mix | 8,991 ms (59.2%) | 8,240 ms (54.0%) |
| `floor-2-aiff`: server mix; the machine busy | 8,556 ms (60.0%); 91.5% | 7,612 ms (54.1%); 82.0% |
| floor profile: the two nearest loops and the clear, share of the machine | 38.2% | 32.6% |

The floor target without `RATESNAP` (two streams in half the CPU) is still
missed, by four points; `ahi.device`'s channel mixer runs the same loop for
`HIFI` off.

### 12. The meters' scans inside the 16-bit output stage and the direct loops

The two meter scans read every block a second time: 9.7% of the 68030/50 with
one 44.1 kHz stream to the Toccata, most of it memory access. Three new
ops-table entries (version 7; any may be NULL, and the engine then scans
separately as before) do a loop and its scan in one walk:
`out_s16_peak` (the 16-bit output stage with `peak_acc`'s scan) and
`mix_s16_stereo_peak` / `mix_s16_stereo_store_peak` (the direct 16-bit stereo
loops with `peak_s16_stereo`'s scan of the frames they mix). The values are
the scans' own: the same stride, the first frame of every four and the first
of the frames over, each channel's greatest and least kept in registers. The
C table has them as the two calls one after the other.

`ari_out_s16_asm` was rewritten for it: four frames a turn, in range if the
biased samples ORed together stay under 2^28 (one compare a turn), and a turn
with a sample out of range done again exactly, as the 8-bit stage does. It
counts turns in a longword, so it takes any length in one call.

Bit-identical output and meters: `test_mix` (C: combined = separate),
`test_engine` (`test_peak_equivalence`: output and all four meters pass by pass
with the entries and without, twelve cases, both tables), `test_mix_m68020`
(the stage and both loops against the C loop and the C scan: boundary
accumulators, every length, past the 65,532-frame piece with the loudest
samples placed to show a scan out of step) on the 68020, 68030 and 68060; each
checked to fail for a deliberate fault. `itest`, `ahitest`, `devtest`,
`volamostest` and `stackcheck` pass.

| | before | after |
| --- | ---: | ---: |
| volamos 68030/50, cycles a 441-frame pass (`enginebench 200 22050 s16`) | 75,210 | 64,869 |
| volamos 68020/14.19 | 80,612 | 69,289 |
| volamos 68060/50 | 12,641 | 10,180 |
| Copperline `toccata-030` (one 44.1 kHz stream): server mix; machine busy | 1,770 ms (15.5%); 46.4% | 1,519 ms (13.3%); 44.0% |
| Copperline `toccata-060` | 339 ms (2.9%); 23.4% | 286 ms (2.4%); 22.9% |

The one-compare-a-turn design costs a mix that clips: a turn with a sample
out of range is done twice. So after such a turn the next 16 turns (64
frames) go straight to the exact loop, the meter's compares with them, before
the fast way is tried again; the 8-bit stage, which has the same shape, now
does the same. With seven samples in eight clipping (the bench's ramp at
eight times gain, far beyond anything listenable), on the 68030/50:

| cycles a pass, mix clipping | a sample at a time | one compare a turn | with the 16 turns |
| --- | ---: | ---: | ---: |
| 16-bit (`s16`) | 89,962 (before this entry) | 108,688 | 91,868 |
| 8-bit (`s8`) | never built | 110,431 (before this entry) | 90,753 |

Without clipping the 16 turns change nothing: 64,841 cycles a pass for the
16-bit stage (the table above has 64,869, measured before a forwarding
wrapper around the stage was removed) and 67,432 for the 8-bit. A mix that
clips now and then, but more often than once in 68 frames, stays in the exact
loop and so runs at about the old stage's speed, not the new one's; not
measured.
`test_out_one_clip` puts one sample out of range at every place in blocks of
sixteen lengths, for both stages and the scan.

The Paula stages (8-bit and 14-bit) and the resampling loops still scan
separately: `mixer-3` (Paula and null, resampled streams) is unchanged at
4,580 ms. A resampled stream's scan is over source frames, which the loop
does not visit one for one, so only the output stages are left to fold.

### 13. The meters' scan inside the Paula output stages

The rest of entry 12's lead: `out_s8_peak`, `out_paula14_peak` and
`out_paula14_cal_peak` (ops table version 8; any may be NULL) do the stage and
`peak_acc`'s scan in one walk. The C table has the two calls one after the
other, and so has the m68k table for the dithered 8-bit stage: four of its
frames in a turn are more code than the 68020's and 68030's 256-byte
instruction cache holds, and unrolled that way the stage cost 7% more on the
68020 than it saved (`optimisation.md`).

The two 14-bit stages were rewritten for it, four frames a turn. The range
test is now `asl.l #4` and its overflow flag (set when the top five bits of
the accumulator are not all the same, which is the sample outside what
`acc >> 12` holds in 16 bits), with the sample in the high word after it: no
bias, no compare and no shift by a register. The calibrated stage indexes its
tables by a sign-extended word from 65536 bytes into them. Both count turns in
a longword and take any length in one call.

In all four stages (the 16-bit one too) the scan's compares in the turn now
branch backwards to code set just before the routine's entry, near enough for
the branches not taken to be short ones.

Bit-identical planes, dither state and meters: `test_mix` (C: combined =
separate), `test_engine` (`test_paula_peak_equivalence`: four stages, with the
entries and without, both tables, six passes of 99 frames), `test_mix_m68020`
(against the C stage and the C scan at every length and alignment, one and
two samples out of range at every place, 65,600 frames in one call) on the
68020, 68030 and 68060 under volamos, and the same test once under
Copperline's 68030, a second emulator's overflow flag; five deliberate faults
each caught.

Cycles a 441-frame pass (`enginebench 200 22050 STAGE`, one stream that
stores; the pass includes the mix loop):

| | 68020/14.19 | 68030/50 | 68060/50 |
| --- | ---: | ---: | ---: |
| `s8` | 72,188 → 69,366 | 67,432 → 64,782 | 12,109 → 11,621 |
| `s8d` (scan still separate) | 115,375 → 115,397 | 108,077 → 108,091 | 19,393 → 19,379 |
| `p14` | 88,981 → 84,209 | 82,119 → 76,097 | 14,949 → 12,245 |
| `p14c` | 123,212 → 121,944 | 113,810 → 111,324 | 21,927 → 20,129 |
| `s16` (entry 12's figure → the short branches) | | 64,841 → 64,180 | |

Copperline, the floor machine (68EC020/14.19, chip RAM only):

| | before | after |
| --- | ---: | ---: |
| `enginebench 1000 22050 s8`, us a pass | 6,866 | 6,550 |
| `enginebench 1000 22050 p14` | 7,805 | 7,519 |
| `enginebench 1000 22050 p14c` | 8,132 | 8,111 |
| `floor-2` (two 22,050 Hz streams, level 1 both times): server mix | 8,340 ms (54.1%) | 7,824 ms (52.3%) |
| `floor-14-1` (one stream, 14-bit): server mix; machine busy | 7,717 ms (57.0%); 86.0% | 7,354 ms (55.4%); 84.7% |
| `floor-1-dither`: server mix | 9,369 ms (65.5%) | 9,438 ms (65.5%) |
| `mixer-3` on the 68030: server mix | 4,578 ms (37.0%) | 4,538 ms (36.6%) |

The floor target (two streams in half the CPU without `RATESNAP`) is now
missed by about two points.

### 14. The mix loops for mono and 8-bit sources in 68020 assembler

The nine loops that were still C: 16-bit mono, 8-bit stereo and 8-bit mono,
each direct, interpolating and nearest-frame. They are what `ahi.device`'s
channel mixer runs for a tracker's samples, and what the engine runs for
native streams in those formats. The three kinds of loop are now one macro
each over the frame's code (`MIX_DIRECT_ASM`, `MIX_LINEAR_ASM`,
`MIX_NEAREST_ASM`), the 16-bit stereo loops built from the same ones, and the
wrappers take the frame's size in bytes. An 8-bit sample is taken as 16 bits
by a shift; a mono sample is multiplied by the two gains. The interpolation's
`>> 14` is two places left and a swap in all the interpolating loops (the low
word is the same; a little faster on the 68020).

Bit-identical to the C: `test_mix_m68020` compares each of the nine against
its C loop at the stereo loops' steps and lengths, at every length from 0 to
13, and past one call to the assembler (65,600 frames direct; pieces of 2,048
stepped, and the C fallback above a step of 24), on the 68020, 68030 and
68060; three deliberate faults each caught.

`bench/chmixbench 100 4 TYPE FREQ HIFI`, cycles a voice a frame under volamos
(four voices; the figure includes a quarter of the bench's clear and its C
output stage, about 34 cycles on the 68030):

| | 68020/14.19 | 68030/50 | 68060/50 |
| --- | ---: | ---: | ---: |
| 16-bit mono, interpolated | 227 → 195 | 220 → 185 | 38 → 26 |
| 16-bit mono, nearest | 142 → 126 | 133 → 118 | 22 → 19 |
| 16-bit mono, direct | 124 → 117 | 116 → 109 | 16 → 15 |
| 8-bit stereo, interpolated | 350 → 280 | 336 → 266 | 48 → 41 |
| 8-bit stereo, nearest | 165 → 139 | 156 → 130 | 27 → 22 |
| 8-bit stereo, direct | 146 → 128 | 138 → 121 | 20 → 17 |
| 8-bit mono, interpolated | 247 → 207 | 240 → 197 | 38 → 29 |
| 8-bit mono, nearest | 150 → 130 | 141 → 122 | 23 → 19 |
| 8-bit mono, direct | 131 → 121 | 124 → 113 | 18 → 16 |

The loops alone on the 68030/50 are now 162 (8-bit mono interpolated), 88
(nearest) and 80 (direct) cycles a frame, and what is left of them is the
multiplies: two or three `muls.w` a frame at about 28 cycles each.

`ahi.device` also converted each block to 16 bits in a C loop of its own
(`mix_into`, 16% of the busy time below); for a stereo mode it is now the
table's `out_s16`, the same samples.

The real programs (`scripts/perf corpus`, the 68060/50 with a Toccata at
44.1 kHz, machine busy; stock AHI playing the same is 19.0% for HippoPlayer):

| through ARI's `ahi.device` | before | the loops | and `out_s16` in the device |
| --- | ---: | ---: | ---: |
| Play16 | 34.8% | 34.6% | 34.3% |
| HippoPlayer | 41.9% | 40.7% | 40.3% |
| DeliTracker | 41.9% | 40.7% | 40.3% |
| AmigaAMP | 73.3% | 73.1% | 72.7% |

So the bench's gain is a point and a half of the machine for the trackers.
`scripts/perf profile:corpus-device-hip` now names the device's code
(`bench/segs` did not find a device whose task has its name), and with the
loops in assembler HippoPlayer's busy time on that machine is: the 8-bit mono
nearest-frame loop 33.7% (four voices; three quarters of it bus time, the
accumulator read and written twice a voice a frame), the device's block
conversion 16.0% (before the change above), the server's output stage 13.1%
and its mix loop 6.7%, `exec.library` 6.8%. The leads from that are in
`optimisation.md`.

### 15. The channel mixer's first voice stores

`ahi.device` cleared each block's accumulator and every voice added to it.
`ari_chmix_fill()` takes an accumulator that holds nothing wanted: the first
channel that plays stores its frames, what it leaves of the block (a
one-shot that ends, a channel with nothing to play) is cleared behind it, and
the others add; with no channel playing the block is cleared. It is what
`ari_chmix_mix()` gives onto a cleared accumulator, and the device and
`chmixbench` call it in place of the clear and the mix.

It needs store forms of the nine mono and 8-bit loops (the mix table's
version 9; the 16-bit stereo ones were there for the engine): in C, and in
assembler from the same frame macros with `move.l` for `add.l`. A table
without them, or older, has the segment cleared and added to instead.

Tests: every block `test_chmix` mixes is mixed three ways from the same state
(added to a cleared accumulator; filled over junk with the store loops; filled
with a table that has none) and the frames, what is past them, the channels'
state and the callbacks compared, with a case for blocks the first channels
do not fill; four deliberate faults each caught. The store loops are compared
with the add loops on the host and the assembler ones with the C on the
68020, 68030 and 68060.

`chmixbench`, four voices under volamos: about 3 cycles a voice a frame on
the 68020 and 68030 (2 to 3%), nothing on its 68060. The real programs
(`scripts/perf corpus`, the 68060/50 with a Toccata at 44.1 kHz, machine
busy), against the same build with the device clearing and adding:

| through ARI's `ahi.device` | clear and add | first voice stores |
| --- | ---: | ---: |
| Play16 | 34.3% | 30.2% |
| HippoPlayer | 40.4% | 36.8% |
| DeliTracker | 40.3% | 36.7% |
| AmigaAMP | 73.1% | 69.3% |

About four points of the machine (3.6 to 4.1), far more than the bench's
cycles: Copperline's 68060 charges the accumulator's traffic as bus time, and
the server's own mixing time fell with it (13.4% to 9.4% of its run with the
three programs, its code unchanged; the output no longer underran there, 21
to 0), which reads as the two tasks' data no longer pushing each other out of
the data cache. Not explained further, and a real 68060 may show less. The
three programs at once still exceed the machine (98.0% busy, 6 dropouts).

### 16. `ahi.device` converts its block straight into the stream's ring

The device's pullers converted each mixed block to 16 bits in a buffer of
their own and handed that to `AriWriteStream()`, which copied it into the
stream's ring: every frame written twice and read once more than needed.
`put_block()` asks the library for the ring's free space
(`AriGetWriteBuffer()`), runs the output stage (`out_s16`, or the mono fold)
from the accumulator into it and commits (`AriCommitWrite()`); twice where
the free space wraps. The pullers' 16-bit buffers are gone (4 KB a puller)
and what is left of a block the ring had no room for is counted in frames.
Nothing in `core/` or the library changed: the two calls are the zero-copy
pair the API already had.

The real programs (`scripts/perf corpus`, as in 15):

| through ARI's `ahi.device` | written through a buffer | straight into the ring |
| --- | ---: | ---: |
| Play16 | 30.2% | 28.9% |
| HippoPlayer | 36.8% | 35.5% |
| DeliTracker | 36.7% | 35.4% |
| AmigaAMP | 69.3% | 68.3% |

1.0 to 1.3 points of the machine. The three programs at once: 98.0% to 95.3%
busy, the server's mixing 9.4% to 8.4% of its run; they still exceed the
machine (6 dropouts). The run's Paula section (one program at a time to
Paula) had the server fall behind and underrun 4 times, as 14's build did (5)
and 15's did not: it comes and goes between runs of the same code path and is
a lead of its own (`optimisation.md`). A stopped unit's silence is cleared
in the ring itself. The suites pass as before, `stackcheck` among them; the
pullers' measured peaks in `stack.md` (about 0.5 KB of 16 and 8 KB) were not
taken again for the one frame more.

### 17. A silent channel is not run through a loop

From reading how stock AHI's mixer works (`optimisation.md`; its methods, no
code): a channel whose two gains are zero has its place moved on by what the
loop would have moved it (`n * step`), and its frames are not read; where it
is the block's first channel its part is cleared. `test_chmix` plays a
channel loud, silent and not at all, first and second in the block, in every
kind of loop and for each kind of sound, and compares where it gets to, its callbacks and the other
channel's frames; three deliberate faults caught.

The real programs: no change (28.9%, 35.5%, 35.5%, 68.3%; 16's figures to 0.1
of a point). The corpus's modules keep no channel at volume 0. Kept for the
ones that do.

### 18. The copy pass: an output's only stream, as it stands

When an output has one stream, 16-bit stereo at the output's rate and at full
gain and centre, and the output is 16-bit at full gain and not muted, the
stream's frames are the output block. `ari_engine_mix()` copies them there
and scans them once for both meters; the accumulator, the store loop and the
output stage do not run. The samples are the ones those gave (x * 4096 >> 12
clipped to 16 bits is x). Any other pass (a second stream, a gain, a pan, a
mute, a resampled stream, a drain's short last pass, a Paula output) goes
through the accumulator as before, pass by pass.

Tests: `test_copy_equivalence` runs twelve cases with the copy pass and with
it turned off (`no_copy_pass`) and compares the output, both meters, the
stream's state, position, underruns and ring, pass by pass: plain, a ring
that runs dry, a drain, a second stream, a gain that changes and comes back,
pan either way, the output's gain, the output and the stream muted for two
passes, dropped for two, and samples at both extremes, over a ring that
wraps. Ten deliberate faults each caught.

The real programs (`scripts/perf corpus`, as in 15), each still identical to
stock AHI:

| through ARI's `ahi.device` | 16 | with the copy pass |
| --- | ---: | ---: |
| Play16 | 28.9% | 28.2% |
| HippoPlayer | 35.5% | 34.8% |
| DeliTracker | 35.5% | 34.8% |
| AmigaAMP | 68.3% | 67.7% |

0.6 to 0.7 of a point. The profile of HippoPlayer says much more: the
server's store loop and output stage were 21.6% of the busy time and are gone
(the meter's scan 3.5% and `CopyMem` about 2 points more in their place), and
the busy time it captured fell by 16%. The two measures disagree by a factor
of about eight and it is not known why (`optimisation.md`); the corpus's is
the one a listener's machine would feel, so it is the one recorded. The three
programs at once do not take the copy pass (three streams) and are unchanged
(95.3% busy, 6 dropouts). `enginebench` turns the copy pass off
(`no_copy_pass`), so it goes on timing the mix loop and the output stage as
in the entries above; under volamos it could not time the copy anyway, which
volamos runs natively (`CopyMem`) at no cycles.

## The application corpus after tuning

`scripts/corpusdev` rerun on `corpus-060` (68060/50, OS 3.2.2, the real
programs through ARI's own `ahi.device` with no AHI, against stock AHI on the
Toccata) after the Phase 7 changes:

- Play16, HippoPlayer, DeliTracker with AHI-NotePlayer and AmigaAMP are each
  **identical to stock AHI** (difference -200.0 dB, level +0.00 dB), each in
  `AriCtl LIST` under its own name, 0 underruns, 0 dropouts; Play16,
  HippoPlayer and AmigaAMP are heard on Paula's channels. Latency 63 to 67 ms
  (low-level) and 50 to 61 ms (device unit).
- CPU alone, direct through stock AHI and through ARI: Play16 18.1% / 35.2%,
  HippoPlayer 19.0% / 42.3%, DeliTracker 17.2% / 42.3%, AmigaAMP 57.9% /
  75.1% (Phase 6: AmigaAMP 78%, HippoPlayer 46% through ARI).
- **AmigaAMP, HippoPlayer and an `AriPlay` stream at once: fails**, as in
  Phase 6: the three exceed the 68060/50 (74.8% machine busy, AmigaAMP goes
  nearly silent, an ARI output underruns, 7 dropouts, the `AriPlay` stream is
  gone). Not a regression. Two things stand behind it: stock AHI alone needs
  58% + 19% for the first two, and ARI's own device adds about 17 to 23
  points per program (its channel mixers and a stream each), mostly in the
  mixer loops for 8-bit and mono sources and for interpolation, which are
  still C (the 16-bit stereo ones are the ones tuned in this phase). Those
  loops are the lead if this matters (`optimisation.md`).


### Beside AHI 6 as well as 4.18

`scripts/corpusdev`, when asked (`ARI_CORPUS_AHI6`, which `scripts/perf corpus`
sets), also plays each program directly through AHI 6's
`ahi.device` (6.6 from Aminet, `scripts/ahi6`) put in 4.18's place on the
same machine, with 4.18's Toccata driver. Machine busy on the 68060/50 at
44.1 kHz, after tuning step 18:

| | AHI 4.18 | AHI 6.6 | ARI's `ahi.device` and server |
| --- | ---: | ---: | ---: |
| Play16 | 18.1% | 25.6% | 28.2% |
| HippoPlayer | 19.0% | 23.6% | 34.8% |
| DeliTracker | 17.2% | 23.1% | 34.8% |
| AmigaAMP | 58.0% | 63.1% | 67.7% |

AHI 6 takes 4.6 to 7.5 points more than 4.18 for the same programs. ARI is
2.6 points above AHI 6 for Play16 and 4.6 for AmigaAMP (a 16-bit stereo
stream each), and 11 to 12 above it for the two trackers (four 8-bit mono
voices): the channel mixer's 8-bit loops are where ARI stands out, not the
path to the server. AHI 6's output is 4.18's exactly for Play16 and AmigaAMP
(-200 dB) and differs for the trackers (-63 and -65 dB): its mixer is not
4.18's, so what was read of it (`optimisation.md`) says little about why
4.18 is cheaper still.

### Where the time goes beside stock AHI

HippoPlayer's module profiled three ways on the same machine (68060/50,
Toccata at 44.1 kHz; `scripts/perf profile:corpus-direct-hip`,
`profile:corpus-direct6-hip` and `profile:corpus-device-hip`; 25 frames
each). The stock devices' hunks come from `bench/segs`, which now finds a
library that keeps no seglist where ARI's do, and their hot places were
disassembled from the binaries to see what they do (read, nothing copied).
In points of the machine:

| | AHI 4.18 | AHI 6.6 | ARI |
| --- | ---: | ---: | ---: |
| Busy, of the capture | 19.8 | 23.6 | 35.6 |
| `toccata.library`'s interrupt, bytes to the card | 10.0 | 10.1 | 10.0 |
| The mixing loop for the four voices | 4.9 | 4.9 | 11.5 |
| The rest of the device (AHI 6: its master volume pass, 3.2) | 1.3 | 4.9 | 1.9 |
| `CopyMem` | | | 4.3 |
| ARI's server | | | 2.1 |

The Toccata's own interrupt is ten points whoever mixes. Stock AHI's loop
for an 8-bit mono voice into a stereo block is ARI's but for the
accumulator: both versions add 16 bits (`add.w`) to a 16-bit block where ARI
adds 32 (`add.l`) to its 32-bit accumulator. Timed by stopping at the top of
each loop on Copperline's own clock (400 passes each):

| | CPU clocks a voice a frame |
| --- | ---: |
| AHI 4.18 | 11.5 |
| AHI 6.6 | 14.0 |
| ARI, `ari_mix_s8_mono_nearest_asm` | 37.3 |

Of ARI's 37.3, 28 are its two `add.l d0,(a1)+`, 14 clocks each; AHI's
`add.w d7,(a4)+` are about 2 each. That is not the width of the data. A
program of single operations (`bench/memop`: 1024 a pass over fast RAM,
clocks an operation at 50 MHz, the loop's own `subq` and `bne` included):

| | Copperline 68060 | volamos 68060 | Copperline 68030 | volamos 68030 |
| --- | ---: | ---: | ---: | ---: |
| no memory operand | 2.0 | 2.0 | 11.2 | 10.0 |
| `add.l d0,(a1)+` | 15.2 | 2.0 | 23.4 | 13.0 |
| `add.w d0,(a1)+` | 2.0 | 2.0 | 17.3 | 13.0 |
| `move.l (a1),d2; add.l d0,d2; move.l d2,(a1)+` | 4.1 | 3.0 | 21.4 | 17.0 |
| `move.l d0,(a1)+` | 2.0 | 2.0 | 13.2 | 10.0 |
| `add.l (a1)+,d0` | 2.0 | 2.0 | 15.3 | 13.0 |

Copperline's 68060 takes 13 clocks more for a long added to memory than for
a word added to memory, or for the same long loaded, added and stored by
three instructions; a 68060 does the instruction in a cycle when the line is
in its cache, and volamos times it as the word. (Its 68030 has the same
shape, smaller: 6 clocks more than the word.) Why was not found in
Copperline's source; the accelerator RAM's billing and the data cache treat
the long and the word alike as far as was read.

So of the 11 to 12 points between ARI and AHI 6 on the trackers, about 7
are that one instruction's time on this emulator: 8 of them a pass, 137,000
of the 618,000 busy clocks of the capture. With it timed as the word, ARI's
loop is about 11 clocks a voice a frame, as AHI 4.18's, and HippoPlayer about
28% of the machine against AHI 6's 23.6%: what is left is `CopyMem` (the
block from the stream's ring to the output) and the server. Every ARI loop
that adds to the accumulator pays the same, so the figures in this record
taken under Copperline, on either CPU, overstate the mixing: the gates were
met with it, and the real machines should do better.

The profile's shares are now of the instruction clocks, which summed are the
machine's busy share as `bench/idlecpu` measures it (to 0.6 of a point for
all three captures). The profiler's "total" clocks, which the shares were of
before, add a chip-bus wait to nearly every instruction with a memory
operand and come to more than the capture's own length on the 68060.
Profiles earlier in this record are of those totals: the order of the
functions holds, the shares do not.

### The machines' memory: an accelerated A1200

Until 20 December 2026 the test machines were AmiBake's as they came: an
A500-class board with the OS 3.2 ROM (47.96), the manifest's CPU, and 8 MB
of fast RAM that Copperline fits as a Zorro II board. No accelerated machine
keeps its memory on that bus, so `scripts/machine` now writes a machine
with fast RAM as an A1200 on its own Kickstart 3.2.2 (47.111,
`ARI_ROM_A1200`) with the same amount as accelerator RAM and no trapdoor
RAM, and refuses one left with Zorro RAM. The A500 ROM does not look for
CPU-slot RAM, which is why the model and the ROM change too. `bench-020`,
chip RAM alone, is as it was.

The figures did not move. The corpus on the 68060/50 (machine busy):

| | Zorro II RAM | accelerator RAM |
| --- | ---: | ---: |
| Play16: AHI 4.18, AHI 6.6, ARI | 18.1, 25.6, 28.2 | 18.2, 25.6, 28.2 |
| HippoPlayer | 19.0, 23.6, 34.8 | 19.2, 23.6, 34.8 |
| DeliTracker | 17.2, 23.1, 34.8 | 17.1, 23.1, 34.7 |
| AmigaAMP | 58.0, 63.2, 67.7 | 58.0, 63.1, 67.7 |
| all three at once through ARI | 95.3%, 6 dropouts | 95.2%, 6 dropouts |

and `mixbench` on `bench-030` reads the same on both to a tenth of a point
(25.2% for the stop condition). Copperline runs fast RAM of either kind at
the CPU's speed, so the earlier figures stand, and the idea that the Zorro
II bus was what put ARI's trackers 11 points above AHI 6 was wrong.

Two things the change turned up, neither about speed:

- The RAM disk of OS 3.2.2 and 3.2.3 corrupts memory when an `ENV:` drawer
  that came from `ENVARC:` is deleted after a file in it was
  (`docs/ramdisk-env-crash.md`). `Deinstall-ARI` and `scripts/envtest` did
  exactly that; both now avoid it.
- `scripts/mixertest` and `scripts/installtest` failed on the new machines
  through their own fixed waits: Copperline's `mouse_to` runs the machine
  on by a number of frames that differs between machines, which the tests
  did not count, and AriMixer's window takes about 12 s to come back after
  a resize beside seven players, on the old machines as on the new
  (`optimisation.md`). The tests now follow the machine's clock and wait
  for what they are looking for.
