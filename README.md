# ARI, the Audio Routing Interface

**An audio server for classic AmigaOS: every program's sound, mixed, through
Paula or a sound card.**

ARI puts one program in charge of the sound hardware and lets everything
else send it streams. It mixes them and plays the result through Paula
(8-bit, or calibrated 14-bit), through a sound card by way of its own AHI
driver, or into a WAV file, several outputs at once. Each program is its own
stream with a volume, pan, mute and peak meter you can change while it plays.

- **AHI programs just work, with no AHI installed.** ARI has an `ahi.device`
  of its own. Two trackers, or a player and a game, can play at once through
  one card or through Paula. Where you keep AHI, ARI's `ari.audio` driver
  does the same from AHI's side.
- **Paula is shared.** Programs that use `audio.device` can still take Paula
  from ARI at any time; ARI gets it back when they finish.
- **A mixer.** `AriMixer` is a ReAction window with a strip per stream; `AriCtl`
  does the same from the Shell.
- **A native API** (`ari.library`) with an example client, for programs that
  want to play without AHI.

Needs a 68020 or better and AmigaOS 3.0 or later (the mixer window needs 3.2,
or 3.5/3.9 with ReAction). No FPU, and about 100 KB for the server.

## Status

**Version 0.9, a pre-release for testing.** It has been tested a great deal
under emulation (Copperline), including real AHI programs, but only lightly on
real hardware so far. Feedback on real machines is exactly what 1.0 is
waiting for; see [Reporting a problem](https://sidick.github.io/ari/latest/Troubleshooting-and-FAQ/#reporting-a-problem)
for what to send.

## Get it

- **Releases:** [github.com/sidick/ari/releases](https://github.com/sidick/ari/releases).
  Extract `ARI.lha` and run the `Install-ARI` icon; `Deinstall-ARI` removes it.
- **Nightly build:** [ARI.lha](https://github.com/sidick/ari/releases/download/nightly/ARI.lha)
  from the latest commit. It is built and host-tested but not run on an Amiga
  first, so it may be broken.

## Try it

```
AriPlay sound.wav           ; starts the server if it is not running
AriCtl LIST                 ; every output and stream, with gains
AriCtl RELEASE              ; let another program have Paula
AriCtl RESUME
```

Outputs and other settings live in `ENVARC:ARI/Settings`, or on ARI's command
line. For example `ARI OUTPUT=ahi:0x000A0003 OUTPUT=paula` plays through a
Toccata's AHI driver, with Paula as a second output.

## Documentation

The user guide is at **[sidick.github.io/ari](https://sidick.github.io/ari/)**
and ships as `ARI.guide` in the archive: installing, outputs, AHI programs,
the Shell commands, AriMixer, the settings reference, sharing Paula, and
troubleshooting. The sources are in [`userdocs/`](userdocs/).

For programmers: the [API reference](docs/api.md), the Developer Guide in the
user docs, and `examples/simpleplay.c`. The design and release plan are in
[docs/proposal.md](docs/proposal.md); the phase records (`docs/phase*.md`) and
[docs/optimisation.md](docs/optimisation.md) hold the measurements and open
leads.

## Building from source

The short version is below; the Developer Guide has more.

### Layout

| Path | Contents |
| --- | --- |
| `core/` | Portable core (mixer, resampler, rings, conversion): plain C, no OS calls, built for host and m68k |
| `server/` | The server program, `ARI`, and its outputs: Paula, hosted AHI drivers, null and file |
| `include/`, `sfd/` | Public API headers and the library's SFD ([docs/api.md](docs/api.md)) |
| `library/` | `ari.library`, the stream and control API |
| `ahi/` | `ahi.device`, ARI's own AHI device; `ari.audio`, the AHI driver for AHI programs under real AHI, and its mode file |
| `tools/` | `AriCtl` (the Shell command), `AriPlay` and `AriMixer` (the mixer window) |
| `examples/` | `SimplePlay`, the example native client |
| `userdocs/`, `mkdocs.yml` | The user documentation: the web site and `ARI.guide` |
| `dist/` | The Installer script and the default settings for the release archive |
| `bench/`, `proto/` | Benchmarks and Phase 0 prototypes |
| `tests/` | Host tests for the core |
| `cmake/`, `scripts/` | Toolchain file, the pinned-toolchain wrapper, test and release scripts |

### Building

Needs CMake 3.21 or later, and Ninja for the host build.

Host build and tests of the portable core:

```sh
cmake --preset host
cmake --build --preset host
ctest --preset host
```

Amiga build, in the pinned AmigaPorts `m68k-amigaos-gcc` 16.2 image (needs
Docker; the image is amd64 only, so it runs emulated on Apple silicon):

```sh
scripts/toolchain cmake --preset amiga
scripts/toolchain cmake --build --preset amiga
```

The result is in `build/amiga/`: `server/ARI`, `library/ari.library`,
`tools/AriPlay`, `tools/AriCtl`, `tools/AriMixer`, `ahi/ari.audio` with its
mode file `ahi/ARI`, and `examples/SimplePlay`. It needs
a 68020, so under volamos: `volamos --cpu 68030 build/amiga/server/ARI`.
The core tests are built for m68k too; `scripts/amiga-test` runs them under
volamos (`ARI_TEST_CPU=68060` to change CPU).

### Test machines

`machines/*.toml` are AmiBake manifests for Copperline test machines.
`scripts/machine` builds them with an AmiBake checkout (`AMIBAKE_DIR`,
default `~/src/amibake`, which supplies the recipes, licensed OS media and
cache) and runs a command on them headless, with `build/` mounted as `ARI:`:

```sh
scripts/machine build bench-030
scripts/machine run bench-030 ARI:amiga/bench/mixbench 10
```

Each manifest's boot ends in `C:Execute ARI:run/autorun`, which
`scripts/machine run` writes for each run; output comes back in
`build/run/out.txt`.

`scripts/itest` runs the integration test on one: the server, `AriPlay`
and `AriCtl` together, checked against a transcript and a byte compare of
the recorded output. `scripts/paulatest` tests the Paula output: playback
without gaps, another program taking Paula and giving it back, release
and the hold time. `scripts/ahitest` does the same for a hosted AHI
driver on `machines/toccata-030`, which has a Toccata.
`scripts/ahiaudiotest [v4|v6]` plays AHI programs through `ari.audio` and
directly on the Toccata, under AHI 4.18 or 6.0, and compares the two.
`scripts/lattest` measures output latency. `scripts/corpustest` runs real
AHI programs (Play16, HippoPlayer, DeliTracker, AmigaAMP), fetched from
Aminet, the same two ways.

### Releasing

`scripts/release` builds `build/release/ARI.lha` and its Aminet readme:
the programs, the Installer script (`dist/Install-ARI`, shipped as
`Install-ARI` and `Deinstall-ARI`), icons (`scripts/mkicon.py`),
`ARI.guide` (`scripts/docs2guide.py`, from `userdocs/` in `mkdocs.yml`'s
order) and the developer files. It uploads nothing.
`scripts/installtest` unpacks that archive on a fresh machine
(`machines/install-030`), installs it with the Installer, plays through
the installed files and removes it again. The docs site is built with
`pip install -r scripts/docs-requirements.txt && mkdocs serve`, and
published per release tag by `.github/workflows/docs.yml`.

### Tests

The mixer's golden vectors in `tests/mix_vectors.h` come from an independent
Python model, `tests/gen_vectors.py`; a host test fails if the header is stale.

With a native `m68k-amigaos-gcc` 16.2 on `PATH` the same two `cmake` commands
work without the wrapper. Do not mix the two in one `build/amiga`: the CMake
cache records the container's paths.

The image is pinned by tag and digest in `scripts/toolchain`; set
`ARI_TOOLCHAIN_IMAGE` to try another, and `ARI_DOCKER=podman` to use Podman.

## Licence

Mozilla Public License 2.0, without the "Incompatible With Secondary
Licenses" notice, so it stays compatible with GPL plugins. See `LICENSE` and
`docs/phase0/licence.md`. Each source file carries the Exhibit A notice. ARI
is written from AHI's autodocs and SDK headers; it contains none of AHI's
code.
