# Phase 1 record

Phase 1 of [proposal.md](proposal.md) ("Phases for release 1.0"): portable
core on the host; API and ring definitions as SFD and headers; server task;
control library with enumerate, set and notify; null and file-writer
outputs; play tool. Decisions made for this phase: no review stop after
the API (it is reviewed with the rest at the end of the phase); the play
tool reads WAV and IFF 8SVX; the server is started by hand or from the
startup sequence, and on-demand start waits for Phase 5; PowerPC stays out
of scope.

## What was built

| Part | Where | Notes |
| --- | --- | --- |
| API | [api.md](api.md), `include/libraries/ari.h`, `sfd/ari_lib.sfd`, `include/ari/driver.h` | Twelve functions, tags, ring and notification layouts, driver interface; what is frozen at 1.0 is listed in api.md. `tests/api_check.c` asserts the m68k layouts |
| Core | `core/` | Ring, engine (streams, one output each, gain, balance pan, master gain, meters, drain, underrun, attributes, coalesced notification), overload policy, nearest-sample loops, WAV and 8SVX readers, WAV writer. Host tests, also run on m68k under volamos |
| Server | `server/` | `ARI [OUTPUT=null\|file] [RATE=hz] [QUANTUM=ms] [FILE=path]`. Public port `ARI`, priority 10, client tracking by task and stack bounds, built-in null and file outputs paced by the E-clock |
| Library | `library/` | `ari.library` 1.0, 3.5 KB. Its own ROMTag and function table in SFD order; control calls go to the server over a stack reply port, ring writes and drains stay in the client |
| Tools | `tools/` | `AriPlay FILE/A,GAIN/N,NAME/K,OUTPUT/N,LOOP/S` and `AriCtl LIST/S,SET/S,ID/N,GAIN/N,MUTE/N,PAN/N,WATCH/S,QUIT/S,FORCE/S` |
| Tests | `tests/`, `scripts/itest` | Host and m68k core tests; a Copperline integration test |

## Tests

- Host and m68k (`ctest --preset host`, `scripts/amiga-test`): golden
  vectors for every mix loop including the new nearest-sample ones; a
  two-stream, three-pass mix (16-bit stereo direct and 8-bit mono
  resampled, with pan and master gain) compared with an independent model
  in `tests/gen_vectors.py`; ring wrap and fuzzing; drains, including
  linear resampling into the end; underruns; attributes; notification
  merging; overload with a fake clock; malformed WAV and 8SVX files,
  including chunk sizes that would wrap the parser.
- Copperline, `scripts/itest` on `bench-030`: the server with the file
  output; AriPlay with a 16-bit stereo WAV, then a looping 8SVX at half
  gain; `AriCtl LIST`, `SET` (gain), `WATCH` (added, state, changed,
  removed, quit); `QUIT` refused with a stream open; a player stopped with
  Ctrl-C has its stream closed; `QUIT FORCE` with a player running, which
  then fails its next write with `ARIERR_CLOSED` and frees its ring. The
  WAV played alone appears in the recorded file byte for byte after
  leading silence, and the WAV header's size matches its data.

## CPU on a 68030/50

Measured on `bench-030` (68030 at 50 MHz, cycle-exact, fast RAM) with the
null output at 22,050 Hz and a 20 ms quantum. Two methods, which agree:

- the server's own report at exit: the time it spent in mix passes;
- `bench/idlecpu`, an idle-time counter at priority −128, with the player
  reading its file from `RAM:`; this share includes the player.

| Load | Server mixing | Server and player (idle counter) |
| --- | --- | --- |
| Server, no streams | — | 4.1% |
| One 16-bit stereo stream at 22,050 Hz (direct) | 12% | 19.7% |
| One 16-bit stereo stream at 44,100 Hz (linear resampling) | 21.5% | 33.5% |

`bench/enginebench` runs the engine alone under volamos
(`--clock-mhz 50 --cache`, no wait states): about 110,000 cycles per
441-frame pass for the direct stream (2.2 ms of 20 ms, 11%) and 208,000
for the resampled one (21%). That is the Phase 0 mixer figure (fixed 8.5%
plus 4.8% per direct stream or 13.2% per resampled one) with the output
meters added, so the server shell adds little.

Three changes came from measuring. An output with no streams now writes
silence without the output stage, which took the idle server from 14.5%
to 4.1%. The output stage's clip is inline, not a call per sample. The
peak meters look at every fourth frame. Together these took the direct
stream's pass from 196,000 to 110,000 cycles. A fourth finding: on this
system `GetSysTime()` does not advance within a pass, so every pass timed
as 0 µs and the overload policy could never have acted; the server's clock
now comes from the E-clock.

## Left for later phases

- Paula output (Phase 2), the AHI-driver adapter (Phase 3), `ari.audio`
  (Phase 4).
- Phase 5: on-demand server start from the library; the full Shell
  command, mixer window and prefs; letting blocking `AriWriteStream()` and
  `AriDrainStream()` be broken with Ctrl-C (AriPlay polls `ARIA_State`
  instead); `ARIA_Owner` reports the task name, which for a program run
  from a Shell is the Shell's ("Background CLI"), not the command's.
- The output peak meters sample every fourth frame; a meter that must
  catch every sample (a clip indicator) would need the output stage to
  report it.
