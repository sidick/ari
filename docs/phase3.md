# Phase 3 record

Phase 3 of [proposal.md](proposal.md) ("Phases for release 1.0"): the
AHI-driver adapter. The server loads an AHI driver from `DEVS:AHI` and
acts as its host in place of `ahi.device`, so a sound card becomes an ARI
output beside Paula. Qualified so far: Toccata (`toccata.audio` 4.4)
under Copperline. Real cards are still to do (see the end).

## What was built

| Part | Where | Notes |
| --- | --- | --- |
| Several outputs | `server/main.c` | `ARI OUTPUT=spec ...`: one output per spec, the first the default. Streams choose one with `ARIA_Output` (`AriPlay OUTPUT=id`) |
| Adapter | `server/out_ahi.c` | `OUTPUT=ahi:MODEID[,RATE]`, mode ID in hex as AHI prefs shows it (`0x000A0003`, `$A0003` or `A0003`), rate by default the server's `RATE` (22,050 Hz) |
| Mode files | `core/src/ahimode.c` | Reads `DEVS:AudioModes` files and checks them before use |
| Drain and position | `core/src/engine.c` | A drain ends when the output has played the last frame, not when it is mixed; `ARIA_Position` is estimated the same way |
| Driver interface | `include/ari/driver.h` | Appended: the output's name (`info.name`) and `ARI_DRVC_UNDERRUNS` |
| Test | `scripts/ahitest` | On `machines/toccata-030` (`bench-030` with a Toccata, its libraries and AHI 4.18), with the card's output captured |

```
ARI OUTPUT=ahi:0x000A0003 OUTPUT=paula     ; Toccata (22,050 Hz) the default, Paula output 2
AriPlay sound.wav                           ; on the Toccata
AriPlay other.8svx OUTPUT=2                 ; on Paula at the same time
```

## How a driver is hosted

How AHI's drivers expect their host to behave was worked out from the
driver autodoc (`ahi_sub.doc`, AHI 4.18 developer archive) and from
reading the AHI 6 sources for what `ahi.device` does. ARI's code is
written from that description; it contains nothing from AHI, and builds
against the toolchain SDK's `libraries/ahi_sub.h`.

- **Mode files.** `ari_ahi_parse()` reads an IFF `FORM AHIM`: `AUDN` names
  the driver, `AUDD` is optional driver data, and each `AUDM` is a mode's
  tag list. Tags with bit 15 set hold offsets into their chunk. Every
  chunk, tag list and string is checked before the adapter turns a
  mode's tags into a live list. The adapter scans `DEVS:AudioModes` for
  the mode ID and passes the driver the tag list `ahi.device` would have
  passed: driver name, driver data and base path, followed by the mode's
  own tags.
- **Refusals**, each with a reason:
  - mono modes (ARI mixes stereo);
  - mode IDs that are malformed or not in any file;
  - the drivers `device` and `ari` (AHI's own loop driver and ARI's, a
    loop);
  - drivers whose allocation call does not say the host mixes
    (`AHISF_MIXING`), or that cannot take 16-bit stereo.
- **One task per output.** Every driver call comes from that output's own
  task ("ARI AHI driver"). `toccata.audio` allocates a signal and starts
  a priority-127 process in the calling task during allocation, and
  waits for that process again when freeing, so the same task must make
  both calls. The server talks to the task with messages.
  - **Slow calls don't block.** Taking the card (allocate and start) and
    giving it back (stop and free) are sent to the task without waiting,
    and the server picks up the reply when its signal comes. An early
    version waited for them; Paula, mixed by the same server task, then
    ran dry for 15 blocks.
- **The mixer hook** is all the driver sees of the mixer. It has an
  assembler entry that saves every register, as v4-era drivers expect.
  It copies the driver's buffer (`BuffSamples` frames of 16-bit stereo)
  out of a ring the server fills, pads with silence (counting an
  underrun) if the ring is short, and wakes the server. The player hook
  does nothing. The pre-timer hook returns FALSE: with TRUE,
  `toccata.audio` would replay the previous buffer.
- **Buffering.** The driver calls the hook 200 times a second (5 ms
  buffers). The server keeps two driver buffers and one of its own 10 ms
  quanta in the ring. (Phase 3 had 10 ms buffers, one buffer and two
  quanta; Phase 4 changed it to meet the 40 ms target, `phase4.md`.)
- **Rate.** The driver rounds the requested rate to one it supports, and
  that is the output's rate.
- **Sharing the card**, as Paula is shared:
  - Opening the output allocates the card once, to learn the rate and
    buffer size and to check the mode can be hosted, then frees it. The
    output starts in `ARIS_STANDBY`.
  - The card is taken when a stream opens, and freed after `HOLD`
    seconds with none (`HOLD` is now server-wide, default 3).
  - If an AHI program has the card by then, the output is `ARIS_TAKEN`
    and asks again once a second. Its streams run on in real time,
    discarded and reported `ARIS_SILENCED`, until the card comes back.
  - `AriCtl RELEASE ID=n` frees it until `RESUME`.
  - While the card is being taken, the server fills the ring, then
    waits for the card, so a new stream's first frames are not thrown
    away. Underruns count only while the server is filling the ring, not
    while the card is being given back.
- **Latency and position.** A driver has no call that says what is
  playing. The adapter reports latency as the ring's fill plus two driver
  buffers (the one playing and the one queued).
  - `toccata.audio` adds its two 512-byte swap buffers and the board's
    1 KB FIFO, up to about 6 ms more at 44.1 kHz.
  - At the defaults the output reports 30 ms at 44.1 kHz (it was 50 ms
    with Phase 3's buffering). Measured end to end: 37–40 ms at
    44.1 kHz, 49–58 ms at 22,050 Hz (`phase4.md`).

### Toccata

| Check | Result |
| --- | --- |
| Support library | `toccata.library` 12 (opened by the driver) |
| Calls back into `ahi.device`? | No. It uses no field past `PostTimer` in the control structure |
| Where the hook runs | The driver's priority-127 process, for buffers above 128 frames (ours are 441). Below that, in a software interrupt |
| Allocation flags | Host mixes, timing, stereo, HiFi, record |
| Single user | Yes: a second allocation fails until the first is freed, so ARI and an AHI program take turns |
| Rates under Copperline | Its AD1848 model rounds the rate to a multiple of 100 Hz, so 22,050 plays as 22,000 while the driver reports 22,050, so the test runs at 44,100 |

## Fixed along the way

- **Drains ended early.** `ARIS_DRAINED` came when the last frame was
  *mixed*, so a client that quit or closed straight after its drain cut
  off what was still in the output's buffers. On the Toccata that was
  47 ms of a 1 s tone; Paula's shorter buffer hid it. Now the stream stays
  `PLAYING` for the output's latency after its last frame (host test
  `test_engine_drain_latency`).
- **Position** counted frames mixed. It now subtracts what is still in
  the output's buffers: the output's latency, less the output frames
  since the stream last mixed anything. So after an underrun the position
  catches up with what was mixed (host test
  `test_engine_underrun_position`).
- **The exit report** counted whole seconds only, so a 2.4 s run read as
  "1 s" and its percentage came out more than double. It now uses
  milliseconds.
- **Shutdown** stopped the outputs one at a time and counted underruns
  as it went, so an output stopped later ran dry while an earlier one
  stopped. Underruns are now counted before any output stops.

## Tests

- **Host and m68k:**
  - `tests/test_ahimode.c` parses a built mode file and rejects broken
    ones: a short FORM, the wrong type, a string offset outside its
    chunk, a missing `TAG_DONE`, `TAG_MORE`, a chunk longer than the
    FORM, an unterminated driver name.
  - The real `TOCCATA`, `PAULA` and `FILESAVE` files from AHI 4.18 also
    parse correctly (checked by hand, not committed).
  - `test_engine` covers drain latency and position.
- **Copperline**, `scripts/ahitest` on `toccata-030`, checked against
  the captured Toccata and Paula audio:
  - **Refusals.** A mono mode and a missing mode are refused with their
    reasons.
  - **Playback.** A 1 s 44.1 kHz WAV plays whole on the Toccata with no
    10 ms window silent. Its levels are exact (12000/32768 left,
    8000/32768 right) and its tones are 441 and 882 Hz. Paula stays
    silent meanwhile.
  - **Two outputs.** The same WAV plays on the Toccata while an 8SVX
    loops on Paula. Paula sounds throughout.
  - **Hold.** The card is freed 1 s after the last stream (`HOLD=1`).
  - **Taken.** An AHI program (`proto/ahicost`) takes the card. A stream
    opened then reports `silenced`, and AriPlay prints "not heard: the
    card is in use". When the program frees the card, ARI takes it back
    within a second ("heard again").
  - **Release.** `AriCtl RELEASE ID=1` and `RESUME` behave the same way.
  - **No underruns** on either output.
- `scripts/itest` and `scripts/paulatest` still pass.

## CPU on a 68030/50

Idle counter at priority −128 (`bench/idlecpu`, baseline 1,827,830
passes/s), players reading from `RAM:`. AHI figures are `proto/ahicost`:
`ahi.device` mixing looping samples on the same Toccata mode, with no
player.

| Load | Toccata at 22,050 Hz | Toccata at 44,100 Hz |
| --- | --- | --- |
| ARI idle, card freed | | 0.7% |
| ARI idle, card held (before the hold time existed) | | 22.9% |
| ARI, one stream at the output's rate | 31.1% | 57.0% |
| ARI, one 22,050 Hz stream resampled up | | 68.2% |
| ARI, two streams (22,050 and 44,100 Hz) | 58.7% | |
| AHI, one voice | 11.3% | 22.2% |
| AHI, two voices | 13.9% | 27.5% |

- **Same as Paula.** At 22,050 Hz the Toccata costs what Paula did in
  Phase 2 (31.7% and 58.1%).
- **The card's own cost.** `toccata.library` feeding the board's FIFO
  every 2.9 ms is about 10% at 22,050 Hz and 20% at 44,100 Hz, for ARI
  and AHI alike. That is why freeing the card when idle matters.
- **ARI against AHI.** The rest of ARI's cost is the core mixer with its
  players and rings, against AHI mixing a sample already in memory.
  Phase 0 found and accepted the same difference.
- **44.1 kHz on a 68030.** One stream at 44.1 kHz output takes over half
  the CPU, so on a 030 the card should run at 22,050 Hz.

## Left for later

- **Real cards.** Phase 3 ends with "one or two real cards"; none were to
  hand. Each needs its own audit, as above: support libraries, calls back
  into `ahi.device`, where its hooks run.
- **Paths no qualified driver exercises:**
  - drivers that mix but do not time the player hook (they choose
    `BuffSamples` themselves);
  - drivers that need `Update()` after a change;
  - post-processing modes (`AHISF_CANPOSTPROCESS` doubles the buffer
    size, but no qualified driver sets it).
- **Estimated latency** is not marked as such to clients; the proposal
  says the control library should. An attribute can be appended.
- **Rate under emulation.** On Copperline's Toccata 22,050 Hz plays as
  22,000 Hz, so a stream at 22,050 plays 0.2% slow there.
- **Latency.** Done in Phase 4 (`phase4.md`): 5 ms buffers. At 22,050 Hz
  they are below 128 frames, so `toccata.audio` calls the hook from a
  software interrupt, and that works.
