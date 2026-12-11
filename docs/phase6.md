# Phase 6 record

Phase 6 of [proposal.md](proposal.md): ARI's own `ahi.device`, so that AHI
programs play with no AHI installed. Simon's decision after Phase 5: the
device reports AHI version 4 and gains version 6 features only where a
program in the corpus needs one.

It is written from the published interface: `ahi.doc` (autodocs),
`ahidev.guide` (developer guide), the SFD/FD files and `devices/ahi.h`
from `m68k-amigaos-ahidev.lha` (AHI 6.0 developer archive, local copy
`/Users/simond/src/amiga-gcc/download/m68k-amigaos-ahidev.lha`), and from
how stock AHI 4.18 behaves on `ahi-030`. AHI's device source is not read
for it, and the archive's driver sources are not either. The headers are
used from the toolchain's SDK and never copied into the repository.

## What the interface is

From the autodocs and the FD. Everything below is what version 4 of the
device has to answer.

**Library interface** (opened with `OpenDevice("ahi.device", AHI_NO_UNIT)`;
`io_Device` is then the library base the program calls):

| Call | Notes |
| --- | --- |
| `AHI_AllocAudioA`, `AHI_FreeAudio`, `AHI_ControlAudioA` | One server stream per allocation. Tags: audio ID, mix frequency, channels, sounds, sound and player hooks, player frequency and its limits, user data. `ControlAudio`: play and stop, mix frequency query; the record, input and output tags fail cleanly |
| `AHI_SetVol`, `AHI_SetFreq`, `AHI_SetSound`, `AHI_SetEffect` | Per channel. Not in the autodocs; semantics from the developer guide. `AHISF_IMM` takes effect now, otherwise at the end of the current segment. A sound repeats until another is queued |
| `AHI_LoadSound`, `AHI_UnloadSound` | Sample (8- and 16-bit, mono and stereo; 32-bit and 7.1 are V6) and dynamic sample |
| `AHI_PlayA` | The three Set calls in one tag program, with one loop segment |
| `AHI_NextAudioID`, `AHI_GetAudioAttrsA`, `AHI_BestAudioIDA` | The mode database |
| `AHI_AllocAudioRequestA`, `AHI_AudioRequestA`, `AHI_FreeAudioRequest` | The mode requester |
| `AHI_SampleFrameSize` | |
| `AHI_KillAudio`, `AHI_AddAudioMode`, `AHI_RemoveAudioMode`, `AHI_LoadModeFile` | Private LVOs, used by AHI's own tools. Present, failing cleanly |

**Device interface** (units 0 to 3): `CMD_WRITE` (the sample format,
frequency, volume, position and link for double buffering, precedence in
`ln_Pri`), `CMD_STOP`, `CMD_START` (both nest), `CMD_FLUSH`, `CMD_RESET`,
`NSCMD_DEVICEQUERY`; `CMD_READ` fails cleanly until 1.1.

**Callbacks.** The player, sound and (recording) hooks follow register
conventions and may be called from an interrupt, "but you cannot count
on that". ARI calls them from a task of its own, which is allowed.
AHI's rule that only the allocating task, or the hooks, may call the
other functions is what lets the channel mixer be single-threaded.

## Design decisions

- **Channel mixer in `core/`** (`chmix.h`, `chmix.c`): portable, no
  allocation, integer only, host-tested. The device turns the Set calls
  and `AHI_PlayA` into its calls and renders blocks with
  `ari_chmix_mix()`, then writes them to the allocation's stream.
- **One task per allocation**, as `ari.audio` has one puller task per
  allocation: it calls the player hook at the player frequency, mixes
  the frames in between and writes them to the ring.
- **Sound hook semantics.** AHI says it works like Paula's audio
  interrupts: it is called when a segment starts, including the first
  and each repeat, and a segment queued from it (`AHISF_IMM` clear) takes
  over at the end of the current one. The mixer reports each segment
  start through a callback and the device calls the hook.
- **Segments longer than 64K frames.** The inner loops keep a 16.16
  position, which wraps at 65,536 frames. The channel mixer keeps its
  own position in whole frames, offsets the data pointer for each call
  and hands the inner loops only the fraction, in blocks short enough
  that they never wrap.
- **Interpolation.** Two quality levels, which become the two mode IDs
  (HiFi and normal): `hifi` interpolates linearly, otherwise the nearest
  frame plays. At unity frequency neither does anything.
- **Not supported in 1.0, and reported so:** backwards play (a negative
  length silences the channel; the modes report no ping-pong), 32-bit
  and 7.1 samples, dynamic samples with no address, the zero-crossing
  anti-click delay of V6, recording.

## Built

### M6.1: the channel mixer (`core/src/chmix.c`)

Tests: `tests/test_chmix.c`, 19 groups on the host (little-endian, 64-bit)
and on m68k under `scripts/amiga-test`; also run once under AddressSanitizer
and UBSan on the host. They cover the frequency step (exact to 16 bits),
the gains, loops and one-shots, a segment queued from the start callback,
a sound of 70,000 frames played across many blocks and wrapping,
interpolation and nearest, loop pitch over fractional steps (the overshoot
at each end carries into the next pass), pause and resume, mono and
stereo, 8 and 16 bit, two channels adding, queued volume and frequency,
bad calls, queued calls on a silent or paused channel (they apply at
once), a queued segment starting at its own first frame, a sound
unloaded or shortened under a playing channel, bad arguments to init,
and a callback that restarts its own channel (it cannot hang the mixer). The
tests put poison values after every sound, so a read past the end shows
in the output as well as under the sanitizer.

Cost, `bench/chmixbench` under `volamos --cpu 68030 --clock-mhz 50
--cache`: each voice a looping one-second 16-bit stereo sound at 44.1 kHz,
mixed to a 22,050 Hz output in 441-frame (20 ms) passes with the 16-bit
output stage. The same load as the Phase 0 AHI figures
(`phase0/ahi-mixer-cost.md`). Per voice, from the 4 and 8 voice runs:

| Quality | Cycles per pass | Share of a 68030/50 | AHI 4.18, `Paula:14 bit stereo++`, per voice |
| --- | ---: | ---: | ---: |
| `hifi` (interpolating) | 124,000 | 12.4% | 5.4% (normal), 15.6% (HiFi, calibrated) |
| nearest frame | 51,000 | 5.1% | |

AHI's figures include `paula.audio`'s conversion and interrupt; ARI's
exclude the output (a server mix follows). The comparison is only
approximate, so the figures are to be checked on the same machine in
Copperline once the device exists. Per-voice cost of the server's mix of
the allocation's stream comes on top.

### M6.2: the device, low-level interface (`ahi/ahi_device.c`)

`DEVS:ahi.device`, version 4.1, built like `ari.audio` (no startup code,
ROMTag and function table in the one file; 21.8 KB of code, of which
the core's mixing loops are most). Built:

- `OpenDevice()` for `AHI_NO_UNIT`; units 0 to 3 are refused for now.
  `BeginIO()` answers `IOERR_NOCMD`.
- `AHI_AllocAudioA()` (starting the server if it is not running),
  `AHI_FreeAudio()`, `AHI_ControlAudioA()` (play and stop, the mix
  frequency query, output volume, the hooks and player rate changed
  while running), `AHI_SetVol()`, `AHI_SetFreq()`, `AHI_SetSound()`,
  `AHI_LoadSound()`, `AHI_UnloadSound()`, `AHI_PlayA()` with loops,
  `AHI_SetEffect()` for master volume, `AHI_SampleFrameSize()`.
- The mode database: `AHI_NextAudioID()`, `AHI_GetAudioAttrsA()`,
  `AHI_BestAudioIDA()` with `AHIB_Dizzy`. Four modes, the same IDs and
  names as `ari.audio`'s (hardware 0x48): 16-bit stereo and mono, and
  the HiFi pair. The normal pair plays the nearest frame and the HiFi
  pair interpolates. Rates 8000 to 48000 (seven offered, the nearest
  taken).
- The requester calls exist and report the requester cancelled.
- One puller process per allocation: calls the player hook at its rate
  (or every 20 ms without one), mixes the channels, writes the stream;
  a semaphore keeps the program's calls and the puller's passes apart,
  and nests, so the hooks can call back. It writes blocks until it has
  put a watermark's worth in the stream each time the server asks,
  because a player tick can be shorter than the server's quantum. With
  the server gone it goes on calling the player in time, unheard.

`scripts/devtest` on `bench-030` (OS 3.2.2, no AHI): the modes and their
attributes, the on-demand start, and `ahiclient` playing its signal at the
mixing rate through the three kinds of mode into the server's file
output: the file holds the signal exactly (each side at half gain for a
mono sound at the centre pan; the sum of the sides in a mono mode), twice
over; two programs are two streams, heard together, with no underruns,
at 40 ms latency.

Found on the way: `AHI_SetSound()` with length 0 plays the whole sound
(the test client relies on it, and plays on stock AHI), so the channel
mixer does the same.

## Open points, to settle by measuring stock AHI on `ahi-030`

These are behaviours the documents do not give. Each is measured against
stock AHI 4.18 and then fixed in the mixer, the differential test being
the check.

- **The pan law.** Mono sources go to the sides in linear proportion
  (centre: half each) and stereo sources keep their sides with the pan
  as a balance. `ari_ch_gains()`; provisional.
- **Channel scaling.** AHI divides by the number of channels so that
  sums cannot clip (`AHI_SCALE_FIXED_SAFE` and the others in `ahi.h`).
  The device sets the mixer's `master` gain; which scaling stock AHI
  applies by default on 4.18, and how it relates to channels and
  volume, is to be measured.
- **Negative pan** (surround) plays as its mirror.
- **Volumes above 1.0** are accepted to 8.0 and then cut.
- **Which task calls the hooks, and how late.** Programs written for
  interrupts may assume the hook runs at a fixed point relative to the
  mixing. The corpus will show.

## Next

1. The low-level interface against stock AHI: the same test signals
   through both on `ahi-030`, to settle the open points above (pan law,
   scaling, hook timing).
2. Device units and `CMD_WRITE` (and `CMD_STOP`, `CMD_START`, `CMD_FLUSH`,
   `CMD_RESET`, `NSCMD_DEVICEQUERY`, double buffering by `ahir_Link`).
3. The requester.
4. The installer's replace-or-keep choice, the user documentation, the
   corpus on a machine with no AHI, the differential, the Phase 6
   success criteria.
