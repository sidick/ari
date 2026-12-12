# Optimisation leads

Latency and CPU work is deferred until ARI is complete and in a known
good state; then it is profiled and optimised from a fixed baseline.
Until then, every lead found along the way goes here, with its figures
and where it was found, so none is forgotten. Add to this list whenever
a measurement shows a regression, a cost that looks high, or an idea
worth trying; remove an entry only when it is done or disproved, saying
which in the commit.

Figures are from Copperline unless marked otherwise.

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
| Resampling loop in 68k assembly | AHI's hand-written mixer costs about 40% of ARI's C loop per voice; the first lever named in Phase 0 | `phase0/verdict.md`, "Risks" |
| An AHI program through `ari.audio` costs about twice playing it directly | 68060/50 at 44.1 kHz: Play16 32% / 17%, HippoPlayer 35% / 19%, AmigaAMP 75% / 58%. 68030/50 at 22,050 Hz: 35% / 14%, HiFi 50% | `phase4.md`, corpus and CPU |
| An AHI program through ARI's own `ahi.device` costs more than through `ari.audio`, not less | 68060/50 at 44.1 kHz: Play16 39% (`ari.audio` 32%, directly 18%), HippoPlayer 46% (35%), DeliTracker 46% (33%), AmigaAMP 78% (75%). The server's mix of the one stream is 31% of its time at 44.1 kHz; the channel mixer's pass comes on top and is dearer than AHI's. AmigaAMP and HippoPlayer together exceed the machine and AmigaAMP's decoder (priority 10) starves everything at 0 for minutes | `phase6.md`, "Application corpus" |
| 44.1 kHz on a 68030 | One stream to the Toccata 57–60%; 5 ms driver buffers raised it from 57.0% to 59.9%. Not measured since the buffers went to 120 frames (hook called about 368 times a second) | `phase3.md`, `phase4.md` |
| The Toccata's own cost while held | `toccata.library` feeding the FIFO: about 10% at 22,050 Hz, 20% at 44.1 kHz. ARI frees the card when idle; the hold time could be tuned | `phase3.md` |
| Thin 68030/50 margin | Four streams 61%, 28 kHz 14-bit 48%, dither 44% | `phase0/verdict.md`, "Risks" |
| `adjust_pri` walks exec's ready list under `Disable()` on every wake with streams open | Usually stops at the first entry; not measured | `server/main.c` |
| Paula and null with three 22,050 Hz streams on a 68030/50 | Server 47.6% of the CPU (`mixsrv.txt` in `scripts/mixertest`); with it, AriMixer at priority 0 takes about 2 s to build its window again (hide and show, a stream added) | `scripts/mixertest` |
| `task_exists` walks exec's ready and wait lists under `Disable()` | Once a second per client, and before every notification delivered; the lists are short (a few dozen tasks), not measured. Caching each client's liveness for a pass, or one walk per scan, would cut it | `server/clients.c` |
| AriMixer rebuilds the whole window for a stream added or removed | Every gadget is made and laid out again; adding or removing one row in place would avoid it | `tools/arimixer.c` |

## Memory

| Lead | Figures | Found in |
| --- | --- | --- |
| Server and `ari.library` over the 64 KB target | 95 KB of code and static data at `-O3`: server 78.9 KB code, 10.5 KB data and bss (main.c's buffers 10 KB), library 5.6 KB. Largest parts: `out_ahi.c` 13.5 KB, `main.c` 11.1 KB, engine 11.0 KB, `out_paula.c` 9.6 KB, prefs 8.7 KB, libnix about 6 KB. Built `-Os` except `engine.c`, `mix.c` and `ring.c` (kept `-O3`): server 60.0 KB, library 2.8 KB, 62.8 KB together; the CPU cost of that was not measured. Simon's choice: record it and decide at tuning, not trade speed for size now | `phase5.md`, "Memory" |
| Overload starves the clients | Twelve AriPlays on Paula, 68030/50: the server degrades to level 4–5 and raises its priority to 19 when behind, and the clients at priority 0 then cannot fill their rings, so streams underrun though the mix keeps up. The policy times only the mix, not what the clients need | `scripts/failtest` |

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

