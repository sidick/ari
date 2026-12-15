# Building from Source

ARI is plain C: a portable core (the mixer, resampler, rings and format
conversion) with no OS calls, built and tested on the host as well as
for m68k, and an Amiga shell around it (the server, `ari.library`,
`ari.audio` and the tools). The source is at
[github.com/sidick/ari](https://github.com/sidick/ari), under the
Mozilla Public License 2.0.

## What you need

- CMake 3.21 or later, and Ninja for the host build.
- For the Amiga build, Docker (or Podman): the build runs in the pinned
  AmigaPorts `m68k-amigaos-gcc` 16.2 image, so no local Amiga toolchain
  is needed. The image is amd64 only, so it runs emulated on Apple
  silicon. With a native `m68k-amigaos-gcc` 16.2 on your `PATH` the same
  commands work without the wrapper; do not mix the two in one build
  directory.
- Python 3, for the mode file and the mixer's golden vectors.

## Host build and tests

```
cmake --preset host
cmake --build --preset host
ctest --preset host
```

This builds the portable core natively and runs its tests: the mixer
against golden vectors from an independent Python model
(`tests/gen_vectors.py`; a test fails if the header is stale), the
resampler, the rings, the Paula period and calibration tables, the AHI
mode-file parser and the engine.

## Amiga build

```
scripts/toolchain cmake --preset amiga
scripts/toolchain cmake --build --preset amiga
```

The result is in `build/amiga/`: `server/ARI`, `library/ari.library`,
`ahi/ari.audio` and its mode file `ahi/ARI`, `tools/AriCtl`,
`tools/AriPlay` and `tools/AriMixer`, and `examples/SimplePlay`, the
example client from the Developer Guide. Everything is built `-m68020-60
-msoft-float`, integer only. The core tests are built for m68k too;
`scripts/amiga-test` runs them under volamos, an API-level AmigaOS
runtime on the host.

`scripts/release` builds the Aminet archive, `build/release/ARI.lha`,
laid out as the `ARI` drawer you extract.

## Emulator tests

The integration tests run on Copperline, a cycle-exact Amiga emulator,
on machines built by AmiBake from the manifests in `machines/`. They
need an AmiBake checkout with licensed OS media. `scripts/itest` runs
the server, `AriPlay` and `AriCtl` together against a transcript and a
byte compare of the recorded output; `scripts/paulatest` tests the Paula
output, including another program taking Paula and giving it back;
`scripts/ahitest` does the same for a hosted AHI driver on a machine
with a Toccata; `scripts/ahiaudiotest` plays AHI programs through
`ari.audio` and directly on the Toccata, under AHI 4.18 or 6.0, and
compares the two; `scripts/corpustest` does that with real AHI programs
fetched from Aminet; `scripts/lattest` measures output latency.

## Trying a build

Copy `library/ari.library` to `LIBS:`, then:

```
Run >NIL: ARI
AriPlay sound.wav
AriCtl LIST
AriCtl QUIT
```

For AHI programs, copy `ahi/ahi.device` to `DEVS:` (set AHI's own
aside first if you have it). Or, to keep AHI, copy `ahi/ari.audio` to
`DEVS:AHI/` and `ahi/ARI` to `DEVS:AudioModes/`, then choose an "ARI:"
mode in AHI prefs. (With ARI's `ahi.device`, no AHI prefs setup is
needed.)
