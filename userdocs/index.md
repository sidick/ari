# ARI

**An audio server for classic AmigaOS: every program's sound, mixed,
through Paula or a sound card.**

ARI, the Audio Routing Interface, puts one program, the server `ARI`,
in charge of the sound hardware. Other programs send it streams of
sound; the server mixes them and plays the mix through Paula (8-bit, or
calibrated 14-bit), through a sound card by way of the card's own AHI
driver, or into a WAV file, several outputs at once. Each stream has a
gain, a pan position, a mute switch and a peak meter that you can see
and change while it plays, from the Shell with `AriCtl` or in a window
with `AriMixer`.

Programs written for AHI play through ARI unchanged, with no AHI
installed: ARI has an `ahi.device` of its own. Each AHI program becomes
a stream of its own, so two trackers, or a player and a game, can play
at once through one card or through Paula. (Where AHI is kept, an
`ari.audio` driver does the same job from AHI's side.) Programs that use
`audio.device` can still take Paula from ARI at any time, playing or
idle; ARI gets it back when they finish.

This is a pre-release, version 0.9, for testing. Feedback is welcome; see
[Reporting a problem](Troubleshooting-and-FAQ.md#reporting-a-problem)
for what to send.

## What ARI needs

- A 68020 or better. There is no 68000 version.
- AmigaOS 3.0 or later. `AriMixer` needs the ReAction classes, so it
  needs OS 3.2, or OS 3.5 or 3.9; everything else works on 3.0 and 3.1.
- Not AHI. ARI plays AHI programs with its own `ahi.device`. To play
  through a sound card, ARI drives the card through the card's own AHI
  driver in `DEVS:AHI`, which must be installed as for AHI.
- No FPU.
- Little memory: the server is about 100 KB on disk, plus a ring buffer
  for each open stream and, with a 14-bit calibration file, up to 256 KB
  for the calibration tables.

## Where to start

- **New user?** Read [Installation](Installation.md), then
  [Getting Started](Getting-Started.md).
- **AHI programs?** [AHI Programs](AHI-Programs.md) says how to send
  them through ARI and how to switch back.
- **A sound card?** [Outputs](Outputs.md) covers Paula, cards, the null
  and file outputs, and running several at once.
- **Something wrong?** [Troubleshooting and FAQ](Troubleshooting-and-FAQ.md).

## Documentation

| Page | What it covers |
| --- | --- |
| [Installation](Installation.md) | The installer, what goes where, installing by hand, uninstalling |
| [Getting Started](Getting-Started.md) | Play a file, list, set a gain, open the mixer |
| [Outputs](Outputs.md) | Paula 8- and 14-bit, sound cards, null, file, several at once, the default |
| [AHI Programs](AHI-Programs.md) | ARI's own `ahi.device`, `ari.audio` for AHI, the ARI modes, switching, sharing a card |
| [Shell Commands](Shell-Commands.md) | `ARI`, `AriCtl` and `AriPlay` in full, with examples |
| [AriMixer](AriMixer.md) | The mixer window, its menus, tool types and hotkeys |
| [Settings Reference](Settings-Reference.md) | `ENVARC:ARI/Settings` and `Streams`, and what applies live |
| [Sharing Paula](Sharing-Paula.md) | Other programs taking Paula or a card, release and resume, the states |
| [Troubleshooting and FAQ](Troubleshooting-and-FAQ.md) | Messages, states, overload, no sound |
| [Building from Source](Building-from-Source.md) | Host and m68k builds, tests |

Programmers writing for ARI should read the
[Developer Guide](Developer-Guide.md) and the API reference, `docs/api.md`
in the [repository](https://github.com/sidick/ari); both are in the
archive's `Developer` drawer with the headers, SFD and an example client.

## AI-assisted development

Be aware: **ARI was written largely by an AI coding agent** (Anthropic's
Claude, via Claude Code), working under Simon Dick's direction, review
and testing. The portable core is tested on a host against an
independent model of the mixer; the Amiga side is tested under
emulation, with the Toccata as the sound card, and compared against
stock AHI playing the same material. The checks made on real hardware
are listed in each release's notes. The source is open under the MPL,
so you can read it and judge for yourself.

## License

Mozilla Public License 2.0. Copyright 2026 Simon Dick. Source:
[github.com/sidick/ari](https://github.com/sidick/ari). ARI contains no
code from AHI; it uses the AHI headers from the toolchain's SDK and
treats AHI's behaviour as a reference. Third-party AHI drivers are never
redistributed: ARI hosts the ones you have installed.
