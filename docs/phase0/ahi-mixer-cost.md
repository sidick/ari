# AHI 4.18 mixer cost

Purpose: measure what AHI's own mixer costs per voice, so the cost of the
`ari.audio` path can be added up. A low-level AHI client hosted through
`ari.audio` is mixed twice: first by AHI into `ari.audio`'s buffer, then
by ARI's mixer as one stream among the others.

## Method

`proto/ahicost/ahicost.c`, run on `ahi-030`: `bench-030` (68030/50, OS 3.2.2,
Copperline 1.2.0, cycle-exact) plus AmiBake's `ahi` recipe, which is AHI 4.18
with `paula.audio` and `filesave.audio` and no prefs file, so the device
defaults apply.

```sh
scripts/machine build ahi-030
scripts/machine run ahi-030 Execute ARI:amiga/proto/ahicost-scenarios
```

- **Client:** `AHI_AllocAudio()` on the given mode at 22,050 Hz (AHI picks
  22,030 Hz, the nearest Paula rate) with 1, 4 or 5 channels. Each channel
  loops the same 1 s 16-bit stereo noise sample (`AHIST_S16S`) at 44.1 kHz,
  at volume 1/N and centre pan. A sound hook counts sample loops, to show
  that every voice was playing for the whole run.
- **CPU measurement:** an idle counter. A process at priority −128 counts
  loop passes. Each run counts for 3 s with nothing extra running, then for
  10 s while playing; the load's share is 1 − loaded / idle.
- **Method check:** `ahicost mix` runs ARI's stop-condition mix (2 × s16
  stereo 44.1 kHz into 22,050 Hz s16, the `core/` C loops) in 20 ms quanta
  paced by `timer.device`, at priority 5, under the same counter.
- **Not measured:** `filesave.audio` was planned as a no-hardware baseline.
  It opens an ASL file requester when play starts and an EasyRequest when it
  stops, so it cannot run headless. The 3 s idle count with AHI not
  allocated is the baseline instead. So every figure below includes
  `paula.audio`'s own work: its interrupt, the conversion to Paula's format
  and, in the calibrated modes, the 14-bit table lookup.

## Results

| Mode | 1 voice | 4 voices | 5 voices | 8 voices | Fixed + per voice |
| --- | ---: | ---: | ---: | ---: | ---: |
| `00020001` Paula:14 bit stereo++ | 8.4% | 24.6% | — | 46.0% | 3.0% + 5.4% |
| `0002000a` Paula:Fast 8 bit stereo | 3.2% | 7.7% | — | 13.6% | 1.7% + 1.5% |
| `0002000d` Paula:HiFi 14 bit stereo++ calibrated | 26.4% | 73.2% | 88.8% | (> 100%) | 10.8% + 15.6% |

- The fixed and per-voice columns are a straight-line fit; it predicts
  every measured point to within 0.1 points. The HiFi 5-voice run was made
  after the fit, as a check: 88.8% predicted, 88.8% measured.
- HiFi with 8 voices would need about 136%. AHI's mixing then leaves no
  time for any task, and the run never ends; the scenarios use 5 voices
  instead.
- Every run's sound hook counted one loop per voice per second, so all
  voices played throughout.

**Method check.** The idle counter gives 36.4% for ARI's stop-condition mix;
`mixbench`'s E-clock timing of the same mix on the same machine model gives
34.9% (`mixer-bench.md`). The counter reads about 1.5 points high, which
covers the pacing, the task switches and the timer requests that `mixbench`
does not time. The AHI figures can be compared with `mixbench`'s to within
that margin.

**ARI's mixer against AHI's.** From `mixer-bench.md` (Copperline, 68030/50),
fitted the same way:

| Mixer | Fixed | Per voice or stream |
| --- | ---: | ---: |
| ARI, 16-bit stereo, 44.1 kHz resampled (linear interpolation) to 22,050 Hz | 8.5% | 13.2% |
| ARI, 16-bit stereo, direct at the output rate | — | about 4.8% |
| AHI, 14 bit stereo++ (16-bit mixing, no interpolation) | 3.0% | 5.4% |
| AHI, HiFi 14 bit stereo++ calibrated (32-bit mixing) | 10.8% | 15.6% |

AHI 4.18's normal mixer does not interpolate and is hand-written assembly;
it costs about the same per voice as ARI's direct loop and 40% of ARI's
resampling loop. Its HiFi mixer costs more per voice than ARI's resampler.
The comparison is only roughly like for like: AHI's figures include
`paula.audio`'s output work, while ARI's fixed part is the accumulator clear
and the 16-bit output stage alone.

## Cost of the `ari.audio` path (inferred)

A low-level AHI client on `ari.audio` costs AHI's mixer for its voices,
then one ARI stream at the output rate (direct, about 4.8%, when
`ari.audio` runs at ARI's rate), then its share of ARI's fixed cost. With no
`paula.audio` in that chain, AHI's fixed part above is an overestimate.

Worked example on 68030/50, a game playing 4 voices through `ari.audio` at
22 kHz alongside one resampled native stream:

| Part | Non-HiFi `ari.audio` mode | HiFi `ari.audio` mode |
| --- | ---: | ---: |
| AHI mixing 4 voices | about 22% | about 62% |
| ARI: the `ari.audio` stream, direct | about 5% | about 5% |
| ARI: one native stream, resampled | about 13% | about 13% |
| ARI: fixed (clear and output) | about 9% | about 9% |
| **Total** | **about 49%** | **about 89%** |

So:

- **The 50% target holds for the AHI path only with non-HiFi mixing.** If
  `ari.audio` returns `AHISF_KNOWHIFI`, AHI uses its 32-bit HiFi mixer and a
  single four-voice game exceeds the budget on a 68030/50.
- **Proposal for Phase 3:** `ari.audio` offers HiFi and non-HiFi modes
  under separate mode IDs, as `paula.audio` does, and the non-HiFi mode is
  the default for 68020/68030. HiFi stays available for 68060 and for
  programs with few voices.
- **The margin is thin.** On Copperline's optimistic memory model the
  example is already at the 50% line; with the memory-latency band from
  `copperline-timing.md` (up to 1.33× for these memory-bound loops) it
  goes over. A 68030/50 runs one such game plus one native stream, not
  more. Assembly versions of ARI's resampling loop are the obvious place to
  win back headroom: AHI's own figures show a hand-written 68k mixer at
  about 40% of the C loop's per-voice cost.
- **Latency (80 ms target).** Not measured here. Inferred: with
  `AHISF_MIXING|AHISF_TIMING`, `ari.audio` sets the block size AHI fills
  (the autodoc allows about 80 to 65,535 samples, `ahi-prefs.md`). One
  20 ms `ari.audio` block plus one ARI quantum in the stream ring, plus the
  Paula output's 35 ms (`paula-ring.md`), comes to about 65–75 ms. Measure
  this in Phase 3 with the real driver.

## Not covered here

- AHI 6, and AHI prefs settings other than the defaults (anti-click, master
  volume and clipping).
- Sample formats other than 16-bit stereo, and mixing rates other than
  22,030 Hz.
- The 68060. AHI's mixer and ARI's loops should scale similarly, but this
  was not measured.
- Real hardware: Copperline only, as for all Phase 0 figures.
