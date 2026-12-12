# Optimisation leads

Latency and CPU work is deferred until ARI is complete and in a known
good state; then it is profiled and optimised from a fixed baseline.
Until then, every lead found along the way goes here, with its figures
and where it was found, so none is forgotten. Add to this list whenever
a measurement shows a regression, a cost that looks high, or an idea
worth trying; remove an entry only when it is done or disproved, saying
which in the commit.

Figures are from Copperline unless marked otherwise. The Phase 7
baseline (`phase7.md`, reproduced by `scripts/perf`) is the fixed point
every change is measured against; its figures are marked "Phase 7".

The minimum CPU is the 68020 (`phase0/verdict.md`, "Changed since"): a stock
A1200 (68EC020 at 14 MHz, chip RAM only) is the floor machine and the
reference machine for tuning is still the 68030/50. The floor has a
target of its own (`phase0/verdict.md`, "Added since"): two 16-bit
stereo streams at 22,050 Hz to Paula in at most half the CPU.

Where C cannot be made fast enough, a critical routine may be replaced
with 68k assembler if the difference justifies it; 68020 instructions may
be used (not 64-bit multiply or divide, which the 68060 lacks). `core/` stays
portable C: an assembler version goes in beside it, chosen through the
existing ops tables (the mix loops are already `ari_mix_ops`), and must
give bit-identical results to the C version (the golden vectors in
`tests/`, run on m68k by `scripts/amiga-test`). The gain is measured
with `mixbench` or `enginebench`, before and after.

## Latency

| Lead | Figures | Found in |
| --- | --- | --- |
| `ari.audio` path 5 ms slower since the Toccata buffers went to 120 frames | Low-level program 64–67 ms, was 58–60 (68060, AHI 4.18 and 6.6). Not the hook waking the server less often, not the server's priority; total output buffering unchanged, native streams faster | `phase4.md`, "Latency" |
| AHI 6.6 device unit through `ari.audio` over the 80 ms target at the top end | 81–91 ms (76–87 before the buffer change); AHI 4.18 52–71 ms. A unit mixes 20 ms passes (no player rate), and 6.6 adds more of its own | `phase4.md`, "Latency" |
| Toccata at 22,050 Hz misses the 40 ms native target | 50–58 ms. `toccata.audio`'s swap buffers and the board's FIFO are fixed in bytes; ARI's own part may still shrink | `phase4.md`, "Native streams" |
| `ari.audio` stream buffering | Ring is watermark 20 ms + 2 passes + 20 ms; the kick lets the puller mix a pass ahead. Both sized for safety, not measured for the minimum | `ahi/ari_audio.c`, `phase4.md` |

## CPU

| Lead | Figures | Found in |
| --- | --- | --- |
| Resampling loop in 68k assembly | AHI's hand-written mixer costs about 40% of ARI's C loop per voice; the first lever named in Phase 0. Phase 7: the mix loop is 16% of the floor machine (nearest-frame loop, two streams) and 13% of the 68030/50 at 44.1 kHz (direct loop, one stream): smaller than the output stage in both profiles | `phase0/verdict.md`, "Risks"; `phase7.md`, "Profile" |
| **The output stage costs as much as or more than the mix loop** | Phase 7 profiles: `ari_out_s8` 18.1% of the floor machine against the mix loop's 16.4%; `ari_out_s16` 22.1% of the 68030/50 at 44.1 kHz against 12.8%, two thirds of it bus cycles. volamos: `ari_out_s16` 46 cycles a sample on the 68020 (GCC's clip is two compare-and-branch pairs round an `asr.l`, one word store). An assembler stage (clip at the manual's cost, longword stores, Paula's split once per frame) is the first lever now; it must stay bit-identical to the C | `phase7.md`, "Profile" |
| **`AriPlay`'s WAV reader costs as much as the server's mix of its stream** | Phase 7 floor profile: `ari_audio_read` (little-endian words to the ring, one at a time in C) 13.6% and 14.6% of the floor machine for the two players, against 16.4% for the server's mix loop of both; 16.7% of the 68030/50 for one 44.1 kHz stream. A word-swap loop in assembler, or reading straight into the ring; a native-frame client pays only the `CopyMem` | `phase7.md`, "Profile" |
| **Paula at 22,050 Hz runs at 22,030 Hz, so a 22,050 Hz stream is resampled** | The period rounding makes the output 22,030 Hz (`AriCtl LIST`), the engine sees a rate mismatch and uses the nearest-frame loop (`ari_mix_s16_stereo_nearest`) instead of the direct one, on the floor machine too. Treating rates within about 0.1% as equal (a pitch error no one hears) would use the direct loop | `phase7.md`, B4 |
| **The engine's own per-pass code is a tenth of the pass** | `ari_engine_mix`'s own code (the walk over outputs, streams, gains, overload and notifications) 9.7% of the floor machine and 11.4% of the 68030/50; the accumulator `memset` 2.7% and 1.8%; volamos: 10,277 of 109,662 cycles for one direct stream's pass on the 68020. Fewer, longer passes (20 ms halves it against 10 ms) and a leaner walk | `phase7.md`, "Profile" |
| **The floor target is missed by about a factor of two** | Phase 7, `bench-020` (68EC020/14, chip RAM): one 22,050 Hz stream to Paula 8-bit takes 48.8% of the server's run (53% over the stream) and 98.4% of the machine; two streams saturate it, the second is dropped. Copperline's 68020 is within 1% of a real A1200 on its probe rows; band −9%/+7%. Everything above is on the path to it; the mix loop alone is not enough | `phase7.md`, B4 and G |
| `CopyMem` for the ring writes and reads | 6.1% of the floor machine, 5.7% of the 68030/50 (exec's `CopyMem`, called for every ring write and read span). A `CopyMemQuick`-shaped or inline copy for aligned spans | `phase7.md`, "Profile" |
| An AHI program through `ari.audio` costs about twice playing it directly | 68060/50 at 44.1 kHz: Play16 32% / 17%, HippoPlayer 35% / 19%, AmigaAMP 75% / 58%. 68030/50 at 22,050 Hz: 35% / 14%, HiFi 50% | `phase4.md`, corpus and CPU |
| An AHI program through ARI's own `ahi.device` costs more than through `ari.audio`, not less | 68060/50 at 44.1 kHz: Play16 39% (`ari.audio` 32%, directly 18%), HippoPlayer 46% (35%), DeliTracker 46% (33%), AmigaAMP 78% (75%). The server's mix of the one stream is 31% of its time at 44.1 kHz; the channel mixer's pass comes on top and is dearer than AHI's. AmigaAMP and HippoPlayer together exceed the machine and AmigaAMP's decoder (priority 10) starves everything at 0 for minutes | `phase6.md`, "Application corpus" |
| 44.1 kHz on a 68030 | One stream to the Toccata 57–60%; 5 ms driver buffers raised it from 57.0% to 59.9%. Phase 7 (120-frame buffers): machine 58.7%, of which the server's mix 28.4% of its run (31.3% over the stream); on the 68060/50 machine 27.6%, mix 6.4% (7.2%) | `phase3.md`, `phase4.md`, `phase7.md` B |
| The Toccata's own cost while held | `toccata.library` feeding the FIFO: about 10% at 22,050 Hz, 20% at 44.1 kHz. ARI frees the card when idle; the hold time could be tuned | `phase3.md` |
| Thin 68030/50 margin | Four streams 61%, 28 kHz 14-bit 48%, dither 44% | `phase0/verdict.md`, "Risks" |
| `adjust_pri` walks exec's ready list under `Disable()` on every wake with streams open | Usually stops at the first entry; not measured | `server/main.c` |
| Paula and null with three 22,050 Hz streams on a 68030/50 | Server 47.6% of the CPU (`mixsrv.txt` in `scripts/mixertest`); Phase 7: mix 45.6% of the server's run (49.9% over the streams), machine 67.4%. With it, AriMixer at priority 0 takes about 2 s to build its window again (hide and show, a stream added) | `scripts/mixertest`, `phase7.md` B |
| `task_exists` walks exec's ready and wait lists under `Disable()` | Once a second per client, and before every notification delivered; the lists are short (a few dozen tasks), not measured. Caching each client's liveness for a pass, or one walk per scan, would cut it | `server/clients.c` |
| AriMixer rebuilds the whole window for a stream added or removed | Every gadget is made and laid out again; adding or removing one row in place would avoid it | `tools/arimixer.c` |

## Memory

| Lead | Figures | Found in |
| --- | --- | --- |
| (Decided: the target is now 128 KB, `phase0/verdict.md`) Server and `ari.library` over the old 64 KB target | 95 KB of code and static data at `-O3`: server 78.9 KB code, 10.5 KB data and bss (main.c's buffers 10 KB), library 5.6 KB. Largest parts: `out_ahi.c` 13.5 KB, `main.c` 11.1 KB, engine 11.0 KB, `out_paula.c` 9.6 KB, prefs 8.7 KB, libnix about 6 KB. Built `-Os` except `engine.c`, `mix.c` and `ring.c` (kept `-O3`): server 60.0 KB, library 2.8 KB, 62.8 KB together; the CPU cost of that was not measured. Simon's choice: record it and decide at tuning, not trade speed for size now | `phase5.md`, "Memory" |
| Overload starves the clients | Twelve AriPlays on Paula, 68030/50: the server degrades to level 4–5 and raises its priority to 19 when behind, and the clients at priority 0 then cannot fill their rings, so streams underrun though the mix keeps up. The policy times only the mix, not what the clients need. Phase 7: mix 54.6% of the server's run, degraded 5, priority 14, 5 streams playing, 4 underrun, 3 dropped | `scripts/failtest`, `phase7.md` B |

## Test tooling

| Lead | Figures | Found in |
| --- | --- | --- |
| Corpus analysis in pure Python | The coarse alignment search (8001 × 959 multiplies per program) is the slowest part; `scripts/ahiaudiotest` has a near copy | `scripts/corpustest` |

## Channel mixer

- **Interpolation costs 2.4 times nearest-frame playback** in
  `ari_chmix_mix()`: 12.4% against 5.1% of a 68030/50 per voice
  (`bench/chmixbench`, `docs/phase6.md`). Ideas: a direct loop for the
  common 2:1 and 1:2 ratios; interpolating on 8-bit samples with a
  16x16 multiply instead of the shared 16-bit loop; the normal (non-HiFi)
  mode IDs defaulting to nearest, as AHI's normal modes do.
- **Per-chunk overheads in `mix_channel()`.** `ari_ch_gains()` runs for
  every chunk although volume and pan change only on a set call (cache
  the gains in the channel), and each chunk does two 32-bit divisions
  (`outs`, and `nl` for interpolation) that can be skipped when the
  chunk is far from the segment end. Short loops re-enter the loop many
  times per block.
- **ahi.device's first sound after a stream opens waits 5 ms**
  (`OPEN_GRACE_US`) so that a program's burst of writes all arrive
  before the first block is mixed. A smarter rule (mix the first block
  as late as the stream's watermark allows) would cost nothing.
- **Units play at 22,050 Hz, nearest frame**, whatever the program
  writes at: a 44.1 kHz stream is decimated without a filter. The unit
  settings should offer the rate and the HiFi (interpolating) mode.
- **ahi.device: a stream per opener overloads the server early.** Four
  device writers and two low-level programs (six streams) on a 68030/50
  made the server drop streams, where stock AHI (one stream per unit)
  played all six (`docs/phase6.md`, case 9f). Ideas: a unit mixes its
  openers into one stream above a count; cheaper mixing for the
  normal mode; the server's overload policy dropping the quietest stream
  rather than the newest.


- **The 8-bit output with dither is still C** (`ari_out_s8` with a dither
  state): the assembler stage covers the non-dither path only, so
  `DITHER YES` on Paula gets none of the output-stage gain
  (`phase7.md`, "Tuning log" 1). The xorshift step and the two noise values
  a frame are the cost to take out.
- **`bench/mixbench`, `bench/chmixbench` and `proto/ahicost` still run the
  C table** (`ari_mix_ops_c`), while the server, engine and `ahi.device`
  run `ARI_MIX_OPS_BEST`: the tuning gains show in `enginebench`, not in
  those until they take the table as an argument. Do it with the first
  mix-loop routine.
- **The mix loops not yet in assembler:** everything but the 16-bit
  stereo direct and linear loops (`phase7.md`, "Tuning log" 2 and 3):
  `ari_mix_s16_mono*`, `ari_mix_s8_*` (direct, linear and nearest) and
  `ari_mix_s16_stereo_nearest`. Each is bit-identical work, with the
  comparison test already in place (`tests/test_mix_m68020.c`).
- **Paula's rate and the interpolating loop:** a stream "at 22,050 Hz" on a
  Paula output that is really 22,030 Hz is resampled, at three times the
  cost of the direct loop (`phase7.md`, "What the floor scenario is really
  running"). Rate snapping within a small tolerance is Simon's decision.
- **(Done, phase7.md 8)** **Store, not add, for the first stream:** the accumulator is cleared (5,900
  cycles a pass of 441 frames, `memset`) and then each stream adds to it. A
  first-stream "store" variant of each mix loop removes the clear and one
  load a sample; the `movem` clear alone saved under 1% (`phase7.md`, 5).
- **Meter scans are 16,000 cycles a pass** even in assembler (stride 4). A
  stride of 8, or scanning one pass in two, would halve it but changes the
  meter values (visible in `AriCtl LIST` and AriMixer): Simon's call.
- **Cut-down routines for slow machines (Simon's idea):** reduced-quality
  loops chosen by a setting or by the overload ladder, as `RATESNAP` and the
  nearest-frame loop already are: 8-bit-precision interpolation, skipping the
  gain multiply for unity-gain streams. They change samples, so Simon decides;
  not needed for the floor target (`phase7.md`, "Result").
- **ARI's `ahi.device` costs about twice stock AHI per program** (`phase7.md`,
  "The application corpus after tuning": Play16 18% direct, 35% through ARI;
  AmigaAMP 58% / 75%), and the corpus's three real programs at once do not
  fit on the 68060/50. The channel mixers use the C loops for 8-bit, mono and
  linear sources (only 16-bit stereo direct and linear are in assembler). The
  mono and 8-bit loops in assembler, and a store variant for them, are the
  first thing to try; bit-identical and compared against the C like the others.
  **Decision (Dec 2026): after 1.0.** 1.0 is the release to get ARI out for
  feedback; this and the other CPU leads continue afterwards.
- **Admission control from a measured budget (post-1.0; Simon's idea, Dec
  2026).** Refuse, or at least warn about, a stream the machine cannot carry,
  instead of letting it open and then be dropped silently by the overload
  ladder (which already protects the output and drops the newest first). Not
  keyed to the CPU model (`AttnFlags` gives the family, not the clock, and
  half the cost is the clients'): keyed to what this machine is observed to
  do.
  - *Calibrate:* a micro-benchmark that mixes real quanta through each loop
    (the `enginebench` passes: direct, interpolating, nearest, each source
    format, the output stage) into memory of the kind the output uses (chip
    for Paula, so the chip waits are in it), timed with `timer.device`'s
    EClock. Run at install (`Install-ARI` calls a small `AriBench`) or on the
    first start, result kept in `ENVARC:ARI/` with the CPU family it was taken
    on, and redone when that changes or on request (`AriCtl CALIBRATE`).
  - *Use:* the projected load of a stream is its calibrated microseconds a
    frame times the output's frames a second, summed over the streams on the
    output; at open, if it would pass a threshold (a `MAXLOAD` setting, say
    80%, off by default), warn through the module report and a reason on the
    stream (`ARIA_Reason`), or refuse with a distinct error for native clients.
    AHI programs cannot take a refusal, so for them it is a warning only.
  - *Also observed:* the server already times every pass (`overload.c`); the
    running figure can feed the same budget and show headroom in
    `AriCtl LIST` and AriMixer.
  - *Cautions:* calibrate when the machine is quiet (other tasks and the
    display's chip-RAM DMA both change it; measure under the current screen
    mode, or say so); timer resolution and caches make short runs noisy, so
    take the best of several; the clients' own CPU is not in the figure.
  - *Related:* `proposal.md` already lists a "performance guide with
    first-run calibration" for a later release; this is the same piece.
- **Selectable mixer profiles (post-1.0; Simon's idea, Dec 2026):** a `MIXER`
  setting per output naming a profile, as `ahi.device` already has plain and
  HiFi modes: `FULL` (default; today's loops, bit-identical to the C),
  `LITE` for slow machines (rate snap on, nearest-frame instead of
  interpolation, cheaper meters, perhaps 8-bit-precision interpolation, skip
  the gain multiply at unity), perhaps `HQ` later for fast ones, and `AUTO`
  picking by the calibration above. One knob instead of `RATESNAP`, the
  reduced-precision loops and the meter stride separately; `RATESNAP` stays
  as an override and `LITE` implies it. A profile is an ops table plus a few
  output flags, so the engine's table moves from `e->mix` to the output.
  `FULL` keeps the bit-identical gates; `LITE` gets its own golden vectors
  (`gen_vectors.py`) because its samples differ by design. Two or three
  named profiles, not a matrix. Depends on, and best done with, the measured
  admission control above.

