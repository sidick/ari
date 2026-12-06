# Copperline timing: error band for the mixer loops

Purpose (`targets.md`, "Copperline margin rule"): bound how far Copperline's
CPU-share figures for the mixer could be from a real 68030/50 or 68060/50, so
the stop condition can be judged at the unfavourable end.

## What the loop is

The stop-condition configuration (two 16-bit stereo streams, 44,100 →
22,050 Hz linear, 16-bit output), measured per output frame with volamos by
differencing a 1 s and a 2 s run (which cancels setup):

| | 68030/50 | 68060/50 |
| --- | ---: | ---: |
| Instructions per output frame | 95.1 | 95.1 |
| Bus reads / writes per frame (reads include instruction fetch) | 153.4 / 14.2 | same |
| Cycles per frame, zero wait states | 739 | 141 |
| Cycles per instruction | 7.8 | 1.5 |

Each frame has eight multiplies: per stream, two `muls.l` (the interpolation,
which GCC widened) and two `muls.w` (the gains). From the MC68020/68030 tables
both Copperline and volamos use, that is roughly 4 × 44 + 4 × 28 ≈ 290 of the
~740 cycles on the 68030, a cost that does not change with execution overlap
or with memory speed.

## Sources of error and their direction

| Source | Direction | Size for this loop |
| --- | --- | --- |
| No execution-stage overlap: Copperline uses the "Cache Case" column, never "Best Case" | Copperline **high** | At most the overlap available in the ~450 non-multiply cycles. Copperline's accelprobe against a real 25 MHz 68030 board: `move.w` and `mulu.w` loops within 1%, a bare taken `dbra` 1.18x over. Taken as up to 9% of the total |
| Fast RAM billed at CPU clock (no wait states, no burst modelling) | Copperline **low** | volamos `--mem-wait` on the same binary: +3.3 points at 8 clocks per line fill (fast CPU-card RAM), +5.9 at 16, +11.4 at 32.6 (the `a3640` preset as measured at 25 MHz) |
| Booted OS: interrupts and other tasks during a quantum | Real, and present in Copperline | Copperline 34.9% against volamos 32.6% with no OS: about 2 points, which a real machine also pays |
| 68060 pairing model, deliberately pessimistic | Copperline **high** | Copperline 10.2% against volamos 6.2% |

The data cache is write-through on the 68030, and the loop's working set (the
source streams) does not fit in 256 bytes, so the memory term is real on any
68030. How large it is depends on the accelerator's own RAM.

## Band

Stop-condition configuration, 68030/50:

| | CPU share |
| --- | ---: |
| Copperline as measured | 34.9% |
| Favourable end: overlap credited (−9%) | 31.8% |
| Expected: CPU-card RAM at 8–16 clocks per line fill | 38.2–40.8% |
| Unfavourable end: 32.6 clocks per line fill | **46.3%** |
| Outside the band: motherboard-speed RAM scaled to 50 MHz (65 clocks) | about 57% |

The unfavourable end is under 50%, so the stop condition **passes** under the
margin rule, with 3.7 points to spare. The last row is the case where it
fails: a 50 MHz 68030 using only slow motherboard RAM (no RAM on the card).
That configuration is not the stated reference machine, but it should appear
in the performance guide.

68060/50: under 15% at every point in the band for every configuration.

## Not done, and why

- **Copperline profiler cross-check** (planned): replaced by the independent
  volamos cycle model above, which agrees with Copperline within 2.3 points
  at zero wait states, the difference being the booted OS. The profiler would
  confirm Copperline against itself.
- **Per-instruction comparison with the MC68030UM best-case column**: the
  manual is not to hand. The 9% overlap allowance comes from Copperline's own
  real-hardware accelprobe figures instead. To be replaced by real hardware
  before release.

## Levers if margin is needed later

- 68k assembly for the linear loop: `muls.w` instead of `muls.l` for the
  interpolation saves about 4 × 16 = 64 cycles per frame (about 3 points on
  the 68030), and keeping both gains and the counter in registers removes
  stack traffic.
- Mono or 8-bit sources, the direct (non-resampling) path, and fewer streams
  are all well inside the budget (16–22%).
