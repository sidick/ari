# Phase 2 record

Phase 2 of [proposal.md](proposal.md) ("Phases for release 1.0"): the
native Paula driver, with mixed 8-bit and 14-bit output, true rates,
`audio.device` allocation, hold-time release and a release control.
Decision made for this phase: when Paula is taken by another program or
released on request, streams keep running in real time and their sound
is discarded (rather than pausing them). A stream reports that it is not
being heard as `ARIS_SILENCED`, with a state notification each way.

## What was built

| Part | Where | Notes |
| --- | --- | --- |
| Driver | `server/out_paula.c` | The default output: `ARI [MODE=14\|8] [QUANTUM=ms] [AHEAD=n] [HOLD=s] [PRECEDENCE=n] [DITHER]`, defaults 14-bit, 10 ms blocks, 2 ahead, 3 s, −90 |
| Period | `core/src/paula.c` | Rate to period at the machine's colour clock (PAL or NTSC, from the E-clock); the true rate is reported (22,050 Hz asks for period 161, 22,030 Hz on PAL). Shortest period 124 (28,604 Hz on PAL) |
| Calibration | `core/src/paula.c`, `core/src/mix.c` (mix ops version 3) | 14-bit through the calibration table CyberSound's and AHI's tools write, when `ENV:CyberSound/SoundDrivers/14Bit_Calibration` exists (256 bytes, or 512 for separate sides) |
| Dither | `core/src/mix.c` | TPDF for 8-bit output, now one xorshift32 step per frame, so no multiply |
| API | `include/libraries/ari.h`, [api.md](api.md) | Appended: `ARIA_Release`; output states `ARIS_STANDBY`, `RELEASED`, `TAKEN`; stream state `ARIS_SILENCED`. Driver interface: `control()` |
| Tools | `tools/` | `AriCtl RELEASE`, `RESUME`, and the output's reason in `LIST`; AriPlay prints when it stops and starts being heard |
| Test | `scripts/paulatest` | Copperline, with Paula's channels captured |

### How it works

- **Ring in chip RAM.** The output stage writes straight into the
  block Paula will play next: `AHEAD + 2` blocks per channel. Paula's AUD0
  interrupt comes as a block starts. The handler only queues the next
  block's pointers (or a silent block, counting an underrun) and wakes the
  server. Phase 0's interrupt-time copy is gone.
- **Allocation.** No channels are held until a stream opens. Then the
  driver allocates them (all four for 14-bit, 0 and 1 for 8-bit) with
  `ADIOF_NOWAIT` at precedence −90, keeps an `ADCMD_LOCK` out, and starts
  DMA once the blocks ahead are mixed. A refusal means another program
  holds Paula at a higher precedence. The driver then queues a waiting
  allocation and reports `TAKEN`.
- **Steal.** The lock's reply means another program wants the channels and
  is blocked until ARI frees them. The server is woken by the reply, stops
  DMA, gives back the interrupt vector and frees at once. It then queues a
  waiting allocation with the same key, which completes when the other
  program frees.
- **Hold time.** With no streams for `HOLD` seconds, the channels are
  freed (`STANDBY`). They are taken again when a stream opens.
- **Without Paula** (standby, released, taken), the driver hands out
  blocks on the server's clock and discards them, so streams and their
  writers never stall.
- **Calibration.** Entry *i* of the file is the size of the coarse step
  from *i* − 128 to *i* − 127 in fine units. A sample *x* maps to the
  fine-unit position *x* · *S* / 32768, where *S* is the sum of the 128
  steps on its side of zero. The file's last entry is a sentinel, not a
  step, so the step above coarse 127 repeats entry 254's; with nominal
  steps both halves then have the same slope. The coarse byte is the step on the zero side of
  that position, and the fine byte is the remainder: 0..+126 above zero,
  −126..0 below. Near zero, only the fine channel moves. The 65,536-entry
  table is built once at startup. ARI's code is written from that
  description and does not come from AHI.
  - Without a file, the plain split (coarse = high byte, fine = the next
    6 bits) is used, as AHI's own uncalibrated split does.
  - With all steps at 64, the table gives exactly that split above zero
    (host test).

## Tests

- **Host and m68k.** `tests/test_paula.c` covers:
  - periods for PAL and NTSC, clamping;
  - every table entry against the definition, with nominal and measured
    steps;
  - the calibrated output stage;
  - decoding both file sizes and rejecting bad entries and sizes.

  `test_engine` covers silenced streams and output states, with their
  notifications. The dither vectors were regenerated from the Python
  model.
- **Copperline**, `scripts/paulatest` on `bench-030`:
  - **Plain playback.** A WAV plays alone with no gap: every 10 ms window
    of its second on Paula's channel 0 has sound.
  - **Steal.** While a looping 8SVX plays, `adprobe steal 0` allocates all
    four channels through `audio.device`. It got them **3 ms** after
    asking (target: within a 20 ms quantum).
  - **Recovery.** Meanwhile the output reports `taken`, the stream
    `silenced`, and AriPlay prints "not heard". When the thief frees,
    Paula comes back (`active`, `playing`, "heard again").
  - **Release.** `AriCtl RELEASE` and `RESUME` behave the same way.
  - **Hold time.** 3 s after the last stream, the output is in standby.
- 8-bit with dither and 3 blocks ahead (5 slots, which is not a power of
  two) plays the WAV without a gap and leaves channels 2 and 3 alone.
- `scripts/itest` still passes. Its object IDs moved, because AriPlay now
  holds a notification handle too.
- The captured channels of a 1 s two-tone WAV are continuous for exactly
  1.000 s with a steady level. The residual against a fitted sine is
  −33 to −40 dB, which is the image of Paula's sample-and-hold at
  22 kHz in a 44.1 kHz capture, not mixer error.

## CPU on a 68030/50

**Idle counter at priority −128** (`bench/idlecpu`, against a baseline of
1,827,278 passes/s). This share includes the player, which reads its file
from `RAM:`.

| Load | Paula 14-bit | Paula 8-bit | Null output (Phase 1) |
| --- | --- | --- | --- |
| Server, no streams (Paula freed) | 0.6% | 0.5% | 4.1% |
| One 16-bit stereo stream at 22,050 Hz | 31.7% | 28.8% | 19.7% |
| One at 44,100 Hz | 37.2% | 34.2% | 33.5% |
| Two (22,050 and 44,100 Hz), 14-bit | 58.1% | | |

**The server's own report** (14-bit, over its whole run, idle startup
included):

| Load | Server |
| --- | --- |
| One stream at 22,050 Hz | 20.4% |
| Two streams | 33.6% |

The stop condition (two 16-bit stereo streams to 22 kHz under half the
CPU) holds for the server.

A 22,050 Hz stream costs more on Paula than on the null output for two
reasons:
- **It is resampled.** Paula's true rate is 22,030 Hz, so a 22,050 Hz
  stream goes through linear resampling, as the proposal expected.
- **Passes are shorter.** Blocks are 10 ms, not 20 ms, so the per-pass
  costs come twice as often.

**Output stages** (`bench/enginebench`, under volamos, one stream,
441-frame passes):

| Stage | Cycles per pass |
| --- | --- |
| 16-bit | 110,000 |
| 8-bit | 115,700 |
| 8-bit dithered | 147,400 (was 189,800 with the multiplying generator) |
| 14-bit | 122,800 |
| 14-bit calibrated | 133,800 |

So calibration costs about 1% of the CPU, and dither about 3%.

**Server wake-ups.** Measuring found that the server still woke every
half block on its timer, although Paula's interrupt paces it. That cost
7% when idle. The timer now runs every 100 ms when the hardware paces the
output, or when an output that can lose its hardware has no streams.

## Left for later phases

- **Real hardware.** The channel sides (0 and 3 left) and the calibration
  are still checked only on Copperline. AHI documents the opposite labels
  for the same pairs, and has a swap option. CyberSound and the HRM agree
  with ARI.
- **Higher rates.** Periods below 124 (rates above about 28.6 kHz) need a
  31 kHz display mode; the driver does not detect one yet.
- **Settings.** `HOLD`, `AHEAD`, `PRECEDENCE`, `DITHER` and `MODE` are
  command-line arguments; prefs come in Phase 5, as does a hotkey for
  release.
- **Per-object notification.** Notification has no per-object filter, so
  AriPlay is woken for every stream's state change and checks its own.
  A filter tag can be appended later.
