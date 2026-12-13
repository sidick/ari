# Proposal: ARI, the Audio Routing Interface: A Modern Audio Server for AmigaOS (AHI- and MHI-compatible)

**Status:** Candidate (Dec 2026), restructured after independent review. Name: ARI (Audio Routing Interface). First release is playback only on AmigaOS 3.x with a 68020 or better; everything else is staged into later releases and designed for from the start
**Feasibility estimate:** About 65% for release 1.0 as scoped here (roughly 16–23 weekends). Later releases are estimated when they are started
**Dependencies:** existing AHI drivers (`DEVS:AHI/*.audio`, AHIsub ABI) as hosted outputs; stock AHI v4 and v6 as compatibility client and oracle; AmigaPorts `m68k-amigaos-gcc` 16.2; Copperline as the test emulator (Toccata board, per-source audio stems, cycle-accuracy goal); AmiBake and AmiPilot for test setups

> **Review, 5 Dec 2026.** An independent read against the AHI v6 source,
> the AAR documents and the Aminet readmes found the previous draft's
> estimate (10–15 weekends) low by about three times for what it described,
> and several technical claims wrong. This version: cuts release 1.0 to
> playback; moves recording, MHI, routing rules, multiple outputs, network,
> plugins and offload into later releases; corrects the AHI driver hosting
> model, the Paula claims, the AAR description and two overstated criticisms
> of AHI; and adds sections the review found missing (scheduling, numbers,
> software that drives Paula directly, client lifetime, installation).

## Summary

An audio server for AmigaOS: one process owning a mixing graph, with a
small stream-oriented native API and a control library. It is not built on
AHI's design, but it keeps AHI's two assets:

- **AHI applications keep working** without AHI installed: ARI ships its
  own `ahi.device`, written from AHI's published interface, which plays
  each program as a stream of the server. Where stock AHI is kept, it
  plays through the server instead by way of an `ari.audio` AHI driver.
- **AHI drivers keep working** through an adapter that hosts an unmodified
  `.audio` driver as one of the server's outputs.

Release 1.0 does playback: several programs at once, native and AHI, each
with its own gain, mute and meter, through Paula or a hosted sound-card
driver. Recording, MHI, routing policy, multiple outputs, network audio,
plugins and offload to other processors follow in later releases; the 1.0
interfaces are shaped so they can be added without breaking clients.

## Name

ARI, the Audio Routing Interface, chosen 6 Dec 2026 to sit alongside AHI
(Audio Hardware Interface) and MHI. Files: `ari.library` (stream and
control API), `ari.audio` (the AHI driver that feeds AHI applications into
the server), the server program `ARI`, prefs under `ENV:ARI/` and
`ENVARC:ARI/`. A search found no `ari.library`, `ari.device` or
`ari.audio` on the Amiga and no competing audio system of that name; a
name-only search of the Aminet index is still to be done, since "ari"
matches inside too many other words for an ordinary search to settle it.
Known other uses, none of them a clash: the retired German car-radio
traffic system, and a telephony software interface. It differs from AHI
by one letter, which signals the lineage and will occasionally be
mistyped.

## Why

- **AHI's low-level API gives one program one mixer.** v6's answer was
  `device.audio`, a driver that plays through another AHI unit (its notes
  say it does not work for applications needing under 20 ms latency), and
  master-volume scaling by opener count as one of several volume modes.
- **Streams are second-class.** The device interface does stream
  (`CMD_WRITE` with linked requests), but with no latency figure, no
  position query and volume shared per unit; low-level streaming needs a
  looping-sample trick. AHI's developer guide itself says AHI is integer
  only and sample based.
- **No graph.** No per-program gain, mute or metering for low-level
  clients, no routing, no capture of one client, no latency a client can
  read.
- **Nobody replaced it.** OS4, MorphOS and AROS all ship AHI v6 (2005) with
  patches.

## Terms

- **Stream:** audio a client sends to the server.
- **Output:** somewhere audio goes (Paula, a hosted AHI driver, a file).
  **Input** (later): somewhere audio comes from.
- **Driver:** code that operates an output or input. **Native** drivers
  use the server's driver interface; **hosted** drivers are AHI or MHI
  drivers run through an adapter.
- **Plugin** (later): a processing step in the graph (effect, decoder,
  generator).
- **Module:** any separately loaded driver or plugin.

## Releases at a glance

| Release | Contents |
| --- | --- |
| 1.0 | Core mixer, native stream API, control library, Paula driver (mixed 8-bit and 14-bit), AHI-driver adapter for two or three qualified drivers (playback), ARI's own `ahi.device` (playback), `ari.audio` for use under stock AHI, null and file-writer outputs, Shell command, minimal mixer window, text prefs |
| 1.1 | Recording: inputs, capture streams, monitoring, record through hosted drivers and through `ari.audio` |
| 1.2 | MHI: adapter for hardware decoders, MHI driver library that plays through the server, software decoders as separately distributed plugins |
| 1.3 | Routing policy: requirements and best-match, device requester, per-application rules, roles, ducking, ARexx port, full prefs program |
| 1.4 | Limiter, channel mapping, crossfeed; public plugin interface and SDK; the full declining framework |
| 1.5 | Several outputs per bus, drift correction, network output and input, loopback |
| Later, each its own decision | Paula direct and hardware-voice modes; `AUDIO:` handler; offloaded decoders (PPC, AAR); Intel HDA driver for x86ume; AROS port; performance guide with first-run calibration |
| Notes only | Offloading the mixer; offloaded effects over AAR |

The order after 1.1 is a proposal and can change with demand.

## Architecture

```
 native clients     AHI applications      AHI applications
      │                   │                     │
      │            ARI's ahi.device     stock ahi.device (v4 or v6)
      │            (one stream per              │
      │             program)               ari.audio   (one stream per
      │                   │                     │       AHI allocation)
      └───────────────────┼─────────────────────┘
                          ▼
   ┌───────────────────────────────┐      control library
   │ server task: streams → bus →  │◄──── (Shell command, mixer,
   │ master, gain/mute/meter,      │       prefs; later ARexx)
   │ resample, overload policy     │
   └──────────────┬────────────────┘
                  ▼   mixed ahead into a ring per output
        ┌─────────┼──────────────┬───────────┐
     Paula     AHI-driver      null       file
     driver    adapter                    writer
               (hosted .audio)
 later: inputs, MHI, plugins, more outputs per bus, network
```

- **Portable core, platform shell.** Graph, mixer, resampler, rings and
  format conversion are plain C with no OS calls; allocation, locking,
  time and signalling come through an ops table. The core builds and is
  tested on a host.
- **Streams.** A client opens a stream with a format and rate and writes
  ahead into a ring the server owns; it is signalled when the ring falls
  below a watermark. 1.0 accepts 8- and 16-bit integer, mono and stereo;
  32-bit integer, float and more channels are reserved in the API.
- **One master rate per output.** Streams are converted and resampled to
  the rate of the output they play on. (Several outputs at different rates
  is the 1.5 work.)
- **Mixer.** 32-bit accumulators with headroom, so one client never
  changes another's volume; clipping at the master in 1.0, a limiter
  later. Integer only on 68k. Inner loops sit behind an ops table; the
  arithmetic is kept to 16×16→32 and 32×32→32 multiplies, because the
  68060 does not implement the 64-bit forms.
- **Mixing happens in the server task, ahead of time.** Each output has a
  ring of already-mixed audio. Whatever the driver does at interrupt time
  is a short copy out of that ring.

## Release 1.0 in detail

### Paula driver (native)

- **Modes:** mixed 8-bit stereo and mixed 14-bit stereo (all four
  channels, with the calibration table AHI users already have, read from
  the same place when present).
- **Rates.** Paula's limit is about 28 kHz in 15 kHz screen modes and
  higher only in 31 kHz modes, and rates are quantised by the period
  register (22050 Hz is really about 22030 Hz). The driver reports the
  true rate and the clock uses it. 44.1 kHz material is always resampled
  for Paula on a stock display.
- **Conversion.** 16-bit to 8-bit by truncation or dither, chosen in
  prefs.
- **Ring.** The output stage writes straight into a ring in chip RAM and
  the audio interrupt only reloads Paula's pointers (a fast-RAM ring with
  an interrupt-time copy cost about 2% of a 68030/50 in Phase 0). Default
  10 ms blocks with 2 ahead, about 35 ms end to end; blocks ahead is a
  prefs setting, since ring depth is the only defence against long
  `Forbid()`s (`docs/phase0/paula-ring.md`).
- **Channels.** 0 and 3 are left, 1 and 2 right (Copperline and
  `audio.device`'s allocation masks; to check on real hardware); 14-bit
  uses 0/1 coarse and 3/2 fine.
- **AHI's own `paula.audio` is the oracle** and the fallback: it can be
  hosted through the adapter if the native driver misbehaves.

### Software that uses Paula without asking

Games, demos, WHDLoad installs, trackers and most module replayers write
to Paula's registers directly. The server cannot detect them.

- The server allocates channels through `audio.device` at a low
  precedence and releases them after a hold time with no streams playing,
  so well-behaved `audio.device` programs can get them. Proposed
  precedence −90, a prefs setting (Phase 0 probed at −50; the model does
  not depend on the value). Confirmed in Phase 0
  (`docs/phase0/audio-device.md`): an `ADCMD_LOCK` is always outstanding and its reply means
  "stop now"; a thief stays blocked, even with `ADIOF_NOWAIT`, until the
  server frees, so the server stops DMA and frees within one quantum;
  re-acquisition reallocates with the same key and waits.
- A user-visible **release Paula now** control (mixer button, Shell
  command, hotkey) frees the hardware immediately and keeps it free until
  re-enabled.
- Documentation states plainly that while the server is playing through
  Paula, a program that takes Paula directly will collide with it, as it
  would with AHI.

### AHI-driver adapter (hosted outputs, playback)

How AHI drivers behave, from the v6 source, and what the adapter does
about it:

- **The driver pulls, often from an interrupt.** The host fills in mixer,
  player and timer hooks in the driver's control structure; the driver
  calls them when it wants a buffer, in whatever context it runs in, and
  v4-era drivers expect every register preserved. So the adapter's mixer
  hook is a short interrupt-safe copy from the output's pre-mixed ring,
  with a register-preserving entry. The block size comes from the
  driver/host handshake, not from the server. This costs about one driver
  period of extra latency.
- **Only software-mixing modes can be hosted.** A mode is hostable when
  the driver's allocation call reports that the host mixes. Modes where
  the card mixes voices in hardware expect a different call pattern and
  are listed as unsupported.
- **Mode files.** The driver is given the tag list of an audio mode from
  `DEVS:AudioModes`. The adapter reads those files itself; a mode ID alone
  is not enough.
- **One task per driver instance.** All calls for one allocation are made
  from one dedicated server-side task, because drivers allocate signals in
  the calling task.
- **No position or latency call exists in the driver interface.** For a
  hosted output the server estimates position from the timing of hook
  calls. The control library marks such an output's latency as estimated.
- **Per-driver qualification.** Each driver is audited and tested before
  it is listed as supported: its support libraries (`toccata.library` and
  the like), whether it calls back into `ahi.device` with its control
  structure, its timer behaviour. 1.0 ships with two or three qualified
  drivers: Toccata (testable under Copperline) and one or two chosen by
  what real hardware is to hand. Others are added one at a time.
- **Several hosted drivers at once.** Each hosted driver instance is its
  own output with its own task, mode, rate and pre-mixed ring, so any
  number can be active together, alongside Paula and the virtual outputs.
  In 1.0 each stream plays on one output: the default, or one chosen per
  stream in the mixer or through the control library, so one program can
  play on Paula while another plays on a sound card. Sending one stream
  to several outputs is the 1.5 work, and automatic choice by rule is
  1.3. Each active output is mixed separately and costs CPU accordingly.
  Two cards of the same type depend on that driver supporting more than
  one board.
- **Exclusivity.** A card the server is driving must not also be selected
  in AHI prefs, and the server must never host `device.audio` or
  `ari.audio` (a loop). The adapter refuses both by name.

### `ahi.device` (AHI applications without AHI)

ARI's own `ahi.device`, installed as `DEVS:ahi.device` in place of
AHI's. It is the normal way AHI programs play in 1.0; a user does not
need AHI. Decided after Phase 5: `ari.audio` alone would have made
every user of AHI software install and configure AHI first.

- **Written from the published interface.** AHI's device is LGPL
  (`docs/phase0/licence.md`), so this one is written from the developer
  archive's autodocs and the SDK's headers, and from how stock AHI
  behaves in tests. AHI's device source is not used for it.
- **The API of AHI version 4,** which is what nearly all 68k software is
  written to; version 6 additions are added where a program in the
  corpus needs one. Playback only in 1.0: the recording calls and
  `CMD_READ` fail cleanly and no mode reports recording, until 1.1.
- **Low-level interface (`AHI_AllocAudio` and the rest).** One server
  stream per allocation, so each tracker, game or SDL port has its own
  gain, mute and meter, and they play at once. The channels of one
  allocation (sounds, per-channel volume, pan and frequency, the sound
  and player callbacks) are mixed by a channel mixer of ARI's own, in a
  task per allocation on the client's side, which calls the player
  callback at the rate the program asked for and writes the result into
  the stream's ring. The channel mixer is portable C in `core/`, tested
  on the host, integer only.
- **Device interface (units 0 to 3, `CMD_WRITE`).** One server stream
  per opener, so programs sharing a unit are mixed by the server and
  each has its own gain, which stock AHI cannot do. Each unit plays on
  an output chosen in ARI's settings.
- **Audio modes.** Programs pick a mode by ID: from
  `AHI_BestAudioID()`, from the requester, or from an ID saved in their
  own settings under stock AHI. ARI's device lists modes of its own, each
  naming a server output (and the default output); an ID it does not
  know, such as one saved for a card's stock mode, plays on the default
  output and never fails for that reason. `AHI_GetAudioAttrs()` answers
  from the output's rate and format.
- **The mode requester** (`AHI_AudioRequest()`) is ARI's own, in
  GadTools so it runs on 3.0, listing the same modes.
- **Effects.** Master volume and channel information in 1.0. Echo and
  the output-buffer effect are decided in the phase by what the corpus
  uses.
- **Latency and CPU.** One mixer and one ring fewer than stock AHI over
  `ari.audio`. The channel mixer's cost per voice is measured against
  AHI 4.18's (`docs/phase0/ahi-mixer-cost.md`) and the latency against
  the targets.
- **AHI's own settings are not used.** `ENV:Sys/ahi.prefs` is ignored
  and AHI's prefs program does not apply; units and outputs are set in
  ARI's settings and AriMixer.
- **Hosted drivers.** The adapter is already the drivers' host. A
  driver that opens `ahi.device` itself now reaches ARI's; that is part
  of each driver's qualification.

### `ari.audio` (stock AHI on top)

For a system that keeps stock AHI, by choice or because something
needs it. Built first (Phase 4), and the differential tests against
stock AHI run through it.

- **One stream per AHI allocation.** AHI calls the driver's allocation
  once for each device unit in use and once for each program using the
  low-level API, and a driver may accept several at once (`device.audio`
  does). So each low-level AHI program (tracker, game, SDL port) becomes
  its own server stream with its own gain, mute and meter, and such
  programs stop being mutually exclusive. Only programs sharing a unit
  through the device interface are merged into that unit's stream.
- **How it runs.** One puller task per allocation calls AHI's player and
  mixer hooks at the rate the client asked for and writes the result into
  the stream's ring. AHI's own mixer runs once per low-level client, on
  the 68k.
- **Latency.** AHI's mixer, the stream ring, the server's mix and the
  output's buffering are in series. Trackers and games may notice. The
  figure is measured against the targets below; `device.audio`'s 20 ms
  limitation shows the class of problem.
- **Stream names** come from the task that made the allocation; for
  device units that is not the application, so units are labelled
  "AHI unit 0" and so on.
- **Both AHI generations.** The driver works with a v4 host (raw timer
  function pointers) and a v6 host (hooks).
- **AHI prefs** hides only hardware ID `0x03` (`device.audio`) and
  non-realtime modes from the unit lists (`docs/phase0/ahi-prefs.md`).
  `ari.audio` uses a hardware ID free in both the upstream and AROS
  registries (`0x48` or above, re-checked when chosen, and registered in
  both), reports realtime, opens without the server running, and has
  `lib_Version` 4 so AHI 4 accepts it.
- **HiFi and non-HiFi modes.** AHI 4.18's mixer costs about 5.4% of a
  68030/50 per voice in its normal mode and 15.6% in HiFi
  (`docs/phase0/ahi-mixer-cost.md`), so `ari.audio` offers both under
  separate mode IDs and non-HiFi is the default on 68020/68030.
- **Licence:** AHI's driver licence statement allows drivers under any
  licence.

### Control library, tools and prefs

- **One shared library, `ari.library`, is the control surface:** enumerate outputs,
  streams and modules; read and set gain, mute and routing by tag; read
  meters; register a message port or signal for change notification.
  Nothing is GUI-only.
- **Clients of it in 1.0:** a Shell command (list, set, release Paula)
  and a minimal mixer window.
- **Prefs:** a text file under `ENV:ARI/` (read live through
  notification) and `ENVARC:ARI/`: the default output, each output's rate, format and buffer
  size, saved per-stream gain by name.
- **Module state report:** each driver is listed as active, failed to
  load, or refused with a reason. This is the 1.0 subset of the declining
  framework described later.

### Scheduling, buffers and targets

Proposed starting values; Phase 0 confirms or replaces them, and they are
written down before any benchmark is run so that Phase 0 can fail.

| Item | Proposed value |
| --- | --- |
| Server mix task priority | Above ordinary programs, below `input.device` (20), so a heavy mix cannot freeze the pointer |
| Puller and driver-instance tasks | Same band as the mix task |
| Mix quantum | 10–20 ms of audio per pass, with a ceiling on time spent per pass |
| Output latency, native stream to Paula or hosted card, 68030/50 | 40 ms or less |
| Output latency, AHI program through `ari.audio`, 68030/50 | 80 ms or less |
| Stop condition | A 68030/50 cannot mix two 16-bit stereo streams to 22 kHz stereo using under half the CPU: raise the supported minimum or redesign before going on |
| Memory | Budget for server plus library set in Phase 0 |

- **Overload.** The server times each mix pass. When passes overrun it
  degrades in a fixed order (lower resampling quality, then drop the
  lowest-priority streams) and the mixer shows that it has.
- **Other software disabling multitasking** for long periods will cause
  dropouts; the output ring depth is the only defence and is a prefs
  setting. AHI's Paula driver mixes from an interrupt and rides out more
  than ARI's task does (`docs/optimisation.md`, "Forbid() tolerance").

### Client and server lifetime

AmigaOS has no resource tracking, so the rules are explicit:

- The server allocates and owns every ring. A client holds a handle, never
  the memory's ownership.
- The server notices a client that has gone (its task no longer exists)
  on a periodic check and closes its streams. A client that crashes inside
  a ring write can still corrupt that ring, as on any Amiga.
- The server cannot be unloaded while streams are open. Upgrading means
  stopping clients first; restart without reboot is a goal, not a 1.0
  promise.
- The ring layout is part of the binary interface from 1.0 and carries a
  version field.

### Installation and coexistence

- The installer adds the server, the libraries and ARI's `ahi.device`.
  A machine has one `DEVS:ahi.device`: where stock AHI is found, the
  installer asks whether to replace it (the stock file is kept under
  another name and restored on uninstall) or to keep it.
- Where stock AHI is kept, the installer adds `ari.audio` and its mode
  file instead and does not change AHI prefs. The user selects the
  `ari.audio` modes in AHI prefs for the units they want routed through
  the server, and can switch back the same way.
- The server is started from the startup sequence (before the first AHI
  open) or on demand when the library is first opened. If `ari.audio`
  is selected and the server cannot start, the allocation fails cleanly
  and AHI reports it.
- Uninstall removes the same files; AHI works as before once its units
  point at real drivers again.

### API and versioning

Written in Phase 1: [api.md](api.md) is the reference, with the SFD
(`sfd/ari_lib.sfd`), the headers and the list of what is frozen at 1.0.
The rules it follows, as proposed: tag-based
calls, `struct Hook` for any callback, `IPTR`-sized tag data, a version in
every structure, and a statement of what is frozen at 1.0. Tags and
attributes for inputs, compressed streams, requirements, roles and
plugins are reserved now even though 1.0 ignores them.

## Designed for, built later

Each of these is recorded so 1.0 does not block it. None is in the 1.0
estimate.

### Recording (1.1)

- Each card input is a source with source selection, gain and monitor
  volume. For hosted drivers these come from the driver's attributes
  (`AHIDB_Inputs`, `AHIDB_Record`, `AHIDB_FullDuplex`, gain and monitor
  ranges) read with the mode's tag list; recording is started with
  `AHISF_RECORD`, data arrives through `ahiac_SamplerFunc` (again possibly
  in interrupt context), and input, gain and monitor are set through
  `AHIsub_HardwareControl`. Play and record share one allocation and one
  rate.
- Capture streams with fan-out: several clients read one source. AHI
  already allows several device-interface readers on one unit; what this
  adds is sharing between low-level clients and across units.
- Every output and bus is also a source ("record what you hear").
- Half-duplex cards, hardware and software monitoring, and timestamps on
  capture buffers for overdubbing.
- Paula has no converter of its own, but AHI's `paula.audio` supports
  parallel-port samplers in its 8-bit modes, so hosting it gives sampler
  input without a new driver.
- AHI recording through `ari.audio`.
- Test note: Copperline's Toccata record path was unfinished when last
  checked; 1.1 depends on it or on real hardware.

### MHI and decoders (1.2)

- There is no central MHI library: each MHI driver is a library in
  `LIBS:MHI/` and the user picks one in their player. The server adds one
  more file there that decodes in software, with a plugin, and plays
  through the server as an ordinary stream. Players query drivers
  without allocating (`MHIQuery` takes no handle), so this library must
  open and answer queries when the server is not running.
- Hardware MHI decoders become compressed-only outputs for native clients:
  MHI returns no decoded PCM (a driver decodes and plays itself), so the
  server cannot mix their output (`docs/phase0/mhi-sdk.md`).
  `MHIAllocDecoder` is the hardware claim: on a single-handle driver the
  second allocation fails, whether the server or a player made the first.
  Arbitration is designed from that.
- MHI 1.2 extends beyond MPEG audio (`MHIQ_CAPABILITIES` lists MIME
  types); ARI's driver advertises what its installed plugins decode, which
  may be nothing.
- Decoders are plugins and are distributed separately (see Licence).

### Routing policy (1.3)

- Applications state requirements, in the manner of `BestModeID()` and
  the screen-mode requester: hard requirements exclude outputs, quality
  preferences rank them; a best-match call and a requester take the same
  tags.
- Which output a stream gets: among outputs meeting its hard requirements,
  the first of a saved per-application rule, the application's preferred
  output, the default for its role (music, game/effects, notification,
  speech), then the system default, which is an ordered list.
- Ducking by role. ARexx port. Full prefs program.
- Application identity is a name tag, with the task name as an unreliable
  fallback. Output identity across reboots (driver, mode, unit) is defined
  here.

### Processing, plugins and declining (1.4)

- Limiter on each master, channel mapping, Paula crossfeed.
- Plugin interface: effects, decoders, generators; block-based and
  asynchronous; declared latency and formats; parameters by tag; measured
  cost with optional plugins bypassed under overload.
- Declining framework: every module registers and always appears in the
  list; it may then fail to open, offer nothing, offer less, or withdraw
  later, all treated alike. Probe before open with no side effects;
  interface version in the first call; no retry loops; fallback by
  declared function and priority; blocklist and allowlist; a record of the
  module being probed so one that crashes is skipped next start.

### Several outputs and network (1.5)

- A bus feeds more than one output; each extra output has its own clock
  and a slowly adapting resampler, plus a per-output delay.
- Network output and input as drivers, uncompressed PCM over RTP or TCP
  first: 176,400 bytes/s, about 1.4 Mbit/s, for 16-bit 44.1 kHz stereo,
  which is a real CPU cost through a 68k TCP stack on a slow network
  card. Network input is off by default, bound to a chosen address, with
  an allowlist, packet validation and a jitter buffer.

### Low-end Paula modes

- Direct mode (one stream, Paula's rate follows the stream, no mixing) and
  hardware voices (streams on separate Paula channels). Honest limits:
  they apply to 8-bit material at 28 kHz or below, or with a cheap
  16-to-8 conversion; a mono stream on one channel plays from one speaker;
  stereo pairs must be started sample-locked; volume has 65 steps; and
  switching between direct, voice and mixed modes when a stream arrives
  must be designed not to glitch.
- The supported minimum is a **68020 with AmigaOS 3.0**, a stock A1200
  being the floor. A 68000 or 2.x build is not a goal of ARI: someone else
  is updating AHI, and a 68000 server would pair with AHI 4, so the 68000
  is left to them. This is a decision (Dec 2026): code may use 68020
  instructions freely (32-bit multiply and divide, bit fields, unaligned
  access, scaled indexing), kept to what the 68060 also has (no 64-bit
  multiply or divide, as the mixer already keeps to). CPU-specific code
  still sits behind the ops tables, so that 68030 and 68060 variants can
  be chosen at run time.

### Offload to other processors

Decoders are the candidates; they are heavy and tolerate delay.

- **PPC through `powerpc.library` (WarpOS).** On real PPC cards each
  switch between 68k and PPC is expensive: a published measurement gives
  about 0.75 ms per round trip on a 603e/175 with a 68040/25. So blocks
  must be large and crossings few. Simon's information is that PiStorm
  will gain `powerpc.library`-compatible PPC support on a separate ARM
  core with very low call cost; that is an assumption until released, and
  nothing is scheduled on it.
- **ARM through AAR** (BlitterStudio, MIT, 0.x; ZZ9000 reference). From
  its documents: replies from the ARM side are noticed by a vertical-blank
  poll, up to about 20 ms late on the reference platform, which is fine
  for decoders and rules out effects; AAR has built-in MP3, FLAC and
  Vorbis decode sessions, so a decoder plugin is a thin wrapper; its PCM
  is little-endian and the 68k reads it from uncached shared memory. An
  AAR app that plays sound on AAR's standard route does so through AHI,
  and so arrives at the server as an ordinary AHI client. An AAR runner
  on PiStorm is not guaranteed.

### Other later items

- **`AUDIO:` handler** as a library client, compatible with AHI's
  argument syntax (a reimplementation; AHI's is GPL). While stock AHI is
  installed its own handler already plays through the server; a system
  with ARI's `ahi.device` alone has no `AUDIO:` until this is done.
- **Performance guide:** per CPU class, how many streams and what each
  feature costs, reproduced by the tests each release; first-run timing
  to pick defaults.

## Non-goal: MIDI

MIDI stays with CAMD, which is already a shared multi-client system with
its own drivers. The server's part is a clock and latency query a
sequencer can use. Note that for hosted AHI outputs that figure is an
estimate.

## Portability

| Platform | Position |
| --- | --- |
| AROS | Second target, after the 68k releases settle. Same AHI v6 base. The portable core is kept endian-neutral and 64-bit clean and is tested that way on a host; running under AROS 68k checks neither property and is not counted as port testing |
| x86ume | A 3.x configuration, not a port: the guest is 68k AmigaOS. No Paula, so it needs a PCI audio driver written against x86ume's `pcie.library` (Intel HDA first), which is a separate later project. Until then the server runs there with the null and file outputs |
| MorphOS, OS4 | Kept possible, not planned. `ahi.device` is a system component there; the form that could be installed without replacing anything is the server under stock AHI |

Decisions that keep ports open: portable C core with an ops table;
endian-neutral and 64-bit clean; SFD-defined tag API with `struct Hook`;
no `Forbid()`/`Disable()` as the locking model (single-writer,
single-reader rings with atomic indices, an ops-table lock elsewhere);
mixing never in interrupt context; adapters as per-platform shells; no
Paula or chip-RAM assumption outside the Paula driver; the server runs
with no output present.

## Toolchain

- **Compiler:** AmigaPorts `m68k-amigaos-gcc` 16.2, the final release
  when it ships and release candidates until then; the tag in use is
  pinned, and the mixer golden vectors are re-run on every bump.
- **Default build `-m68020-60`.** GCC documents this as 68020 code tuned
  to avoid the integer instructions the 68060 lacks, but it still uses
  FPU instructions unless told otherwise, and hard float is the upstream
  default for 68020 and above. AmigaPorts 16.2-rc27 defaults to soft
  float (checked in Phase 0); the build still passes `-msoft-float`
  explicitly and is checked for stray FPU instructions.
- **FPU:** never required. Uses, all later: software decoding, accepting
  float streams, and FPU inner loops where a given CPU measures faster.
- **No 68000 build.** The minimum is the 68020, so the build is `-m68020-60` throughout and hand-written code may use 68020 instructions.

## Licence and repositories

- **Main repository, MPL-2.0** (file-level copyleft, without Exhibit B;
  chosen in Phase 0, see `docs/phase0/licence.md`): core, server,
  libraries, native drivers, the AHI-driver
  adapter, `ahi.device`, `ari.audio`, tools. AHI's headers are used for
  structure definitions, from the toolchain's SDK and never copied into
  the repository; AHI source is a behavioural reference only, and not
  that for ARI's `ahi.device`, which is written from the autodocs and
  from tests against stock AHI.
- **Separate repository and separate archive for GPL and LGPL plugins.**
  Plugins are shared libraries opened at run time through their own jump
  tables, not link libraries, so copyleft decoder code (the fixed-point
  MP3 decoders usable without an FPU are mostly GPL or LGPL) lives and
  ships apart from the MPL core, each under its own licence. Users
  install the plugin archive if they want those formats. (This is the
  project's working position, not legal advice.)
- Third-party AHI drivers and their support libraries are never
  redistributed; the adapter uses what the user has installed.
- MHI SDK: BSD-3-Clause-style terms, compatible with MPL-2.0; anything
  built from its headers or the MAS driver source reproduces the authors'
  notice in the release documentation (`docs/phase0/mhi-sdk.md`).

## Testing

- **Host:** core unit tests, mixer golden vectors, resampler
  measurements, fuzzed ring and conversion paths, on big- and
  little-endian and 32- and 64-bit builds.
- **Copperline** is the gate: deterministic runs and audio stems make
  playback tests byte comparisons, and its timing makes latency and
  CPU-load results repeatable. Its 68030 and 68060 timing accuracy is
  checked before benchmark numbers are trusted, and the key numbers are
  repeated once on real hardware.
- **Paula driver:** against Paula's per-channel stems and against AHI's
  `paula.audio` playing the same material; allocation, hold-time release,
  theft and return; the release-Paula control.
- **Adapter:** Toccata under Copperline; each further qualified driver on
  real hardware.
- **Differential for `ahi.device` and `ari.audio`:** the same AHI test
  programs through stock AHI direct to a driver, through ARI's
  `ahi.device`, and through stock AHI over `ari.audio`, all to the same
  driver. Method: captures aligned by cross-correlation, compared by
  error energy against a threshold fixed in Phase 0.
- **Application corpus** via AmiBake and AmiPilot, on a machine with no
  AHI installed and on one with stock AHI, using programs in their AHI
  output modes: AmigaAMP, DeliTracker and HippoPlayer with AHI
  output selected, an AHI game, an SDL port, two at once, plus a native
  client.
- **Failure cases:** client exit without close, driver that fails to
  load, hosted mode that is not hostable, overload on a slow CPU setting,
  `ari.audio` selected with the server not running, long soak.
- **Real hardware before release:** a stock A1200 and one accelerated
  machine with a qualified sound card.

## Phases for release 1.0

**Phase 0 (gate, 2–3 weekends).** Write the targets table down first.
Prototype the mixer inner loops and a Paula ring; benchmark on 68030/50
and 68060 settings; measure AHI's own mixer cost per low-level client;
apply the stop condition. Confirm the `audio.device` allocation and theft
model, Copperline's timing for those CPUs, and that AHI prefs lists
`ari.audio` modes. Prior-art sweep (Aminet, AROS tree, MorphOS SDK).
Licence choice.

**Phase 1 (4–6 weekends).** Portable core on the host; API and ring
definitions as SFD and headers; server task; control library with
enumerate, set and notify; null and file-writer outputs; play tool.

**Phase 2 (2–3 weekends).** Paula driver: mixed 8-bit and 14-bit, true
rates, `audio.device` allocation, hold-time release, release control.

**Phase 3 (3–4 weekends).** AHI-driver adapter: mode-file reader,
dedicated task per instance, interrupt-safe copy hook, estimated
position; Toccata qualified under Copperline, then one or two real cards.

**Phase 4 (3–4 weekends).** `ari.audio` with several allocations at
once, v4 and v6 hosts; differential harness; application corpus.

**Phase 5 (2–3 weekends).** Shell command, minimal mixer window, prefs
file handling, module state report, installer, user and developer
documentation with an example client, release archive.

**Phase 6 (6–9 weekends).** ARI's `ahi.device`: the channel mixer in the
core; the device and its low-level interface, one stream per
allocation; device units, one stream per opener; modes and the
requester; unit settings; the installer's replace-or-keep choice; the
differential and the corpus on a machine with no AHI. Then the Aminet
release.

Total: about 22–32 weekends.

## Risks

- **CPU budget on a 68030,** including a channel mixer running once per
  low-level client in front of the server's (ARI's, or AHI's under
  stock AHI). Phase 0 has a stop condition.
- **Latency through stock AHI, `ari.audio`, the server and a hosted
  driver.** Four buffering stages; trackers and games are the sensitive
  cases. ARI's `ahi.device` has one stage fewer.
- **Compatibility of ARI's `ahi.device`.** AHI software depends on
  behaviour the autodocs do not spell out (callback timing and context,
  saved mode IDs, version checks). It is found one program at a time,
  against stock AHI in the differential and the corpus.
- **Hosted drivers are individually unpredictable.** Hence qualification
  one at a time and a short supported list at 1.0.
- **Paula collisions** with software that never asks. Mitigated by
  policy and a manual control, not solved.
- **No memory protection.** A misbehaving client or driver can take the
  server down, and with it all sound.
- **Adoption.** The value at 1.0 is existing AHI software behaving
  better; the native API needs documentation and an example to be used at
  all.
- **Scope returning.** The later-release list is long. Each release gets
  its own estimate and is not started until the previous one has shipped.

## Success criteria for release 1.0

- With no AHI installed, two unmodified low-level AHI programs and one
  native client play at once through a qualified sound-card driver and
  through Paula, each with its own gain, mute and meter.
- With no AHI installed, two programs sharing an AHI unit through the
  device interface play together, each with its own gain.
- Under stock AHI with `ari.audio`, the same low-level programs play at
  once, and two programs sharing a unit play as that unit's single
  stream.
- The latency and CPU targets fixed in Phase 0 are met on the stated
  machine.
- The differential against stock AHI passes for the corpus at the fixed
  threshold.
- An `audio.device` program can take Paula while the server is idle and
  the server gets it back; the release control frees Paula on demand.
- The failure cases listed under Testing leave the machine running and
  the remaining streams playing.
- Everything the mixer window can do is done by the test suite through
  the control library alone.
- The core passes its tests unchanged on a little-endian 64-bit host.

## Open items

Phase 0 closed the Aminet name search, the `audio.device` model, the
AHIsub autodoc and the soft-float default (`docs/phase0/verdict.md`).
The MHI SDK's contents and licence were read just after the verdict
(`docs/phase0/mhi-sdk.md`).

- PiStorm PPC support: unreleased; details are Simon's information.
