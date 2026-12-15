# Phase 0 verdict

Written 6 Dec 2026 at the end of Phase 0. The targets in `targets.md` were
fixed before any measurement and are not edited; this file records what was
found against them.

## Verdict: go

The stop condition passes under the margin rule, the Paula output meets its
latency target, and none of the facts Phase 0 had to settle changes the
design. Every figure is from Copperline (and volamos for the mixer); the key
numbers are repeated on real hardware before release.

## Targets against results

| Target | Result | Status | Record |
| --- | --- | --- | --- |
| Stop condition: 2 × 16-bit stereo to 22 kHz under 50% CPU, 68030/50 | 34.9% measured; band 31.8–46.3% | **Pass**, 3.7 points to spare at the unfavourable end | `mixer-bench.md`, `copperline-timing.md` |
| Mix task priority 10, between programs and `input.device` | A priority-10 mix task ran without underruns beside about 35% priority-0 load | Kept | `paula-ring.md` |
| Mix quantum 10–20 ms | 10 ms blocks proposed as the Paula default | Kept | `paula-ring.md` |
| Native stream latency 40 ms or less | About 35 ms end to end (10 ms blocks, 2 ahead) | **Met** | `paula-ring.md` |
| `ari.audio` path latency 80 ms or less | About 65–75 ms, inferred, not measured | Kept; measure in Phase 3 | `ahi-mixer-cost.md` |
| Memory: 64 KB code and static data | Not measurable before the server exists | Kept | — |
| `ari.audio` differential threshold 60 dB | Not exercised (no `ari.audio` yet) | Kept | — |

No target is changed.

Measured since:

- **Memory** (Phase 5, `../phase5.md`, "Memory"): 95 KB at `-O3` (server
  89.4 KB, `ari.library` 5.6 KB), against 64 KB; 62.8 KB with all but the
  mixing code built `-Os`, CPU cost not measured. Decided at tuning (Dec
  2026): the target is raised to 128 KB, see "Changed since" below.

## Facts Phase 0 had to settle

| Question | Answer | Record |
| --- | --- | --- |
| `audio.device` allocation and theft model | As the proposal assumed, from recall: allocate low, hold `ADCMD_LOCK`, treat its reply as "stop now", reallocate with the same key. The lock is mandatory. A thief stays blocked, `ADIOF_NOWAIT` or not, until ARI frees, so ARI must free within one quantum. Proposed precedence −90 | `audio-device.md` |
| Copperline's timing for 68030 and 68060 | Error band for the mixer loops: −9% (overlap) to +33% (memory latency) on the 68030; volamos agrees within 2.3 points at zero wait states | `copperline-timing.md` |
| AHI prefs lists `ari.audio` modes | Yes, from the source: the special case matches hardware ID `0x03` only. Conditions: avoid ID byte `0x03`, report realtime, open without the server. Confirmed on a running system in Phase 3 with the real driver | `ahi-prefs.md` |
| AHI's own mixer cost | Per voice on 68030/50 at 22 kHz: 5.4% (14-bit), 1.5% (Fast 8-bit), 15.6% (HiFi) | `ahi-mixer-cost.md` |
| Prior art and the name | No existing multi-client audio server for AmigaOS; no Aminet archive, library or driver called ARI | `prior-art.md` |
| Licence | MPL-2.0, without Exhibit B (chosen by Simon) | `licence.md` |

## Findings that change the design (proposal edits)

- **Paula channel mapping.** Channels 0 and 3 are left, 1 and 2 right, per
  Copperline's Paula and `audio.device`'s allocation masks (3, 5, 10, 12:
  one left and one right channel each). The RKRM Devices text read for
  `audio-device.md` seemed to say the opposite, probably a misreading. To
  be checked on real hardware.
- **Paula ring in chip RAM.** The prototype's fast-RAM ring with an
  interrupt-time copy costs about 2.1% of the CPU in 14-bit mode. Phase 2
  writes the output stage straight into a chip-RAM ring, and the interrupt
  only reloads Paula's pointers.
- **Ring depth is the only defence against `Forbid()`.** Underruns start
  once a `Forbid()` outlasts the audio mixed ahead. Ahead is a prefs
  setting: 2 (about 35 ms) tolerates about 10 ms, 3 (about 45 ms) about
  20 ms.
- **`ari.audio` offers non-HiFi modes, the default on 68020/68030.** With
  HiFi mixing, AHI alone costs 15.6% per voice, and one four-voice game
  through `ari.audio` plus one native stream comes to about 89%. Non-HiFi
  brings that to about 49%.
- **`ari.audio` mode IDs** use a hardware ID free in both the upstream and
  the AROS registries (`0x48` or above, checked again at the time),
  registered in both. The driver has `lib_Version` 4 so that AHI 4 accepts
  it.
- **Soft float.** AmigaPorts GCC 16.2-rc27 defaults to soft float for
  `-m68020-60` (`-Q --help=target` reports `-msoft-float` enabled, and a
  double multiply compiles to `__muldf3`). The build keeps passing
  `-msoft-float` explicitly.

## Open items closed

- Name-only Aminet search for "ARI": done, clear (`prior-art.md`).
- `audio.device` precedence and lock behaviour: confirmed (`audio-device.md`).
- AHIsub driver autodoc: found in the AHI 6.0 developer archive and
  summarised (`ahi-prefs.md`).
- AmigaPorts GCC soft-float default: yes in rc27 (above).

Closed after the verdict: the MHI SDK's contents and licence
(`mhi-sdk.md`, BSD-3-Clause-style, compatible). Still open, deferred by
Simon: PiStorm PPC support details.

## Risks carried into Phase 1

- **The 68030/50 margin is thin.** Four streams (61%), 28 kHz 14-bit (48%)
  and dither (44%) leave little room, and the `ari.audio` example sits at
  the 50% line before the memory-latency band. 68k assembly for the linear
  resampling loop is the first lever: AHI's hand-written mixer costs about
  40% of the C loop per voice.
- **Copperline only.** All figures are emulated. The Paula latency, the
  stop condition and the channel mapping are repeated on real hardware
  before release.
- **Not measured:** the `ari.audio` path's latency, partial channel steals,
  and AHI 6.

## Measured since

No target is changed by these.

| Target | Result | Record |
| --- | --- | --- |
| Native stream latency 40 ms or less | Met for Paula (30–38 ms) and the Toccata at 44,100 Hz (33–37 ms). The Toccata at 22,050 Hz is 49–58 ms: `toccata.audio`'s buffers and the board's FIFO are fixed in bytes, so they hold twice as long at half the rate, and ARI cannot change them | `../phase4.md` |
| `ari.audio` path latency 80 ms or less | Met: 57–62 ms for a low-level AHI program on the 68030/50 at 44.1 kHz on the Toccata; device units 54–60 ms under AHI 4.18 (81–91 ms under AHI 6.6, measured on a 68060). On the 68060 since the stale-buffer fix (`../phase4.md`, "Application corpus"): 64–67 ms for a low-level program | `../phase4.md` |
| `ari.audio` differential threshold 60 dB | Met: identical to stock AHI for the 16-bit, HiFi and device-unit paths under AHI 4.18 and 6.6 | `../phase4.md` |

## Estimate

The 1.0 estimate in `docs/proposal.md` stands; no Phase 0 result adds a
phase. The chip-RAM ring and the extra `ari.audio` modes fit in Phases 2
and 3 as planned.

## Changed since: the minimum CPU is the 68020 (Dec 2026)

The proposal kept a 68000 / 2.x build as a later item ("Low-end Paula
modes and the 68000 / 2.x build"). Simon's decision: it is dropped. The
supported minimum is a 68020 with AmigaOS 3.0, which the 1.0 build and
installer already enforce, and the 68000 is left to whoever is updating AHI
(AHI 4 supports a 68000; a 68000 server would pair with it). Nothing in
`targets.md` changes: its reference machine (68030/50) and secondary (68060/50)
are above the minimum, but a stock A1200 (68EC020 at 14 MHz, chip RAM only)
is now the floor, and tuning is measured on it as well (`optimisation.md`,
`phase7.md`). Consequence for the code: 68020 instructions may be used in
hand-written code, within what the 68060 also has.

## Added since: a target for the floor machine (Dec 2026)

Written before the floor machine has been measured, so that it can fail
(the `targets.md` rule). With the 68020 the supported minimum, a stock
A1200 (68EC020 at 14.19 MHz, 2 MB chip RAM, no fast RAM, no FPU, OS
3.x) is the floor. Most people will use one stream, so the target is two,
with room left over for the program that makes the sound:

| Item | Target |
| --- | --- |
| Floor machine, two streams to Paula | Two 16-bit stereo streams at the output's own rate (22,050 Hz, so nothing is resampled), each with a gain other than unity, mixed to Paula's 8-bit mode in 20 ms quanta: the server's mix uses at most half the CPU (mix time divided by audio time over 10 seconds, as the stop condition measures it), leaving half for the programs |

The 14-bit modes, resampling, hosted sound cards and AHI programs are
not part of the floor target: a 68020/14 with chip RAM only is not a
machine for them, and they are measured on the 68030/50 reference.
Copperline's 68020 and chip-RAM timing have to be checked as the 68030's
were (`copperline-timing.md`), and the result passes only with the error
band applied in the unfavourable direction.

## Changed since: the memory target is raised (Dec 2026)

| Item | Was | Now |
| --- | --- | --- |
| Memory | Server and `ari.library` code and static data 64 KB or less, rings excluded | **128 KB or less**, the same scope |

Why: the server grew with what came after the target was set (prefs files,
hosted AHI drivers, several outputs, the module report, the AHI host), and
stands at 98.9 KB at `-O3` (`C:ARI` 93.3 KB, `ari.library` 5.6 KB; `phase7.md`
"E. Sizes"). Meeting 64 KB meant building most of the code `-Os` (62.8 KB at
Phase 5, CPU cost never measured) for a saving that matters only on a
chip-RAM-only machine: most people using AHI today have fast RAM, and 99 KB
is about 5% of a stock A1200's 2 MB. Simon's decision, taken at tuning as
Phase 5 left it. 128 KB leaves 29 KB of headroom for 1.x. Not counted, as
before: rings, `ahi.device` (54 KB) and `ari.audio` (7 KB), which load only
when an AHI program uses them. The build stays at `-O3`.

Dec 2026, after the bug-report facility took the total to about 120 KB:
Simon: the 128 KB is a guideline, not a hard ceiling. Go over it when a
feature earns its size, and say so here with the figure; do not shrink
features or drop to `-Os` to stay under it.

## Floor target: result (Dec 2026)

Measured in Phase 7 (`../phase7.md`, "Result"): one stream 30.6% and two
streams 51.1% of the server's time with `RATESNAP YES`, met within the
measurement's error band; with the default, exact resampling, one stream is
52.3% and two cannot get under half the CPU on a 68EC020/14. The target's
wording "so nothing is resampled" does not hold on Paula, whose period gives
22,030 Hz for a 22,050 Hz request; `RATESNAP` is what makes that so. The
target is not changed.

