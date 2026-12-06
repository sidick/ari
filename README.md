# ARI, the Audio Routing Interface

A modern audio server for AmigaOS 3.x (68020 or better), compatible with AHI
applications and AHI drivers. The design, scope and release plan are in
[docs/proposal.md](docs/proposal.md).

Status: Phase 3 done under emulation ([docs/phase1.md](docs/phase1.md),
[docs/phase2.md](docs/phase2.md), [docs/phase3.md](docs/phase3.md)), Phase
4 under way ([docs/phase4.md](docs/phase4.md)). The server mixes streams
from `ari.library` clients to Paula (8-bit or calibrated 14-bit), sharing
it with `audio.device` programs; to sound cards through their AHI drivers
(Toccata so far, under Copperline); or to a null or WAV-file output,
several at once. AHI programs play through it with `ari.audio`, each as
its own stream. The API is in [docs/api.md](docs/api.md).

## Layout

| Path | Contents |
| --- | --- |
| `core/` | Portable core (mixer, resampler, rings, conversion): plain C, no OS calls, built for host and m68k |
| `server/` | The server program, `ARI`, and its outputs: Paula, hosted AHI drivers, null and file |
| `include/`, `sfd/` | Public API headers and the library's SFD ([docs/api.md](docs/api.md)) |
| `library/` | `ari.library`, the stream and control API |
| `ahi/` | `ari.audio`, the AHI driver for AHI programs, and its mode file |
| `tools/` | `AriPlay` and `AriCtl`; later the Shell command and mixer window |
| `bench/`, `proto/` | Benchmarks and Phase 0 prototypes |
| `tests/` | Host tests for the core |
| `cmake/`, `scripts/` | Toolchain file and the pinned-toolchain wrapper |

## Building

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
`tools/AriPlay` and `tools/AriCtl`. It needs
a 68020, so under volamos: `volamos --cpu 68030 build/amiga/server/ARI`.
The core tests are built for m68k too; `scripts/amiga-test` runs them under
volamos (`ARI_TEST_CPU=68060` to change CPU).

## Test machines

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

## Trying it

Copy `library/ari.library` to `LIBS:`, then:

```
Run >NIL: ARI
AriPlay sound.wav
AriCtl LIST
AriCtl RELEASE              ; let another program have Paula
AriCtl RESUME
AriCtl QUIT
```

`ARI OUTPUT=file FILE=RAM:out.wav` records to a WAV file instead.
`ARI OUTPUT=ahi:0x000A0003 OUTPUT=paula` plays through a Toccata's
AHI driver (audio mode ID from AHI prefs) as the default output, with
Paula as output 2 (`AriPlay sound.wav OUTPUT=2`). Don't select the same
card in AHI prefs while ARI uses it: whichever takes it first has it.

For AHI programs, copy `ahi/ari.audio` to `DEVS:AHI/` and `ahi/ARI` to
`DEVS:AudioModes/`, then choose an "ARI:" mode in AHI prefs. The 16-bit
modes suit a 68020 or 68030; HiFi costs about 15 points more of the CPU.

## Tests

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
`docs/phase0/licence.md`. Each source file carries the Exhibit A notice.
