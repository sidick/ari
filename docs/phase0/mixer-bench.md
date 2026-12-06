# Mixer benchmark

Status: first pass, volamos only. The Copperline runs (the gate figures, per
`targets.md`) are still to do.

## Method

`bench/mixbench.c`, built with the pinned GCC 16.2-rc27, `-O2 -m68020-60
-msoft-float`, using the plain-C loops in `core/src/mix.c` (commit `b28e622`)
through `ari_mix_ops_c`. Each configuration mixes 20 ms quanta into fast RAM;
each stream loops over its own 1 s of noise; gains are not unity. CPU share
is the sum of `ReadEClock` time across quanta divided by the audio time. No
OS call happens inside the timed region (volamos's exit report confirms only
`ReadEClock` ran natively).

```sh
volamos --cpu 68030 --clock-mhz 50 [--cache] [--mem-wait R,W] build/amiga/bench/mixbench 2
```

volamos 0.24.0, 2 s of audio per configuration. Runs are deterministic: the
same command gives the same cycle count.

volamos models no execution overlap or chip-bus contention. `--mem-wait` adds
a data cache (256 bytes, write-through on the 68030) and a cost per line
fill. The `a3640` preset (32.6 read / 9.2 write clocks) was measured at
25 MHz; the same physical RAM at 50 MHz costs about twice as many clocks, so
the sweep runs up to 65 / 18.4.

## Results

CPU share, 50 MHz. "0 wait" is volamos's default flat bus.

| Configuration | 030, 0 wait | 030, a3640 preset | 060, 0 wait | 060, a3640 preset |
| --- | ---: | ---: | ---: | ---: |
| 2x s16 stereo 44100 -> 22050, s16 out (**stop condition**) | 32.5% | 44.0% | 6.2% | 8.2% |
| 1x s16 stereo 44100 -> 22050, s16 out | 20.3% | 28.2% | 4.0% | 5.1% |
| 4x s16 stereo 44100 -> 22050, s16 out | 57.0% | 75.5% | 10.4% | 14.1% |
| 2x s16 stereo 44100 -> 22050, s8 truncate | 32.5% | 44.1% | 6.2% | 8.1% |
| 2x s16 stereo 44100 -> 22050, s8 TPDF dither | 40.1% | 54.2% | 8.0% | 9.9% |
| 2x s16 stereo 44100 -> 28867, Paula 14-bit | 44.9% | 60.7% | 8.4% | 11.5% |
| 2x s8 mono 22050 direct, s8 out | 16.4% | 24.7% | 3.0% | 3.3% |
| 2x s16 stereo 22050 direct, s16 out | 16.4% | 25.3% | 2.7% | 3.8% |

`--cache` alone (instruction cache) changes nothing measurable: the loops fit
in 256 bytes.

Stop-condition configuration on the 68030/50 against memory latency
(`--cache --mem-wait R,W`, clocks per line fill):

| Memory model | CPU share | Worst quantum |
| --- | ---: | ---: |
| 0 wait | 32.5% | 6.5 ms |
| 8 / 3 (fast CPU-card RAM, burst) | 35.8% | 7.6 ms |
| 16 / 5 | 38.4% | 8.6 ms |
| 32.6 / 9.2 (`a3640` preset as given) | 43.9% | 10.6 ms |
| 65 / 18.4 (`a3640` RAM scaled to 50 MHz) | 55.2% | 14.6 ms |

## Reading so far

- With RAM on the CPU card (the usual 030 accelerator), the stop condition
  passes in volamos at 36–44%. It fails only with motherboard-speed RAM at
  50 MHz, which no ordinary 030/50 card uses for its own memory.
- The margin is not large, and four streams, 28 kHz Paula 14-bit output and
  dither all go over half on a 68030 with realistic memory. The overload
  policy and quality settings in the proposal will matter on this CPU.
- The C loops are not tight (`docs/phase0/copperline-timing.md` will cover
  the instruction-level view): GCC uses `muls.l` for the interpolation
  multiply and spills the right gain and the loop counter to the stack.
  A 68k assembly version is the next lever if Copperline puts the stop
  condition at risk.
- The 68060 is not a concern: under 15% for every configuration.

## Still to do

- The same runs under Copperline (68030/50 and 68060/50, cycle-exact) for
  the gate figures, then the error band from `copperline-timing.md`.
- Cross-check Copperline's profiler cycle counts against `ReadEClock`.
