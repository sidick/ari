# ARI

Audio server for AmigaOS 3.x, 68020+. `docs/proposal.md` is the design and the
release plan; read the relevant section before working on a component.

## Build and test

```sh
cmake --preset host && cmake --build --preset host && ctest --preset host
scripts/toolchain cmake --preset amiga && scripts/toolchain cmake --build --preset amiga
volamos --cpu 68030 build/amiga/server/ARI
scripts/amiga-test                      # core tests on m68k under volamos
scripts/itest                           # server, library and tools on bench-030
scripts/paulatest                       # the Paula output on bench-030
scripts/ahitest                         # a hosted AHI driver on toccata-030
scripts/ahiaudiotest [v4|v6]            # ari.audio against stock AHI on toccata-060
scripts/lattest                         # native output latency on toccata-030
scripts/corpustest                      # real AHI programs through ari.audio on corpus-060
scripts/mixertest                       # AriMixer on bench-030
scripts/failtest                        # the failure cases on bench-030
scripts/envtest                         # AriCtl SAVE/USE with ENVARC:ARI present at boot
scripts/volamostest                      # the server, AriPlay and an AHI program under volamos alone, into a WAV (needs volamos main; fails on older)
scripts/devtest                         # ARI's own ahi.device on bench-030 (no AHI installed)
scripts/reqtest                         # ahi.device's mode requester, keys and screenshots
scripts/devfail                         # ahi.device's failure cases on bench-030
scripts/soaktest [ROUNDS]               # half an hour of mixed clients on toccata-030
scripts/release && scripts/installtest  # the Aminet archive, installed on a fresh install-030
scripts/stackcheck                      # static stack chains of the Amiga build against their budgets
scripts/stacktest                       # stack high-water marks on bench-030 (needs the probe build, docs/stack.md)
python3 tests/gen_vectors.py > tests/mix_vectors.h   # after changing mixer arithmetic
```

CI (`.github/workflows/ci.yml`, on every push and PR) runs the host tests, the Amiga build,
`stackcheck`, `amiga-test` and `volamostest`, under volamos built from the commit
pinned in `.github/actions/volamos`; the Copperline suites stay local.

A Copperline run that times out leaves its machine disk dirty and the next
boot stops at "Error validating"; `scripts/machine build MACHINE` restores it.

Timing: volamos first (`--clock-mhz 50`, `--cache`, `--mem-wait`), then
Copperline on a test machine for gate figures:
`scripts/machine build bench-030 && scripts/machine run bench-030 ARI:amiga/bench/mixbench 10`.
Manifests live in `machines/`; AmiBake itself stays unmodified.
`scripts/machine` turns a manifest's fast RAM into accelerator RAM on an
A1200 with Kickstart 3.2.2 (`ARI_ROM_A1200`, default
`~/Documents/Amiberry/Kickstarts/A1200.47.111.rom`): no test machine has
Zorro RAM. That ROM's RAM disk crashes when an `ENV:` drawer that came from
`ENVARC:` is deleted after a file in it was (`docs/ramdisk-env-crash.md`):
a suite must not leave `ENVARC:ARI` on a machine disk.

Disassemble with `m68k-amigaos-objdump -m m68k:68020`; without `-m` it prints
020+ instructions (`muls.l`, `bfextu`) as `.short`.

Phase 0 is complete (go); records in `docs/phase0/`, summary in `verdict.md`.
Phases 1 and 2 are complete; records in `docs/phase1.md` and `docs/phase2.md`.
Phase 3 is done under Copperline (Toccata), real cards open; record in
`docs/phase3.md`. Phase 4 (`ari.audio`, `ahi/`) is done but for an AHI
game and an SDL port in the corpus; record in `docs/phase4.md`. Phase 5
(tools, prefs, installer, docs, release archive, failure cases, soak) is
done under emulation, the memory target raised to 128 KB (`docs/phase0/verdict.md`); record in `docs/phase5.md`.
Phase 6, ARI's own `ahi.device` so AHI programs need no AHI installed,
is part of 1.0 (`docs/proposal.md`, "`ahi.device`"; record in
`docs/phase6.md`): built, with the installer's replace-or-keep choice,
and the application corpus run on a machine with no AHI done (`scripts/corpusdev`: each real program identical to stock AHI; the three real programs at once exceed the 68060/50, `docs/phase7.md`). It
is written from AHI's autodocs and SDK headers, never from AHI's source. `docs/api.md` is the API
reference: anything it marks frozen changes only by appending, and the
function order in `sfd/ari_lib.sfd` must match the table in
`library/library.c`, which is built without startup code (no libinit.o).
CPU tuning (Phase 7) is done to where it stops paying: the floor machine's
target is met to within the measurement with `RATESNAP` on; record in
`docs/phase7.md`. Record every further lead (a regression, a high cost, an
idea) in `docs/optimisation.md` as it is found; do not shape ARI around the
floor machine beyond that: faster machines are the recommendation.
The engine's cost per pass: `volamos --cpu 68030 --clock-mhz 50 --cache
build/amiga/bench/enginebench PASSES [RATE]`; the running server prints its
mixing time when it quits.
`targets.md` there is fixed; changes to a target go in `verdict.md` with the
reason. Stacks: every program run from a Shell declares libnix's `__stack`
and takes `ari_shell_stack()` in CMake (the variable alone links nothing; the
SimplePlay example is the one exception, on 4 KB by design, `docs/stack.md`);
the measured peaks and budgets are in `docs/stack.md`. `machines/ahi-030` is `bench-030` plus AHI 4.18; `machines/toccata-030`
adds a Toccata with its libraries (`--audio-stems-mode source` captures it
as `toccata.wav`); `toccata-060` is the same on a 68060. Machine disks keep
what a run copies to them; `scripts/machine build` restores them.

`scripts/toolchain` runs a command in the pinned AmigaPorts GCC 16.2 image. The
image has CMake and Make but no Ninja. `/opt/amiga` on this machine holds an
older GCC 6.5.0b; do not build with it.

## Rules

- This repository is self-contained: it does not use the `amiga-dev` container
  or the shared workflows of Simon's other projects.
- `core/` is portable C with no OS calls and no AmigaOS headers; OS services
  reach it through an ops table. It must stay endian-neutral and 64-bit clean,
  and every change to it needs a host test in `tests/`.
- Integer only on m68k. The Amiga build is `-m68020-60 -msoft-float`; mixer
  arithmetic stays within 16x16->32 and 32x32->32 multiplies.
- Licence MPL-2.0: every new source file (C, CMake, Python, scripts) starts
  with the Exhibit A notice, as the existing files do. Never copy AHI's
  headers into the repository; use the toolchain SDK's.
- Paula channels 0 and 3 are left, 1 and 2 right: Copperline's Paula and
  `audio.device`'s allocation masks agree. Not yet checked on real hardware
  (`docs/phase0/verdict.md`).
- Commit messages follow Conventional Commits; release-please will be added
  after the first release. The version lives in `project()` in the top-level
  `CMakeLists.txt`.
