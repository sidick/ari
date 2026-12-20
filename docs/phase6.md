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
  `ari_chmix_fill()` (`phase7.md` 15; `ari_chmix_mix()` at first), then
  writes them to the allocation's stream.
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
  and 7.1 samples, the zero-crossing anti-click delay of V6, recording.
  Dynamic samples with no address were on this list until the
  application corpus: DeliTracker's AHI-NotePlayer plays every note
  through one (below).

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
- The requester calls exist and report the requester cancelled. (The
  device interface came after: M6.3, below.)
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

### M6.3: the device interface (units 0 to 3, `CMD_WRITE`)

Every `OpenDevice()` of a unit is an opener with a stream of the server
of its own and a channel mixer of its own, so programs sharing a unit are
mixed by the server and each has its own gain, which stock AHI cannot
give. The copies a program makes of its request share the opener (they
carry its `io_Unit`).

- **`CMD_WRITE`.** Sample types 8 and 16 bit, mono and stereo, any
  frequency to 16 times the unit's, volume and position per request.
  Requests that are not linked play at the same time (up to 16 per
  opener; more wait their turn rather than being muted). A request linked
  by `ahir_Link` is queued as the next segment of its predecessor's
  channel, so double buffering has no gap. A request is replied when it
  has been mixed, with `io_Actual` its length; its sound memory is the
  program's until then.
- **`CMD_STOP` / `CMD_START`** nest and count per unit; while stopped
  nothing is mixed and the writes sent meanwhile all begin together at the
  START. **`CMD_FLUSH`**, **`CMD_RESET`** and `AbortIO()` reply requests
  aborted (`IOERR_ABORTED`) with `io_Actual` the bytes played; a close
  aborts what is outstanding. **`NSCMD_DEVICEQUERY`** lists the commands.
  `CMD_READ` is refused until 1.1.
- **Units** play at 22,050 Hz in the stereo 16-bit mode, nearest frame.
  Choosing these per unit comes with the unit settings (next).
- **The stream** is opened by the first write and closed after three
  seconds with nothing to play, and again on the next. A short grace
  period after it opens (5 ms) lets the burst of writes a program sends
  at once all arrive before the first block is mixed; without it two
  writes sent back to back began one block apart. It costs 5 ms on the
  first sound after a stream opens.
- **Closing** drains the stream before closing it: a program may close
  the unit the moment its last write is replied, and that was a block
  before the sound has played.

Found on the way, by the worker that debugged the first hang with
Copperline's reverse execution: exec's `SendIO()` clears `IOF_QUICK` but
leaves the request's node type as `NT_REPLYMSG`, so a device that keeps a
request must set `NT_MESSAGE` or the client's first `WaitIO()` takes it
for already replied and writes zero over address 4: a Guru at the next task
switch. The same run showed that a Copperline run that times out leaves
the machine disk dirty and the next boot stops at "Error validating";
`scripts/machine build` restores it (`CLAUDE.md`).

`scripts/devtest` checks, on `bench-030` with no AHI: chained writes of
a one-second sound play as three seconds with no gap, exactly; two writes
at once are the sum, exactly; the same two held by `CMD_STOP` start
together at the `CMD_START`; `AbortIO()` replies -2 with part played; the
query lists the commands; two openers of two units are two streams; a
missing unit is refused.

### M6.4: the unit settings (`ENV:ARI/Units`)

A third prefs file, parsed by the portable core (`core/src/prefs.c`,
host tests in `tests/test_prefs.c`) and read by `ahi.device` each time a
unit is opened or a program allocates audio: per unit (0 to 3) and for the
low-level interface, the mode, rate, channels and output. The low-level
entry gives the defaults for `AHI_DEFAULT_ID` and `AHI_DEFAULT_FREQ`. What
a unit's openers do follows from it: the stream's format and rate, the
HiFi or nearest-frame quality, the scale of a write (1/channels, where
stock's default is 4), and the output the stream plays on (resolved by
name when the stream opens). `scripts/devtest` checks a mono unit with its
own channel count, a unit sent to a second output (absent from the first
output's file), and the low-level default mode from the file.

Not done: merging a unit's openers into one stream (the lead from the
comparison's case 9f stays in `optimisation.md`), and AriMixer or AriCtl
showing or editing the units.

### M6.5: the mode requester (`ahi/ahi_requester.c`)

`AHI_AllocAudioRequestA()`, `AHI_AudioRequestA()` and
`AHI_FreeAudioRequest()`, in GadTools so it runs on OS 3.0: a list of the
modes, a rate gadget (a cycle gadget over the seven offered rates) when
the program asks for one with `AHIR_DoMixFreq`, the default entry with
`AHIR_DoDefaultMode`, OK and Cancel (with the program's own texts). It
honours `AHIR_FilterTags` and `AHIR_FilterFunc`, the initial mode and rate,
the title, the position, the font, the screen or public screen name, and
`AHIR_SleepWindow`; tag values stay in effect between uses, as AHI says.
Keys: up and down move the selection, Return is OK, Escape cancels, and a
second click on an entry is OK. The result is `FALSE` with `IoErr()` 0
when cancelled, `ERROR_NO_MORE_ENTRIES` (232) when the filters leave no
mode, and `ERROR_NO_FREE_STORE` when it cannot open.

Not done: the information window (`AHIR_InitialInfoOpened` is ignored),
the locale (English only), a window size of the program's choosing, and
sharing the parent window's IDCMP port (`AHIR_IntuiMsgFunc` is never
called).

`scripts/reqtest` on `bench-030` drives it through Copperline's control
server: Down and Return choose the mode and the lowest rate; with only
mono modes asked for the list holds two and Return with none selected
does nothing; Escape cancels; a filter that passes nothing opens no window.
Screenshots (`build/run/req-[123].png`) are for review by eye.

### M6.6: the installer, and the user documentation

`dist/Install-ARI` installs ARI's `ahi.device` where there is no AHI, and
where there is, asks (AVERAGE and EXPERT; NOVICE keeps what is there)
whether to use it in place of AHI's. Yes sets AHI's aside as
`DEVS:ahi.device.stock`, copies ARI's, marks it with
`ENVARC:ARI/OwnDevice` and removes `ari.audio`; No keeps AHI's and
installs `ari.audio`, putting AHI's back first if ARI's had replaced it.
`Deinstall-ARI` removes ARI's device and puts AHI's back. A default
`ENVARC:ARI/Units` (all comments) is installed where there is none.
`scripts/release` ships `Devs/ahi.device` and `Prefs/Units`.
`scripts/installtest` on `install-030` (AHI 4.18) goes through every
path: NOVICE keeping AHI, AVERAGE replacing it, NOVICE keeping that,
AVERAGE switching back, the NOVICE and AVERAGE deinstalls restoring
AHI's device, and, with AHI's device renamed away, a NOVICE install and
deinstall on a machine with no AHI.

Found on the way: a mode ID ARI does not know (one saved for a sound card
under AHI) made `AHI_AllocAudio()` fail; it now plays as the default
mode, as the proposal said. `scripts/devtest` checks it.

The user documentation (`userdocs/`) now describes ARI's own device as
the way AHI programs play, and `ari.audio` as the way for a machine that
keeps AHI: `AHI-Programs.md` is rewritten, with what the device does not
do; `Installation.md`, `Settings-Reference.md` (Units), the index, the
FAQ and the Shell and Outputs pages follow.

### M6.7: the device's failure cases

`scripts/devfail` on `bench-030` (no AHI), each case leaving the machine
running:

- **The server quits** (`AriCtl QUIT FORCE`) under a low-level program
  and under a device-unit program, both playing: both finish normally,
  unheard once the server has gone; a program started afterwards starts
  the server again and plays.
- **The server quits between a program opening a unit and its first
  write**: the write starts the server again and plays. Opening a stream
  now starts the server if it is not running, for a unit open for hours
  and for a low-level program between allocating and playing.
- **A program exits without `AHI_FreeAudio()` or `CloseDevice()`**, with
  its sound looping or a write in flight: nothing on AmigaOS frees
  either, and the device's task for it would mix for nobody for ever, with
  its stream in the server. Each puller now looks each second or so at
  whether the program that allocated or opened is still there (its task
  in exec's lists, and the Shell command's seglist where it is a Shell
  command's, as the server's client check does), and when it is gone
  closes its stream and ends. For a unit the requests in flight are
  dropped without a reply: their reply ports went with the program. The
  memory stays, marked, for a close that another task may still make
  (about 26 KB a program that left). The test runs the leavers from
  `Run`: a Shell command is the Shell's own task, whose end can only be
  seen when the next command is loaded somewhere else, so a command that
  leaves is reaped when that happens, and otherwise stays until the Shell
  does. A program that changes its name with `SetProgramName()` is not
  taken for gone, as it would be by the server's client check (that
  would stop its music).
- **No server installed** (`C:ARI` missing), and **no `ari.library`**:
  `AHI_AllocAudio()` returns NULL and a unit does not open, with the
  programs' usual messages and no crash.

## Application corpus

`scripts/corpusdev [MACHINE]`, by default on `machines/corpus-060` (the
Phase 4 corpus machine: 68060/50, OS 3.2.2, AHI 4.18, Toccata). The
programs of `scripts/corpustest`, unmodified, play through ARI's own
`ahi.device` with no AHI on the machine, against the same program through
stock AHI on the Toccata directly. One machine run does both: the
reference first, with the machine as built; then the machine is made a
"no AHI" one as `Install-ARI` does it (AHI's `DEVS:ahi.device` set aside
as `ahi.device.stock`, ARI's copied in, `Avail FLUSH` to drop the one
loaded at boot; AHI's drivers stay in `DEVS:AHI`, since `toccata.audio` is
how the server drives the card, and `ari.audio` is not installed), the
server started on the Toccata at 44.1 kHz, and each program played again.
`ENV:ARI/Units` gives unit 0 the reference's rate and channels (`UNIT 0
RATE 44100 CHANNELS 4`; AHI's prefs gave the direct unit 44.1 kHz and
its default four channels). Programs that take a mode are given ARI's
plain 16-bit stereo one (`0x00480001`, nearest frame, as stock's
"Toccata:16 bit stereo++" is). The card's output is captured by
Copperline's stems and compared as the Phase 4 corpus does: half a second
from the middle of each ARI run aligned in the direct run by
cross-correlation, error energy at least 60 dB below the signal; and,
since ARI's device has a mixer of its own, the level of the aligned
window on each side. The programs and the test material come from
`scripts/corpusmedia`, shared with `corpustest` (fetched from Aminet by
pinned hash; nothing third-party in the tree). AHI's device is put back
at the end, so the machine is as built for `corpustest`.

| Program | AHI path | Through ARI's device against stock AHI directly | Level | Dropouts, underruns |
| --- | --- | --- | --- | --- |
| Play16 1.10 | Low-level, mode as an argument | Identical (every frame) | 0.00 dB | none |
| HippoPlayer 2.67 | Low-level, its PS3M mixer: the module is one AHI sound, notes are set calls from the hooks | Identical, after the segment-end fix below (−18.2 dB before it) | 0.00 dB | none |
| DeliTracker 2.32 with AHI-NotePlayer 1.8 | Low-level through the noteplayer, one dynamic sound for every note | Identical, after both fixes below (silent before the first, −28.3 dB before the second) | 0.00 dB | none |
| AmigaAMP 2.25 | Device unit 0 (1 directly), `CMD_WRITE` | Identical (every frame) | 0.00 dB | none |
| AmigaAMP, HippoPlayer and `AriPlay` at once | Two device streams and a native one | **Not achieved on this machine**: AmigaAMP falls silent when HippoPlayer starts (below) | | 16 to 24 output underruns in that period, in three runs |
| Play16, HippoPlayer, AmigaAMP on Paula (`OUTPUT paula`, no card) | | Heard on Paula's channels (8.0 s at −26 dBFS, 3.8 s at −27, 4.0 s at −38 on channel 0), each its own stream, no underruns | | |

"Identical" is an error energy below −200 dB after alignment: the same
16-bit frames. Every program is its own stream in `AriCtl LIST`, named
after the program's task (`Play16`, `HippoPlayer`, `AHI-NotePlayer`,
`AmigaAMP PlayTask`: AmigaAMP opens the unit from a task of that name),
with a non-zero peak on both sides and no underruns; DeliTracker reports
`AHI-NotePlayer` as the noteplayer in use on both sides. The latency of
an AHI program (`ahiclient mark` and `devmark`, a mark on Paula channel 3
against the card's output, as `ahiaudiotest` measures it): 63–67 ms for
a low-level program and 41–70 ms through a unit, on the 68060/50 at
44.1 kHz; through `ari.audio` on the same machine Phase 4 measured 64–67
and 52–71 ms.

CPU on the 68060/50 at 44.1 kHz (`bench/idlecpu`, idle baseline
12,376,096 passes/s), with Phase 4's figures through `ari.audio` for
comparison:

| Program | Through ARI's device | Through `ari.audio` (Phase 4) | Toccata directly |
| --- | ---: | ---: | ---: |
| Play16 | 39.0% | 32.3% | 18.1% |
| HippoPlayer | 46.0% | 34.6% | 19.0% |
| DeliTracker | 45.9% | 32.8% | 17.2% |
| AmigaAMP | 77.7% | 74.7% | 57.9% |
| AmigaAMP, HippoPlayer and `AriPlay` at once | 79.0% (AmigaAMP silent) | 96.3% | |

ARI's own device was expected to be cheaper than `ari.audio`, with no
AHI mixer in front of it; it is dearer by 3 to 13 points. The server's
mix of the one 44.1 kHz stream is 31% of its time on this machine, so
most of the cost is the server's, not the device's; the channel mixer's
pass (the C loops of `core/src/chmix.c`) costs more than AHI's assembly
mixer did for the same voices. A lead in `optimisation.md`.

What the corpus found, in the order it was found:

- **DeliTracker's AHI-NotePlayer did not play.** With ARI's device the
  genie loaded, but DeliTracker reported no noteplayer and nothing was
  heard. The genie's disassembly (`AHI-NotePlayer` is 12 KB) shows why:
  it allocates `AHIA_Sounds` 1 and loads that one sound as
  `AHIST_DYNAMICSAMPLE` with address 0 and length `0xffffffff`, then plays
  every note as `AHI_SetSound(channel, 0, address, length, AHISF_IMM)`
  with the sample's address as the offset, and queues the loop or
  `AHI_NOSOUND` behind it with the flags clear. That is AHI's idiom for a
  sound whose data is given per call, which ARI's device had refused as
  not supported (`AHI_LoadSound()` returned `AHIE_BADSOUNDTYPE`, and the
  genie gave up). The channel mixer now has dynamic sounds: 
  `ari_chmix_load_dynamic()` defines a sound of a type and no data, and
  `ari_chmix_set_sound_at()` gives a channel the address and length to
  play through it, so every channel can play a different sample through
  the one sound number. `AHI_LoadSound()` of a dynamic sample with no
  address and length `~0` makes one; `AHI_SetSound()` on it passes the
  offset as the address. Host tests in `tests/test_chmix.c`
  (`test_dynamic`). With it DeliTracker plays, through the noteplayer.
- **The module players differed from stock by 18 and 28 dB** (HippoPlayer
  and DeliTracker), at the same level, while Play16 and AmigaAMP were
  identical to the frame. Their difference was in the frames, in stretches:
  one voice a source frame out of step for a while, then back. To find
  the law, `ahiclient` gained a `seq` command (a one-second 997 Hz tone
  at a source rate of 8363 Hz, a tracker's C-2, into 22,050 Hz, with the
  set calls a module player makes), run on `ahi-030` through `ari.audio`
  and on `bench-030` through ARI's device into the server's file output
  as `scripts/ahicompare` does, and the two WAVs compared frame by frame
  (the position in the source reconstructed from each output frame). A
  looping one-second sound was identical through its wrap, so the 16.16
  step and the carry of the overshoot at a repeat are stock's. Two things
  were not:
  - **A queued segment carries the phase.** When a segment queued with
    the flags clear takes over at the end of the current one (a loop
    behind a one-shot: both players do this from the sound hook), stock
    AHI runs the position on, whole frames and fraction, as if the two
    were one sample; ARI started the new segment at its first frame with
    the fraction cleared. From that point ARI was a fraction of a source
    frame behind, which the nearest-frame mode turns into a different
    frame on about a tenth of the output frames, for the rest of the
    note.
  - **One 16.16 LSB at every segment end.** A short loop (64, 65, 100 or
    1000 frames) drifted ahead on stock by one 16.16 LSB of a source
    frame per wrap: a 64-frame loop at that step showed a single frame
    out of step every 907 output frames after 32 wraps, two after 200,
    with ARI the frame behind every time; for steps that are exact
    binary fractions (1/2, 1, 3/2, 2) nothing drifted. Stock's segment is
    an LSB short of its length, as if its end were the last frame's
    `.ffff`. Inaudible (a frame in 65,536 wraps), but it is what makes a
    module's frames stock's.
  Both are now in `segment_end()` in `chmix.c`: the overshoot and the
  fraction carry into a queued segment as into a repeat, and the position
  moves on one LSB at every segment end. A host harness of the channel
  mixer driven by the same `seq` cases then matched stock's capture frame
  for frame in all seven cases (queue at 8363 Hz, queue at 33,075 Hz with
  a whole-frame overshoot, loops of 64, 65, 100 and 1000 frames at
  8363 Hz, a loop of 64 at 33,075 Hz), and in the corpus run HippoPlayer
  and DeliTracker became identical. Tests: `test_queued_carries_phase`
  and `test_segment_end_lsb` in `tests/test_chmix.c` (the former replaces
  the test that asserted a clean start). At unity frequency the direct
  loop now runs whatever the fraction, since the fraction cannot change
  the frame read; before, the LSB moved a unity-step program (Play16,
  AmigaAMP) into the nearest-frame loop after its first buffer switch,
  whose gain rounding differs by an LSB.
- **Not a difference:** `AHI_SetVol()` and `AHI_SetFreq()` with the flags
  clear, half a second into a looping sound, change the sound at the same
  place on both sides (`seq vol`, `seq freq`: identical captures but one
  frame at the frequency change). A restart with `AHISF_IMM` from the
  main task lands in a different mixing block on each side (`seq retrig`),
  as timing from a task must; module players make their calls from the
  hooks, in step with the mix.
- **All at once does not fit the 68060/50 through ARI's device.** With
  AmigaAMP playing (77.7% of the machine), HippoPlayer's start
  (46% alone) takes the machine over 100%. AmigaAMP's decoder, at
  priority 10, then never blocks and runs flat out, and nothing at
  priority 0 runs: the test's Shell, which had just started HippoPlayer,
  ran its next line 3 min 21 s later (`Date` stamps in the output), and
  AmigaAMP's stream, which had been playing at −28 dBFS, is silent in the
  capture from the moment HippoPlayer joins until the Shell wakes
  (`AriCtl LIST` then shows it "playing" with a peak of 1%). The server
  rose to priority 19 and its output underran 16 to 24 times in that
  period, in three runs (never anywhere else). `AriPlay` played when the Shell got to it. Through
  `ari.audio` on the same machine (Phase 4) the three fitted at 96.3%.
  This is the cost table above, not a mixing law; the script runs the
  case and records it as a failure. Two practical notes: `bench/idlecpu`
  ends by waiting for its idler at priority 0, so the script runs it in
  the background in this case or the measurement itself would hold the
  Shell; and a Copperline run's text from different processes is not in
  step, so the stamps and the capture, not the order of lines, give the
  timeline.
- **An AHI game or an SDL port** was looked for on Aminet once more, in
  a bounded search, for the slot Phase 4 left open: freely
  redistributable, complete, AGA with 8 MB, sound without input. MikMod
  3.2.1 (`mus/play/mikmod_68k.lha`, the libmikmod player built for m68k,
  which writes 16-bit stereo to AHI's `AUDIO:` handler, mounted on the
  machine) was the one candidate that needed nothing else, and was
  fetched by pinned hash and run on both sides: it never played and
  printed nothing, and `mikmod -V` alone did not return in 150 s on
  `bench-030` (a crunched executable; a library it cannot open would
  leave it in a requester). It is not in the corpus. The SDL demo with
  music (`demo/intro/flares-0.4-m68k`) and the SDL games with 68k builds
  (SuperTux, LTris) need CGX/P96, which the corpus machine does not have;
  xrick needs PowerSDL; Abuse's data is shareware and its music a
  separate pack. The slot stays open.
- **Paula.** With the server on `OUTPUT paula` (22,050 Hz, 14-bit) and no
  card, Play16, HippoPlayer and AmigaAMP play through ARI's device on
  Paula's four channels, each its own stream with no underruns; AmigaAMP
  takes about four seconds to start on this path, so the script waits
  eight before stopping it.

## AHI comparison

The behaviours the documents do not give, measured against stock AHI 4.18
with `scripts/ahicompare`. Both sides are captured by the server's file
output as 16-bit stereo WAV at 22050 Hz, so the captures are exact and
comparable: on `ahi-030` (AHI 4.18) with `ari.audio` installed and
`ahi.prefs` putting the low-level unit and units 0 to 3 on ARI's 16-bit
stereo mode at 22050 Hz with 4 channels each, so the WAV is stock AHI's own
mixing result; on `bench-030` (no AHI) with ARI's `ahi.device`. The same
`ahiclient` commands run on both (`tone`, `player`, `sfunc`, `wtone`,
`wtwo`: pure sines from an integer sine table, one second long at an
integer frequency so the loop is seamless, peak 16000 = -6.23 dBFS), and
the same analysis measures each tone on each side with a Goertzel filter
over a steady second (exact for integer-hertz tones), finds the strongest
other component with a 4096-point FFT, and reads the hook figures from
the program's own output (E-clock stamps). A 4999 Hz marker before each
step keeps the two captures aligned even where one side is silent. The
figures are in `build/run/ahicompare/results.json`; the tables below are
gains in dB relative to the sample's own level, left and right.

### The laws: identical

Everything in the single-source group matches stock to 0.01 dB, except
stereo samples and volumes over 2.0.

| Scenario (mono 16-bit, volume 1.0 unless stated) | Stock L | R | ARI L | R |
| --- | ---: | ---: | ---: | ---: |
| pan 0 | 0.00 | silent | 0.00 | silent |
| pan 0.25 | -2.50 | -12.04 | -2.50 | -12.04 |
| pan 0.5 | -6.02 | -6.02 | -6.02 | -6.02 |
| pan 0.75 | -12.04 | -2.50 | -12.04 | -2.50 |
| pan 1.0 | silent | 0.00 | silent | 0.00 |
| volume 0.5, 0.25, 0.125 (pan 0.5) | -12.04, -18.06, -24.08 | same | same | same |
| volume 2.0 (pan 0.5) | 0.00 | 0.00 | 0.00 | 0.00 |
| volume 4.0 (pan 0.5) | silent | silent | +6.02 | +6.02 |
| volume -1.0 (R) against 1.0 (L) | -6.02, 180 degrees | | -6.02, 180 degrees | |
| N channels allocated, all playing in phase, N = 1..16 | -6.02 | -6.02 | -6.02 | -6.02 |
| N allocated, one playing, N = 1, 2, 4, 8, 16, 32 | -6.02, -12.04, -18.06, -24.08, -30.10, -36.12 | same | same | same |
| M8S (8-bit mono) | -6.02 | -6.02 | -6.02 | -6.02 |
| S16S, L 997 Hz, R 1399 Hz, pan 0 | 0.00 / silent | silent | 0.00 / silent | silent |
| S16S pan 0.5 | **-6.02** | **-6.02** | **0.00** | **0.00** |
| S16S pan 1.0 | silent | 0.00 | silent | 0.00 |
| S8S pan 0.5 | **-6.02** | **-6.02** | **0.00** | **0.00** |
| sample at 11025 Hz into 22050, normal | -6.11 | -6.11 | -6.11 | -6.11 |
| sample at 44100 Hz into 22050, normal | -6.02 | -6.02 | -6.02 | -6.02 |
| sample at 11025 Hz, HiFi | -6.20 | -6.20 | -6.20 | -6.20 |

- **The pan law** is linear: a mono source goes to the left at `vol *
  (1 - pan)` and to the right at `vol * pan`, so the centre is half (-6.02
  dB) each side and the sum of the sides is constant. ARI's is the same.
- **The volume law** is linear, a negative volume inverts the signal
  (the right channel at -1.0 against the left at 1.0 measures 180
  degrees apart, on both), and volumes above 1.0 are honoured: 2.0 is
  +6.02 dB on both. At 4.0 stock plays silence (the program is told
  nothing); ARI plays +12 dB (`ari_ch_gains()` accepts up to 8.0). The
  one difference in this group that could reach a listener, and only for
  a program asking for more than twice full volume.
- **Channel scaling** is `AHI_SCALE_DYNAMIC_SAFE`: each voice is divided
  by the number of channels *allocated* (not the mode's maximum, not the
  number playing), so N channels of the same tone in phase sum to the
  level of one and a single voice of 32 is -30.1 dB below a single voice
  of 1. ARI's `apply_master()` does exactly this, to 0.01 dB.
- **Stereo samples** are where ARI differs: stock applies the same linear
  pan to a stereo sample, each side on its own speaker (left in at
  `(1 - pan)` to the left out, right in at `pan` to the right out, no
  cross-feed), so a stereo sample at the centre pan is -6.02 dB each
  side, like a mono one. ARI treats the pan as a balance and plays a
  stereo sample at the centre at full level on both sides: **6 dB louder
  than stock**, for both S16S and S8S. The fix is in `ari_ch_gains()`:
  drop the `stereo_src` branch and use `l = 4096 - p, r = p` for every
  source type.
- **8-bit samples** are scaled by 256: identical.
- **Frequency ratios** are identical in level and in artefacts. A sample
  at half the mixing rate in the normal (nearest frame) mode holds each
  frame twice on both sides: the fundamental drops 0.09 dB and the image
  at 10029 Hz is at -29.5 dBFS on both. In the HiFi mode both
  interpolate linearly: the fundamental drops 0.18 dB and the image is at
  -46.4 dBFS on both. A sample at twice the mixing rate drops every other
  frame on both, with nothing above the noise floor (-81 dBFS, the Hann
  window's own leakage). ARI's two qualities are stock's two qualities.

### The hooks

| Case | Stock (through `ari.audio`) | ARI |
| --- | --- | --- |
| PlayerFunc at 50 Hz, 2 s | 102 calls; intervals alternate 15 and 25 ms, mean 19.9 ms | 102 calls; 15 and 25 ms, mean 20.0 ms |
| PlayerFunc at 100 Hz, 2 s | **102 calls** (half the rate); the tone is heard at -29.6 dBFS instead of -12.2: the stream starves | 204 calls, in pairs 0.6 to 1.1 ms apart, a pair every 20 ms |
| SoundFunc, a quarter-second loop | 9 calls in 2 s: the start and each repeat; channel 0 | the same, 9 calls |
| one-shot: the hook queues `AHI_NOSOUND` (flags 0) | heard once, 1.0 s; **2 hook calls** (the start, and when `AHI_NOSOUND` took over) | heard once, 1.0 s; **1 call** |
| the hook queues a quarter segment, then `AHI_NOSOUND` | 1.0 s then 0.25 s of the second half; 3 calls | the same sound; 2 calls |
| `AHI_NOSOUND` queued at once from the main task, flags 0 | heard once, 1.0 s; 2 calls | heard once, 1.0 s; 1 call |
| `AHI_PlayA` with a loop segment | first half, then the second half's first quarter looping; 8 calls | the same; 8 calls |
| `AHI_PlayA` one-shot (`AHIP_LoopSound` = `AHI_NOSOUND`) | 1.0 s; 2 calls | 1.0 s; 1 call |
| `AHI_SetSound(offset = half, length = 0)` | second half heard, hook every **1.0 s**: plays the sound's whole length from the offset, reading half a second past its end (here into the freed buffer the test had put after it, which held the same tone) | second half heard, hook every **0.5 s**: offset to the end, then repeats |

- **PlayerFunc timing.** Neither side calls the player at even
  intervals: both tie it to the server's 20 ms quantum. ARI's puller
  calls it for each tick within a block and mixes blocks until the
  stream is above its watermark, so at 100 Hz the calls come in pairs
  0.6 to 1.1 ms apart every 20 ms; the count is right and the stream
  keeps up. Stock AHI through `ari.audio` is called once per server
  wake-up, so at 100 Hz the rate is **halved and the stream starves**:
  this is `ari.audio`'s puller (`mix_pass()` once per `want`), not
  stock AHI, which on `paula.audio` would run the player from a timer
  interrupt at even intervals. It is an `ari.audio` bug: a program with
  `AHIA_PlayerFreq` above the server's quantum rate plays at half speed
  with underruns. The fix is the loop ARI's device has (keep mixing
  passes until a watermark's worth is in the stream).
- **SoundFunc semantics** match for the start of every segment,
  including repeats and segments queued from the hook, and channel
  numbers are right. The one difference: **stock calls the hook once
  more when `AHI_NOSOUND` takes over** at the end of the current
  segment (one-shot via the hook, via the main task, or via
  `AHI_PlayA`); ARI does not. A program that counts hook calls to know
  when a one-shot has ended, or that queues the next sound from that
  last call, hears nothing on ARI. The fix is in `chmix.c`: fire the
  `started` callback when a pending `ARI_CH_NOSOUND` replaces the segment,
  as for any other segment.
- **Length 0** means the sound's whole length on stock even with an
  offset, so it reads past the end of the sample; ARI clamps to the end.
  ARI's reading is the safe one; a program that passed an offset with
  length 0 on stock was already playing memory after its sample.
- The documented rule that `AHISF_IMM` must be set outside the hooks is
  not enforced on either side: a non-immediate `AHI_NOSOUND` from the
  main task waits for the end of the current segment on both.

### The device interface, and programs at the same time

| Scenario | Stock L | R | ARI L | R |
| --- | ---: | ---: | ---: | ---: |
| CMD_WRITE M16S, pan 0 / 0.25 / 0.5 / 0.75 / 1.0 (left side) | -12.04 / -14.54 / -18.06 / -24.08 / silent | | 0.00 / -2.50 / -6.02 / -12.04 / silent | |
| write volume 0.5, 0.25, 2.0 (pan 0.5) | -24.08, -30.10, -12.04 | same | -12.04, -18.06, 0.00 | same |
| write M8S | -18.06 | -18.06 | -6.02 | -6.02 |
| write S16S, S8S (pan 0.5) | -18.06 | -18.06 | 0.00 | 0.00 |
| write at 11025 Hz / 44100 Hz into the unit | -18.15 / -18.06 | same | -6.11 / -6.02 | same |
| write, 3 linked one-second requests | heard 0.00 to 2.96 s, no gap | | 0.00 to 3.00 s, no gap | |
| low-level alone / device writer alone | -6.02 / -18.06 | | -6.02 / -6.02 | |
| 9a low-level 997 + writer 1399 | -6.02 / -18.06 | | -6.02 / -6.02 | |
| 9b two low-level programs | -6.02 / -6.02 | | -6.02 / -6.02 | |
| 9c two writers, two openers of unit 0 | -18.06 / -18.06 | | -6.02 / -6.02 | |
| 9d two writes at once, one opener | -18.06 / -18.06, onsets 0.00 / 0.00 | | -6.02 / -6.02, onsets 0.00 / 0.00 | |
| 9e low-level + two writers | -6.02 / -18.06 / -18.06 | | -6.02 / -6.02 / -6.02 | |
| 9f four writers + two low-level | -18.06 x4, -6.02 x2, all heard throughout | | **four of six streams dropped** from 3.1 s until the others ended |

- **The device unit's gain.** Stock plays a write through the unit's
  mixer, which has the channels of its prefs (`ahiup_Channels`, 4 here,
  AHI's default), so every write is scaled by 1/4: **-12.04 dB** relative
  to the same sample through the low-level interface at one channel, and
  the pan and volume laws, the sample types and the frequency ratios are
  otherwise identical in shape. ARI's opener mixer has `master` 4096
  (1/1), so its writes are 12 dB louder than stock's, and a stereo write
  at the centre 18 dB louder (the stereo pan law again). Stock's rule
  makes four full-scale writes sum to full scale; ARI's lets two clip.
  The fix: scale the opener's `master` by the unit's channel count (4
  until the unit settings exist), i.e. `4096 / channels` as
  `apply_master()` does for an allocation; the stereo fix comes from
  `ari_ch_gains()`.
- **Double buffering** is gapless on both (stock's three linked seconds
  measure 40 ms shorter in total).
- **Together.** On neither side does a source change level when another
  starts or stops: every program keeps the level it has alone, on stock
  and on ARI, through 9a to 9e. Two writes sent back to back from one
  opener start in the same 20 ms window on both. Programs started with
  `Run` are heard 0.2 to 0.5 s apart on both (program loading), ARI's
  about 0.1 s later than stock's.
- **9f on ARI**: six sources at 22050 Hz, each a stream of its own (four
  openers of unit 0, each with its own puller and mixer, plus two
  allocations) on a 68030/50 put the server over its overload budget and
  starved the programs themselves. The capture hears the first four
  tones together until 3.1 s, then only the first writer until 8 s; the
  others come back one at a time as the earlier ones end, and the sixth
  program is first heard at 11 s. `AriCtl LIST` 5 s in shows three
  streams, two of them "dropped" (the server's overload policy; the
  other programs had not got as far as opening theirs). The dropped
  writes were still replied in full: the programs did not know. Stock
  had three streams for the same six sources (the unit is one stream),
  14% mixing time, all six heard throughout. Not a mixer law but a cost
  of the one-stream-per-opener design on a slow machine. The per-unit
  stream of the unit settings (next) would give stock's shape.

### What was changed to match, and what was not

Made after the comparison, each checked by running `scripts/ahicompare`
again (every row then agrees to 0.01 dB but the last case and the
deliberate differences below):

1. `ari_ch_gains()`: the same linear pan for stereo sources as for mono
   (a stereo sample at the centre is -6 dB each side; it was 0 dB).
2. `chmix.c`: the `started` callback also fires when `ARI_CH_NOSOUND` takes
   over at the end of a segment, so a one-shot's SoundFunc is called twice,
   as on stock.
3. `ahi_device.c`: each opener's `master` is 1/4, stock's scaling of a
   write by the channels of its unit (-12 dB; four until the unit
   settings give the number).
4. `ari_audio.c`: the puller mixes passes until the watermark is met. At
   a player rate of 100 Hz it made half the calls and starved the stream
   (a program would have played at half speed); it now makes 207 against
   the device's 204. `scripts/ahiaudiotest v4` still passes (all three
   differentials exact).

Left as ARI has them, with the reason:

- Volumes above 2.0: stock AHI is silent at 4.0 with no error, ARI plays.
  No program should depend on either.
- `AHI_SetSound()` with length 0 and an offset: stock reads past the end
  of the sample (the hook comes every 1.0 s); ARI stops at the end (every
  0.5 s). Reading past a program's sample is not something to copy.
- Six streams on a 68030/50 (four writers and two low-level programs,
  case 9f): the server's overload policy drops streams, and four tones
  were silent until others ended. Stock plays all six because its device
  units are one stream however many programs write. This is the cost of a
  stream per opener, and the server doing what the policy is for; it
  comes back with the unit settings (a unit could merge its openers
  into one stream above some count, at the price of their separate
  gains) and is a lead in `optimisation.md`.

## Success criteria for 1.0

The proposal's, as rewritten for Phase 6, against the evidence. Phase 5's
table (`phase5.md`) stands for the criteria it covered; the Phase 5
items that touch AHI are restated here.

| Criterion | Evidence | Status |
| --- | --- | --- |
| With no AHI installed, two unmodified low-level AHI programs and one native client play at once through a qualified sound-card driver and through Paula, each with its own gain, mute and meter | `ahicompare` 9b and `devtest` (two low-level programs, two streams, each its own level, in `AriCtl LIST` with its own meter); `corpusdev`: each real program alone through the Toccata and through Paula, every one in `AriCtl LIST` under its own name with a signal and no underruns | Shown for our own programs and for each real program alone. **Not met for the real programs at once on the 68060/50**: AmigaAMP, HippoPlayer and a native client together exceed the CPU (78% and 46% alone) and AmigaAMP goes silent. Two real low-level programs together, and real programs together through Paula, were not run |
| With no AHI installed, two programs sharing an AHI unit through the device interface play together, each with its own gain | `devtest`, `ahicompare` 9c and 9d: two openers on a unit are two streams, mixed by the server, each its own gain, exactly | Done for our own programs; the corpus has one device-interface program (AmigaAMP) |
| Under stock AHI with `ari.audio`, the same low-level programs play at once, and two programs sharing a unit play as that unit's single stream | `corpustest`, `ahiaudiotest v4` and `v6` | Done (Phase 4; rerun after this phase's change to `ari.audio`) |
| The latency and CPU targets fixed in Phase 0 are met on the stated machine | Latency through ARI's device 63 to 67 ms low-level and 41 to 70 ms for a unit on the 68060/50 (target 80 ms through `ari.audio`; `ari.audio` 64 to 67). CPU: ARI's device costs 3 to 13 points more than `ari.audio` (AmigaAMP 78%, HippoPlayer 46%, Play16 39%, DeliTracker 46%) | Latency met. CPU: the Phase 5 memory target is still open, and the three real programs at once do not fit; tuning is deferred (`optimisation.md`) |
| The differential against stock AHI passes for the corpus at the fixed threshold | `corpusdev`: Play16, HippoPlayer, DeliTracker with AHI-NotePlayer and AmigaAMP through ARI's own device are identical to stock AHI direct to the Toccata (after two fixes the corpus found); `corpustest` for `ari.audio` | Passes for the four programs. The corpus has no AHI game and no SDL port; the search is recorded above |
| An `audio.device` program can take Paula while the server is idle and the server gets it back; the release control frees Paula on demand | `paulatest` (Phase 2) | Done under emulation |
| The failure cases listed under Testing leave the machine running and the remaining streams playing | `failtest`, `soaktest` (Phase 5); `devfail` for ARI's device: the server quitting under playing programs and between open and write, programs that leave holding an allocation or a unit, no server installed, no `ari.library` | Done under emulation |
| Everything the mixer window can do is done by the test suite through the control library alone | Phase 5 | Done |
| The core passes its tests unchanged on a little-endian 64-bit host | `ctest --preset host` | Done |
| (Phase 6) The installer installs ARI's device with no AHI, asks where AHI is, restores AHI on deinstall and never touches AHI installed over ARI's | `installtest` on `install-030`, every path | Done under emulation |
| (Phase 6) A program can pick a mode with AHI's requester | `reqtest` | Done under emulation |

## Left for Simon

- Real hardware, as in Phase 5, and now with ARI's `ahi.device` in
  place of AHI's on a machine with a card.
- The CPU decision: ARI's device is dearer than `ari.audio`, and the
  heaviest real combination does not fit a 68060/50. What to tune, or
  whether to document a limit, is for the tuning phase (`optimisation.md`
  has the figures and leads).
- An AHI game and an SDL port for the corpus: none found.

## Next

1. Two real low-level programs together, and the real programs through
   Paula together.
2. Tuning (`optimisation.md`), once Simon decides to start it.
