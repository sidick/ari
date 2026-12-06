# Phase 0 targets

Written 6 Dec 2026, before any prototype or benchmark exists, so that Phase 0
can fail (`docs/proposal.md`, "Scheduling, buffers and targets"). Changing a
value after a measurement has been taken is recorded in `verdict.md` with the
reason; it is not edited here.

Reference machine: 68030 at 50 MHz, 8 MB fast RAM, AGA, OS 3.2.2, no FPU in
use. Secondary: 68060 at 50 MHz.

## Targets

| Item | Target |
| --- | --- |
| Server mix task priority | Above ordinary programs (0), below `input.device` (20); proposed 10 |
| Puller and driver-instance tasks | Same band as the mix task |
| Mix quantum | 10–20 ms of audio per pass, with a ceiling on time spent per pass |
| Output latency, native stream to Paula or hosted card, 68030/50 | 40 ms or less |
| Output latency, AHI program through `ari.audio`, 68030/50 | 80 ms or less |
| Memory | Server and `ari.library` code and static data 64 KB or less, rings excluded |
| `ari.audio` differential threshold | Error energy at least 60 dB below signal energy, after alignment by cross-correlation |

## Stop condition

A 68030/50 cannot mix two 16-bit stereo streams to 22 kHz stereo using under
half the CPU. If so: raise the supported minimum or redesign before going on.

The benchmark configuration for this condition is fixed now:

- two streams, 16-bit stereo at 44,100 Hz, each with a gain other than unity;
- resampled to 22,050 Hz by linear interpolation (16.16 fixed-point step);
- mixed into 32-bit accumulators and clipped to 16-bit stereo output;
- mixed in 20 ms quanta into fast RAM; CPU share is mix time divided by audio
  time, over 10 seconds of audio.

Where the output is 8-bit, the 16-to-8-bit conversion is measured both by
truncation and by TPDF dither; the stop condition uses the 16-bit output.

## Copperline margin rule

No real hardware is available in Phase 0, so all numbers come from Copperline.
Copperline's 68030 timing is not exact in either direction (no execution
overlap, which is pessimistic; fast RAM billed at CPU clock, which is
optimistic). `copperline-timing.md` derives an error band for the actual mixer
loops. A result passes only if it still passes with that band applied in the
unfavourable direction.

The key numbers are repeated on real hardware before release.
