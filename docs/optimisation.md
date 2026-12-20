# Optimisation leads

Latency and CPU work is deferred until ARI is complete and in a known
good state; then it is profiled and optimised from a fixed baseline.
Until then, every lead found along the way goes here, with its figures
and where it was found, so none is forgotten. Add to this list whenever
a measurement shows a regression, a cost that looks high, or an idea
worth trying; remove an entry only when it is done or disproved, saying
which in the commit.

Figures are from Copperline unless marked otherwise. The Phase 7
baseline (`phase7.md`, reproduced by `scripts/perf`) is the fixed point
every change is measured against; its figures are marked "Phase 7".

The minimum CPU is the 68020 (`phase0/verdict.md`, "Changed since"): a stock
A1200 (68EC020 at 14 MHz, chip RAM only) is the floor machine and the
reference machine for tuning is still the 68030/50. The floor has a
target of its own (`phase0/verdict.md`, "Added since"): two 16-bit
stereo streams at 22,050 Hz to Paula in at most half the CPU.

Where C cannot be made fast enough, a critical routine may be replaced
with 68k assembler if the difference justifies it; 68020 instructions may
be used (not 64-bit multiply or divide, which the 68060 lacks). `core/` stays
portable C: an assembler version goes in beside it, chosen through the
existing ops tables (the mix loops are already `ari_mix_ops`), and must
give bit-identical results to the C version (the golden vectors in
`tests/`, run on m68k by `scripts/amiga-test`). The gain is measured
with `mixbench` or `enginebench`, before and after.

## Latency

| Lead | Figures | Found in |
| --- | --- | --- |
| `ari.audio` path 5 ms slower since the Toccata buffers went to 120 frames | Low-level program 64–67 ms, was 58–60 (68060, AHI 4.18 and 6.6). Not the hook waking the server less often, not the server's priority; total output buffering unchanged, native streams faster | `phase4.md`, "Latency" |
| AHI 6.6 device unit through `ari.audio` over the 80 ms target at the top end | 81–91 ms (76–87 before the buffer change); AHI 4.18 52–71 ms. A unit mixes 20 ms passes (no player rate), and 6.6 adds more of its own | `phase4.md`, "Latency" |
| Toccata at 22,050 Hz misses the 40 ms native target | 50–58 ms. `toccata.audio`'s swap buffers and the board's FIFO are fixed in bytes; ARI's own part may still shrink | `phase4.md`, "Native streams" |
| `ari.audio` stream buffering | Ring is watermark 20 ms + 2 passes + 20 ms; the kick lets the puller mix a pass ahead. Both sized for safety, not measured for the minimum | `ahi/ari_audio.c`, `phase4.md` |

## CPU

| Lead | Figures | Found in |
| --- | --- | --- |
| Resampling loop in 68k assembly | AHI's hand-written mixer costs about 40% of ARI's C loop per voice; the first lever named in Phase 0. Phase 7: the mix loop is 16% of the floor machine (nearest-frame loop, two streams) and 13% of the 68030/50 at 44.1 kHz (direct loop, one stream): smaller than the output stage in both profiles | `phase0/verdict.md`, "Risks"; `phase7.md`, "Profile" |
| **The output stage costs as much as or more than the mix loop** | Phase 7 profiles: `ari_out_s8` 18.1% of the floor machine against the mix loop's 16.4%; `ari_out_s16` 22.1% of the 68030/50 at 44.1 kHz against 12.8%, two thirds of it bus cycles. volamos: `ari_out_s16` 46 cycles a sample on the 68020 (GCC's clip is two compare-and-branch pairs round an `asr.l`, one word store). An assembler stage (clip at the manual's cost, longword stores, Paula's split once per frame) is the first lever now; it must stay bit-identical to the C | `phase7.md`, "Profile" |
| **`AriPlay`'s WAV reader costs as much as the server's mix of its stream** | Phase 7 floor profile: `ari_audio_read` (little-endian words to the ring, one at a time in C) 13.6% and 14.6% of the floor machine for the two players, against 16.4% for the server's mix loop of both; 16.7% of the 68030/50 for one 44.1 kHz stream. A word-swap loop in assembler, or reading straight into the ring; a native-frame client pays only the `CopyMem` | `phase7.md`, "Profile" |
| **Paula at 22,050 Hz runs at 22,030 Hz, so a 22,050 Hz stream is resampled** | The period rounding makes the output 22,030 Hz (`AriCtl LIST`), the engine sees a rate mismatch and uses the nearest-frame loop (`ari_mix_s16_stereo_nearest`) instead of the direct one, on the floor machine too. Treating rates within about 0.1% as equal (a pitch error no one hears) would use the direct loop | `phase7.md`, B4 |
| **The engine's own per-pass code is a tenth of the pass** | `ari_engine_mix`'s own code (the walk over outputs, streams, gains, overload and notifications) 9.7% of the floor machine and 11.4% of the 68030/50; the accumulator `memset` 2.7% and 1.8%; volamos: 10,277 of 109,662 cycles for one direct stream's pass on the 68020. Fewer, longer passes (20 ms halves it against 10 ms) and a leaner walk | `phase7.md`, "Profile" |
| **The floor target is missed by about a factor of two** | Phase 7, `bench-020` (68EC020/14, chip RAM): one 22,050 Hz stream to Paula 8-bit takes 48.8% of the server's run (53% over the stream) and 98.4% of the machine; two streams saturate it, the second is dropped. Copperline's 68020 is within 1% of a real A1200 on its probe rows; band −9%/+7%. Everything above is on the path to it; the mix loop alone is not enough | `phase7.md`, B4 and G |
| `CopyMem` for the ring writes and reads | 6.1% of the floor machine, 5.7% of the 68030/50 (exec's `CopyMem`, called for every ring write and read span). A `CopyMemQuick`-shaped or inline copy for aligned spans | `phase7.md`, "Profile" |
| An AHI program through `ari.audio` costs about twice playing it directly | 68060/50 at 44.1 kHz: Play16 32% / 17%, HippoPlayer 35% / 19%, AmigaAMP 75% / 58%. 68030/50 at 22,050 Hz: 35% / 14%, HiFi 50% | `phase4.md`, corpus and CPU |
| An AHI program through ARI's own `ahi.device` costs more than through `ari.audio`, not less | 68060/50 at 44.1 kHz: Play16 39% (`ari.audio` 32%, directly 18%), HippoPlayer 46% (35%), DeliTracker 46% (33%), AmigaAMP 78% (75%). The server's mix of the one stream is 31% of its time at 44.1 kHz; the channel mixer's pass comes on top and is dearer than AHI's. AmigaAMP and HippoPlayer together exceed the machine and AmigaAMP's decoder (priority 10) starves everything at 0 for minutes | `phase6.md`, "Application corpus" |
| 44.1 kHz on a 68030 | One stream to the Toccata 57–60%; 5 ms driver buffers raised it from 57.0% to 59.9%. Phase 7 (120-frame buffers): machine 58.7%, of which the server's mix 28.4% of its run (31.3% over the stream); on the 68060/50 machine 27.6%, mix 6.4% (7.2%) | `phase3.md`, `phase4.md`, `phase7.md` B |
| The Toccata's own cost while held | `toccata.library` feeding the FIFO: about 10% at 22,050 Hz, 20% at 44.1 kHz. ARI frees the card when idle; the hold time could be tuned | `phase3.md` |
| Thin 68030/50 margin | Four streams 61%, 28 kHz 14-bit 48%, dither 44% | `phase0/verdict.md`, "Risks" |
| `adjust_pri` walks exec's ready list under `Disable()` on every wake with streams open | Usually stops at the first entry; not measured | `server/main.c` |
| Paula and null with three 22,050 Hz streams on a 68030/50 | Server 47.6% of the CPU (`mixsrv.txt` in `scripts/mixertest`); Phase 7: mix 45.6% of the server's run (49.9% over the streams), machine 67.4%. With it, AriMixer at priority 0 takes about 2 s to build its window again (hide and show, a stream added) | `scripts/mixertest`, `phase7.md` B |
| `task_exists` walks exec's ready and wait lists under `Disable()` | Once a second per client, and before every notification delivered; the lists are short (a few dozen tasks), not measured. Caching each client's liveness for a pass, or one walk per scan, would cut it | `server/clients.c` |
| AriMixer rebuilds the whole window for a stream added or removed | Every gadget is made and laid out again; adding or removing one row in place would avoid it | `tools/arimixer.c` |
| AriMixer's window is gone for 8 to 9 s when it is resized beside seven players on a 68030/50 | A screenshot a second after the sizing drag in `scripts/mixertest` (seven `AriPlay`s, Paula released): no window for 8 s (9 on the A1200 layout), then 3 to 4 s of drawing, 12 s in all on both layouts. Hotkeys and menu shortcuts pressed meanwhile are taken only when it is back, which is what made the test's fixed waits fail. The window is closed before the new one is made: making the new gadgets first, or laying out in place, would leave the old one up. Not measured with fewer streams or without the players' load | `scripts/mixertest`, 2026-12-20 |
| **(Done, `phase7.md` 9: 51,293 to 35,873 cycles a pass, calibrated 59,690 to 35,897)** **Paula 14-bit, the default `MODE`, is the largest stage still in C** | volamos `--profile`, 68030/50 with `--cache`, `enginebench 200 22050 p14`: `ari_out_paula14` 51,293 cycles a 441-frame pass (116 a frame), 51% of a 99,855-cycle pass; the assembler `ari_out_s8` stage is 21,172 and `ari_out_s16` 26,540. `ari_out_paula14_cal` (calibrated) 59,690. Before this, only the 8-bit and 16-bit stages had an assembler version (`phase7.md`, "Tuning log" 1). The loop is two clips, four byte stores and a shift/mask a frame; at the 8-bit stage's cost per frame it would be about 25,000, a quarter of the pass | volamos `--profile` of `enginebench`, 2026-12-19 |
| **`scripts/perf bench` mixing time is not comparable between runs at different overload levels** | The assembler 14-bit stage looked slower in `floor-14` (9,566 ms, 60.4% against the C stage's 7,492 ms, 49.5%) while faster in every kernel bench. Cause: the two-stream 14-bit scenario sits on the overload budget (75% of the quantum); the C stage's passes cross it three times, the level reaches 2 and stream b is dropped, so the C server mixes one stream for the rest of the run; the assembler stage's passes stay under it and both streams play at level 1. Same workload, same machine: one 14-bit stream (`floor-14-1`) 12,268 us a pass assembler against 13,152 C (CPU 86.1% against 91.2%); 8-bit, one stream (`floor-1`) 11,305 against 12,696; dithered, two streams, both at level 2 (`floor-2-dither`) 11,430 against 12,153; with RATESNAP (no resampling, level 0) one dithered stream 9,434 against 10,248 and one 14-bit stream 7,564 against 8,469. `scripts/perf` now records and prints the level (`degraded`) and the stream states with every scenario. Two 14-bit streams, or one dithered 8-bit stream resampled, are beyond the floor machine (CPU 98–99%), as `phase7.md` B4 records for 14-bit | `scripts/perf bench:floor-14-1,floor-14-1-snap,floor-1-dither-snap,floor-2-dither,floor-14` on `bench-020`, 2026-12-19 |
| **(Done, `phase7.md` 11: 102 to 88 cycles a frame, `floor-2` 59.2% to 54.0%)** **The nearest-frame loop is now the largest single cost on the floor machine** | Copperline profile of the floor scenario after the Phase 7 tuning and the assembler output stages (`scripts/perf profile:floor`, 2026-12-19): `ari_mix_s16_stereo_nearest` (C) 35.5% of the machine, more than the next four together; `ari_out_s8_asm` 12.3%, `ari_le16_decode` (AriPlay) 8.0%, `CopyMem` 5.7%, the two meter scans 7.7%, `memset` 2.7% (the accumulator clear: the nearest loop has no store variant). volamos 68030/50: the C nearest loop is 102 cycles a frame against 80 for the assembler direct loop, which does the same two multiplies. An assembler nearest loop with a store variant should take 5 to 8 points off the machine | `scripts/perf profile:floor` |
| **(Done, `phase7.md` 12 and 13, but for the dithered 8-bit stage and the resampling loops: the rows below)** The meter scans read every block a second time | Floor 7.7% of the machine, 68030/50 at 44.1 kHz 9.7% (two thirds of it bus cycles). Folding `peak_acc` into the output stages (which already load every accumulator sample; same stride, same values) and the stream's scan into the mix loop would leave the compares only | `scripts/perf profile:floor`, `profile:toccata-030` |
| The dithered 8-bit stage still scans the accumulator separately | Its frame is about 90 bytes of code, so four in a turn (what the other stages do to scan the first of them) overflow the 256-byte instruction cache: 115,375 → 123,499 cycles a pass on the 68020/14.19 when tried. A turn of one scanned frame and a loop of three plain ones fits the cache but needs a second counter (the two halves of d1, a swap each way a turn), and would save perhaps 2,000 cycles of 108,000 | `enginebench 200 22050 s8d` |
| The folded scan's four compares and branches a turn | About 3,000 of the 8-bit stage's 25,000 cycles a pass on the 68030/50. One unsigned range test a channel (sample minus least against greatest minus least) would be three instructions and one branch for four, but needs two more registers than the stages have | `volamos --profile` on `enginebench` |
| **(Done, `phase7.md` 14: 4 to 32% of the bench a loop by machine, a point and a half of the 68060 for the trackers)** `ahi.device`'s channel mixer: the loops still in C, per voice | volamos 68030/50, `chmixbench`, cycles a frame: 8-bit stereo interpolated 303, 16-bit mono interpolated 187, 16-bit stereo nearest 102, 8-bit mono direct 90; the assembler ones for comparison: 16-bit stereo interpolated 207, direct 80. 8-bit and mono sources are what trackers play, so these are the corpus programs' loops | volamos `--profile` of `chmixbench`, 2026-12-19 |
| `ahi.device` through ARI costs twice stock AHI for a tracker | HippoPlayer on the 68060/50 at 44.1 kHz: 40.3% of the machine against 19.0% with stock AHI and the Toccata's driver. The sound is mixed in the device, converted to 16 bits, copied through a ring, mixed again by the server (one stream: a store) and converted again. The profile's shares of the busy time: the device 54%, the server 24%, `exec.library` 7% | `scripts/perf corpus`, `profile:corpus-device-hip` |
| **(Read, Dec 2026)** How stock AHI's mixer gets its speed | Read in AHI's device source (the 6.x line in the AROS tree: `mixer.c`, `addroutines_68k.s`; the corpus runs the 4.18 binary, not disassembled; Simon: v6 uses more than v4 did, probably because it does more, so 4.18's loops may be leaner than what was read), for the methods only, nothing copied. Its structure is plain: clear the buffer, every voice adds, no first-voice store. The speed of its non-HiFi modes comes from (1) a mix buffer in the driver's own format, 16-bit words, one a frame for a mono mode, added to with `add.w` and no clipping (a loud mix wraps), so there is no output stage and the driver plays the buffer; (2) the master volume folded into each voice's two scales when the volume is set, and the scales pre-shifted for 8-bit sources, so a frame is a `muls.w` and an add a side; (3) a voice whose two scales are zero only has its position moved on, with no memory touched; (4) a sound's length in output frames worked out once when it starts, not at every block. HiFi modes use a 32-bit buffer and interpolate, as ARI does. What ARI could take is in the rows below | AHI's source |
| **(Done, `phase7.md` 17: no gain in the corpus, whose modules have none)** A silent voice still ran its loop | From the AHI reading: a channel at volume 0 has its position advanced by arithmetic and its frames skipped | `core/src/chmix.c` `mix_channel` |
| **(Done, `phase7.md` 18: 0.6 to 0.7 of a point of the 68060/50)** A lone full-gain 16-bit stream went through the accumulator and the output stage | The copy pass: its frames copied to the output block. Left: the same for an output with a gain or several streams is not possible; a 16-bit Paula output has no such pass |  `core/src/engine.c` |
| The copy pass is not taken while any other stream is open on the output | `nstreams == 1` counts idle, drained and underrun streams, which add nothing. A player that keeps a second stream open (or the last track's, not yet closed) loses the pass. Deciding it from the streams that mix this pass needs the pass to know before it starts which will | `core/src/engine.c` `ari_engine_mix` |
| A silent first channel takes the block's store | `ari_chmix_fill()`: a channel at no volume that comes first clears its frames and the first audible one then adds, which is the clear-and-add `phase7.md` 15 removed. It could move on without claiming the store, if the fill kept track of what is written when a channel is silent for part of a block only. No corpus module has such a channel | `core/src/chmix.c` |
| The profile and the corpus's CPU figure disagree on the size of a change | The copy pass (`phase7.md` 18): the profile of HippoPlayer lost 16% of its busy time, the corpus's idle-loop figure 2% (35.5% to 34.8% of the machine). The first-voice store showed the reverse (a small change in cycles, a large one in the corpus). One of them is not measuring what it seems to: the profile samples half a second at 7.6 s, the corpus counts an idle loop's passes over 2 s, whose own speed may depend on what the audio tasks leave in the caches. Until this is understood, a gain is only what both show. Check: the idle loop's rate with the caches disturbed and not; a longer profile window; a real 68060 | `scripts/perf corpus`, `profile:corpus-device-hip`, `bench/idlecpu` |
| **(Found, Dec 2026: about 7 of the points are the emulator's timing of `add.l` to memory)** The trackers cost 11 to 12 points more than AHI 6, the 16-bit players 2.6 and 4.6 | `phase7.md`, "Beside AHI 6 as well as 4.18": against AHI 6's device (6.6; the 6.x line is the source that was read) ARI's device is close for one 16-bit stereo stream and far for four 8-bit mono voices. So the gap is in the channel mixer's 8-bit nearest-frame loops (a third to two fifths of HippoPlayer's profile), not in the path to the server. Next: those loops against AHI 6's for the same voices (cycles a frame under volamos; bus accesses a frame), then the leads below (gain table, two voices in a walk, 16-bit accumulator). And 4.18 is 4.6 to 7.5 points cheaper than 6.6: its binary's mixer is worth disassembling for what it does differently Done: `phase7.md`, "Where the time goes beside stock AHI" | `scripts/perf corpus`; `profile:corpus-device-hip`, `corpus-direct-hip`, `corpus-direct6-hip` |
| A 16-bit accumulator for the device's non-HiFi modes | From the AHI reading: half the accumulator's memory traffic, and the block copied to the ring with no output stage. The cost is precision and clipping: each voice's product is truncated to 16 bits before the sum, and a sum past 16 bits wraps unless the add saturates (which costs most of the gain). The corpus is bit-identical to stock AHI today and would stay so only where AHI's own arithmetic is matched. Simon's decision (reduced precision is his call) | `ahi/ahi_device.c`, new loops in `core/src/mix.c` |
| The device's mono modes mix a stereo accumulator and fold it | From the AHI reading: a mono mode there mixes one value a frame with one multiply. ARI mixes left and right and adds them in `put_block()`. Mono loops (one gain, one sum a frame) would halve the multiplies and the traffic for the mono modes only, which few programs pick | `core/src/chmix.c` |
| **(Done, `phase7.md` 15: about 4 points of the 68060/50 for the real programs)** The channel mixer clears the accumulator and every voice adds | The first voice of a block could store, as the engine's first stream does (`pick_store`): it saves the clear (1.3% of HippoPlayer's busy time) and that voice's two reads a frame. It needs store forms of the twelve loops, or of the mono and 8-bit ones a tracker uses, and the block cleared where the first voice does not fill it | `profile:corpus-device-hip` |
| **(Part done, `phase7.md` 16: 1.0 to 1.3 points of the 68060/50)** The device's block went through a buffer of its own into the ring | The pullers now run the output stage from the accumulator straight into the stream's ring (`AriGetWriteBuffer`/`AriCommitWrite`). What is left of the traffic: the device converts to 16 bits and the server's store loop reads that back into its own accumulator and converts again. The lone stream's case is the copy pass (`phase7.md` 18). A device stream the server could take in accumulator format would cut the conversion for the others | `scripts/perf corpus` |
| The Paula output falls behind in the corpus's Paula section, some runs | `scripts/perf corpus`, one real program at a time to Paula on the 68060/50: the server prints "priority 12, behind" and 4 or 5 underruns in some runs and none in others of the same code (5 with `phase7.md` 14's build, 0 and 0 with 15's, 4 with 16's). `corpusdev` counts it a failure. Not looked into: which program is playing when it happens, and whether it is the switch between programs | the `== paula server` lines of `build/perf/corpus.json` |
| **(Done, Dec 2026: `corpusdev` appends its flags to what is given)** `scripts/perf corpus` ignores `ARI_COPPERLINE_ARGS` | A run meant to compare memory or CPU settings silently measures the standard machine; `corpusdev` sets the variable itself for its audio capture. Append to what is given, or fail when it is set | `scripts/corpusdev` |
| **(Checked, Dec 2026: not the cause)** The kind of fast RAM, and Copperline's data cache, behind the trackers' cost | The corpus reads the same with the fast RAM on a Zorro II board and on the accelerator (`phase7.md`, "The machines' memory"): Copperline runs both at the CPU's speed. Its data cache model is write-through, and a write that hits invalidates the entry (8 KB direct-mapped on the 68060), so a mix buffer that is read, added to and written back misses on every pass over it whatever the RAM; volamos runs `CopyMem` natively at no cycles, so its figures leave the copies out. ARI's 8-bit nearest loop is the same instructions as AHI 6's but for a 32-bit `add.l` to the accumulator where AHI adds 16 bits, so the loop's code does not explain the 11 to 12 points either. (It does, on this emulator: the `add.l` itself, the lead below.) Next: profile stock AHI playing the module with the same profiler, to see where its time goes | `scripts/perf corpus` on three layouts, AHI 6 source read (not copied), 2026-12-20 |
| Copperline times `add.l Dn,(An)+` at 14 clocks on the 68060, `add.w` at 2 | `bench/memop` on corpus-060 and under volamos (`phase7.md`, "Where the time goes beside stock AHI"): 13 clocks more than the word or than load, add, store as three instructions; 6 more on its 68030. Every mix loop adds a long to the accumulator twice a frame, so the corpus and the gates overstate ARI's mixing (about 7 points of HippoPlayer's 35). The details for a report are in `copperline-addl-timing.md`. To do: report it to Copperline; rerun the corpus and the gates when it is fixed. Decided (Simon, Dec 2026): the loops stay as they are; splitting the add into three instructions would suit this emulator (4 clocks against 15) and cost a real 68060 a cycle or two | `bench/memop`, 2026-12-20 |
| `CopyMem` is 4.3 points of the machine with HippoPlayer through the device | 12% of the busy time, more than ARI's server (2.1 points): the stream's ring to the output's block, and whatever else copies a block. The copy pass (`phase7.md` 18) is where it comes from for a lone stream; an output stage reading the ring in place would save it | `profile:corpus-device-hip` |
| The stored profiles before 20 December 2026 are shares of the profiler's total clocks | Those include a wait on nearly every memory operand and exceed the capture's length on the 68060; `scripts/perf` now weighs by instruction clocks (`phase7.md`, as above). `profana:NAME` redoes an old capture that is still in `build/perf` | `scripts/perf` |
| HippoPlayer's samples are in fast RAM on the test machine | Checked for the 8-bit loop's bus waits (`phase7.md` 14): the sample `AHI_LoadSound()` was given last is in the Zorro II board (address 0x004xxxxx, not `MEMF_CHIP`), which Copperline runs at CPU speed. So chip RAM is not what the profile shows there. A program that does keep its samples in chip RAM (many trackers do, for Paula) pays the chip bus on every read, with stock AHI too; ARI could only avoid it by copying the samples, which costs the memory twice. Not planned | a temporary mark in `DevLoadSound`, `profile:corpus-device-hip` |
| Why the first voice storing gained so much under Copperline | The bench says 2 to 3% of the channel mixer; the corpus says a tenth of the busy time, and the server's mixing time fell by three tenths (13.4% to 9.4% of its run) with its code unchanged. Probably data-cache traffic between the device's accumulator and the server's on Copperline's 68060. If so, other traffic counts for more than its cycles there too: the device's block converted to 16 bits and copied through the ring before the server mixes it (a device stream the server could read as the accumulator; the device's output stage writing straight into the ring is done, `phase7.md` 16), and the two-voices-in-one-walk lead below. Check on a real 68060 before trusting the size | `scripts/perf corpus` with the device clearing and adding against filling |
| The engine's first stream stores only if it is 16-bit stereo | `pick_store()` in `engine.c` knows the three 16-bit stereo store loops; the table now has store forms of the mono and 8-bit loops too (version 9, for the channel mixer), so a first stream in those formats could skip the clear the same way. Needs the engine's host tests extended to those formats | `core/src/engine.c` `pick_store` |
| Bus time in the channel loops: five memory accesses a voice a frame | Each voice reads its sample and reads and writes both sides of the accumulator. Two voices in one walk (one read and one write of each side for the pair) would take them to three; the voices' steps and segment ends differ, so the pair loop needs both positions and a length that suits both. Copperline's 68060 charges every access a bus cycle; a real 68060's data cache holds the whole accumulator, so measure on hardware before building it | `profile:corpus-device-hip`, bus wait column |
| 8-bit sources: the multiplies by the gains | Direct and nearest 8-bit loops are two `muls.w` a frame (56 of about 85 cycles on the 68030). A table of the 256 samples times each gain replaces them with two indexed loads, but costs 512 multiplies to build whenever a gain changes, which a tracker does up to once a tick: worth it only kept per voice and rebuilt on change. The interpolating loops multiply after the interpolation and cannot use it | `volamos --profile` on `chmixbench 100 4 s8m 44100 0` |
| `ahi.device`'s mono modes still convert a block in C | `put_block()`'s mono case (left plus right, clipped); the stereo case is the table's `out_s16` now | `ahi/ahi_device.c` |
| A call to an assembler mix loop costs more than one to the C | The wrapper, seven arguments and up to ten registers saved and restored: of the order of 100 cycles more a call, repaid in three or four frames. The channel mixer calls once a segment, so a voice looping a very short sample at a high step pays it often. Not measured: `chmixbench` plays one long sound | a `chmixbench` case with a short loop |
| The interpolating loop is 2.6 times the direct one even in assembler | 207 cycles a frame against 80 (68030/50); one 44.1 kHz stream is 65% of its pass. Four multiplies a frame; a cheaper bit-identical form is not obvious, so this is the place a reduced-precision loop (Simon's idea above) would pay most | volamos `--profile` of `enginebench 200 44100` |
| `task_exists`, measured | 1.1% of the floor machine with two clients; the lead above ("walks exec's lists") now has its figure | `scripts/perf profile:floor` |
| The server's timer handling each wake | timer.device and the exec calls round it (samples nearest `AbortIO` and `InitStruct`, names approximate) 3.3% of the floor machine, 3.3% of the 68030/50; `server_now_us` another 1.1% on the 68030. Not yet read in the source | both profiles |
| An unnamed loop in chip RAM | Eight instructions at `$090ce4` to `$090cf2`, 5.7% of the floor machine during the run; not ARI's code by the segment list. Name it (`bench/segs`) before counting the floor machine's idle time | `scripts/perf profile:floor` |
| `ari_paula_cal_table` costs 6.3 million cycles once | volamos 68030/50: 6,326,018 cycles (127 ms), run when the calibrated 14-bit output starts. On a 68020/14 that is at least 0.45 s with no chip-RAM waits; a table computed in a smaller form, or built a slice a pass behind the playing output, would not stall the start | volamos `--profile`, `enginebench ... p14c` |
| **(Done, `phase7.md` 10: 61,890 a pass, 22% less)** `DITHER YES` on Paula 8-bit adds 82% to a pass | `ari_out_s8` with dither (C) 79,067 cycles a pass against 21,172 without; whole pass 127,710 against 69,951. Same lead as "The 8-bit output with dither is still C" above, now with the figure that makes it the second-largest stage | volamos `--profile`, `enginebench ... s8d` |
| `bench/chmixbench` still reports the C output stage | `ari_out_s16` 38,000 cycles a pass in the bench against 26,540 for the assembler stage the server runs; the mix of four 44.1 kHz voices is 365,800 cycles a pass (`ari_mix_s16_stereo_linear_asm`, 91,500 a voice), 88% of the bench and the real cost | volamos `--profile` of `chmixbench`; see the table-argument lead above |

## Memory

| Lead | Figures | Found in |
| --- | --- | --- |
| (Decided: the target is now 128 KB, `phase0/verdict.md`) Server and `ari.library` over the old 64 KB target | 95 KB of code and static data at `-O3`: server 78.9 KB code, 10.5 KB data and bss (main.c's buffers 10 KB), library 5.6 KB. Largest parts: `out_ahi.c` 13.5 KB, `main.c` 11.1 KB, engine 11.0 KB, `out_paula.c` 9.6 KB, prefs 8.7 KB, libnix about 6 KB. Built `-Os` except `engine.c`, `mix.c` and `ring.c` (kept `-O3`): server 60.0 KB, library 2.8 KB, 62.8 KB together; the CPU cost of that was not measured. Simon's choice: record it and decide at tuning, not trade speed for size now | `phase5.md`, "Memory" |
| **The bug-report facility added 17.2 KB of code to the server** (Dec 2026) | `C:ARI` text 86,772 to 104,392 bytes (117,816 with data and bss); server and `ari.library` 120.5 KB of the 128 KB target. The report's text stays in AriCtl (`core/src/report.c`); the server links only the name tables (`core/src/names.c`, 0.3 KB), `fmt.c` 1.9 KB and `log.c` 0.7 KB for the ring, the logger process and the event queue about 3 KB, and the `LOG()` lines' format strings and calls in `main.c`, `proto.c` and `clients.c`. Off, the log costs one flag test per event, none per pass; on, the mixing task only copies lines into the ring under `Forbid()` and a process at priority -5 writes the file. `ahi.device` 65.8 KB (was 56.8), not counted | `server/log.c`, `tools/arictl.c` |
| Overload starves the clients | Twelve AriPlays on Paula, 68030/50: the server degrades to level 4–5 and raises its priority to 19 when behind, and the clients at priority 0 then cannot fill their rings, so streams underrun though the mix keeps up. The policy times only the mix, not what the clients need. Phase 7: mix 54.6% of the server's run, degraded 5, priority 14, 5 streams playing, 4 underrun, 3 dropped | `scripts/failtest`, `phase7.md` B |

## Test tooling

| Lead | Figures | Found in |
| --- | --- | --- |
| Corpus analysis in pure Python | The coarse alignment search (8001 × 959 multiplies per program) is the slowest part; `scripts/ahiaudiotest` has a near copy | `scripts/corpustest` |

## Channel mixer

- **Interpolation costs 2.4 times nearest-frame playback** in
  `ari_chmix_mix()`: 12.4% against 5.1% of a 68030/50 per voice
  (`bench/chmixbench`, `docs/phase6.md`). Ideas: a direct loop for the
  common 2:1 and 1:2 ratios; interpolating on 8-bit samples with a
  16x16 multiply instead of the shared 16-bit loop; the normal (non-HiFi)
  mode IDs defaulting to nearest, as AHI's normal modes do.
- **Per-chunk overheads in `mix_channel()`.** `ari_ch_gains()` runs for
  every chunk although volume and pan change only on a set call (cache
  the gains in the channel), and each chunk does two 32-bit divisions
  (`outs`, and `nl` for interpolation) that can be skipped when the
  chunk is far from the segment end. Short loops re-enter the loop many
  times per block.
- **ahi.device's first sound after a stream opens waits 5 ms**
  (`OPEN_GRACE_US`) so that a program's burst of writes all arrive
  before the first block is mixed. A smarter rule (mix the first block
  as late as the stream's watermark allows) would cost nothing.
- **Units play at 22,050 Hz, nearest frame**, whatever the program
  writes at: a 44.1 kHz stream is decimated without a filter. The unit
  settings should offer the rate and the HiFi (interpolating) mode.
- **ahi.device: a stream per opener overloads the server early.** Four
  device writers and two low-level programs (six streams) on a 68030/50
  made the server drop streams, where stock AHI (one stream per unit)
  played all six (`docs/phase6.md`, case 9f). Ideas: a unit mixes its
  openers into one stream above a count; cheaper mixing for the
  normal mode; the server's overload policy dropping the quietest stream
  rather than the newest.


- **(Done, `phase7.md` 10: 79,067 to 61,890 cycles a pass)** **The 8-bit output with dither is still C** (`ari_out_s8` with a dither
  state): the assembler stage covers the non-dither path only, so
  `DITHER YES` on Paula gets none of the output-stage gain
  (`phase7.md`, "Tuning log" 1). The xorshift step and the two noise values
  a frame are the cost to take out.
- **`bench/mixbench`, `bench/chmixbench` and `proto/ahicost` still run the
  C table** (`ari_mix_ops_c`), while the server, engine and `ahi.device`
  run `ARI_MIX_OPS_BEST`: the tuning gains show in `enginebench`, not in
  those until they take the table as an argument. Do it with the first
  mix-loop routine.
- **The mix loops not yet in assembler:** everything but the 16-bit
  stereo direct and linear loops (`phase7.md`, "Tuning log" 2 and 3):
  `ari_mix_s16_mono*` and `ari_mix_s8_*` (direct, linear and nearest);
  `ari_mix_s16_stereo_nearest` is done (`phase7.md` 11). Each is bit-identical work, with the
  comparison test already in place (`tests/test_mix_m68020.c`).
- **Paula's rate and the interpolating loop:** a stream "at 22,050 Hz" on a
  Paula output that is really 22,030 Hz is resampled, at three times the
  cost of the direct loop (`phase7.md`, "What the floor scenario is really
  running"). Rate snapping within a small tolerance is Simon's decision.
- **(Done, phase7.md 8)** **Store, not add, for the first stream:** the accumulator is cleared (5,900
  cycles a pass of 441 frames, `memset`) and then each stream adds to it. A
  first-stream "store" variant of each mix loop removes the clear and one
  load a sample; the `movem` clear alone saved under 1% (`phase7.md`, 5).
- **Meter scans are 16,000 cycles a pass** even in assembler (stride 4). A
  stride of 8, or scanning one pass in two, would halve it but changes the
  meter values (visible in `AriCtl LIST` and AriMixer): Simon's call.
- **Cut-down routines for slow machines (Simon's idea):** reduced-quality
  loops chosen by a setting or by the overload ladder, as `RATESNAP` and the
  nearest-frame loop already are: 8-bit-precision interpolation, skipping the
  gain multiply for unity-gain streams. They change samples, so Simon decides;
  not needed for the floor target (`phase7.md`, "Result").
- **ARI's `ahi.device` costs about twice stock AHI per program** (`phase7.md`,
  "The application corpus after tuning": Play16 18% direct, 35% through ARI;
  AmigaAMP 58% / 75%), and the corpus's three real programs at once do not
  fit on the 68060/50. The channel mixers use the C loops for 8-bit, mono and
  linear sources (only 16-bit stereo direct and linear are in assembler). The
  mono and 8-bit loops in assembler, and a store variant for them, are the
  first thing to try; bit-identical and compared against the C like the others.
  **Decision (Dec 2026): after 1.0.** 1.0 is the release to get ARI out for
  feedback; this and the other CPU leads continue afterwards.
- **Admission control from a measured budget (post-1.0; Simon's idea, Dec
  2026).** Refuse, or at least warn about, a stream the machine cannot carry,
  instead of letting it open and then be dropped silently by the overload
  ladder (which already protects the output and drops the newest first). Not
  keyed to the CPU model (`AttnFlags` gives the family, not the clock, and
  half the cost is the clients'): keyed to what this machine is observed to
  do.
  - *Calibrate:* a micro-benchmark that mixes real quanta through each loop
    (the `enginebench` passes: direct, interpolating, nearest, each source
    format, the output stage) into memory of the kind the output uses (chip
    for Paula, so the chip waits are in it), timed with `timer.device`'s
    EClock. Run at install (`Install-ARI` calls a small `AriBench`) or on the
    first start, result kept in `ENVARC:ARI/` with the CPU family it was taken
    on, and redone when that changes or on request (`AriCtl CALIBRATE`).
  - *Use:* the projected load of a stream is its calibrated microseconds a
    frame times the output's frames a second, summed over the streams on the
    output; at open, if it would pass a threshold (a `MAXLOAD` setting, say
    80%, off by default), warn through the module report and a reason on the
    stream (`ARIA_Reason`), or refuse with a distinct error for native clients.
    AHI programs cannot take a refusal, so for them it is a warning only.
  - *Also observed:* the server already times every pass (`overload.c`); the
    running figure can feed the same budget and show headroom in
    `AriCtl LIST` and AriMixer.
  - *Cautions:* calibrate when the machine is quiet (other tasks and the
    display's chip-RAM DMA both change it; measure under the current screen
    mode, or say so); timer resolution and caches make short runs noisy, so
    take the best of several; the clients' own CPU is not in the figure.
  - *Related:* `proposal.md` already lists a "performance guide with
    first-run calibration" for a later release; this is the same piece.
- **Selectable mixer profiles (post-1.0; Simon's idea, Dec 2026):** a `MIXER`
  setting per output naming a profile, as `ahi.device` already has plain and
  HiFi modes: `FULL` (default; today's loops, bit-identical to the C),
  `LITE` for slow machines (rate snap on, nearest-frame instead of
  interpolation, cheaper meters, perhaps 8-bit-precision interpolation, skip
  the gain multiply at unity), perhaps `HQ` later for fast ones, and `AUTO`
  picking by the calibration above. One knob instead of `RATESNAP`, the
  reduced-precision loops and the meter stride separately; `RATESNAP` stays
  as an override and `LITE` implies it. A profile is an ops table plus a few
  output flags, so the engine's table moves from `e->mix` to the output.
  `FULL` keeps the bit-identical gates; `LITE` gets its own golden vectors
  (`gen_vectors.py`) because its samples differ by design. Two or three
  named profiles, not a matrix. Depends on, and best done with, the measured
  admission control above.


## Forbid() tolerance, ARI against AHI

The question: does ARI, whose mixer is a separate task, cope worse than
AHI with programs that stop the OS? `scripts/forbidtest` measures it
(`bench/forbidspin`: a priority-0 task spins for N ms under `Forbid()` or
`Disable()`, then sleeps 100 ms, for 4 s, while a steady 1234 Hz tone
plays; Paula's channels captured per channel, a 1 ms window under 1% of
the peak counted as a gap and a change of over 45 degrees in the tone's
phase between 2 ms windows as a jump). ARI: `bench-030`, Paula 14-bit at
22,030 Hz, 10 ms quanta, `AHEAD` 2 (the default) and 4, AriPlay looping a
WAV. AHI: `ahi-030`, AHI 4.18's `paula.audio`, mode `00020001` (14 bit
stereo++) mixing at 22,030 Hz, `ahiclient tone` low-level with AHI's
default player rate. One configuration only; AHI's other modes, player
rates and its optional mixing task were not tried, and Forbid() was not
taken past 40 ms, so "more than 40 ms" is a lower bound for that setup. The jump
count skips windows next to silence, so it understates ARI's phase jumps
after a gap relative to AHI's replayed buffers.

**What AHI's Paula driver does** (read from `Drivers/Paula/paula_audio.a`
in the AHI 6.0 source, to learn the behaviour; nothing copied): the AUD0
hardware interrupt only writes the next chip buffer's pointers into Paula
and `Cause()`s a software interrupt (`p_PlaySoftInt`); that soft interrupt
calls the PlayerFunc, AHI's mixer and the 8/14-bit conversion into the
other half of a double buffer in chip RAM. The buffer is one player
period: `ahi.device` defaults `AHIA_PlayerFreq` to 50 Hz, so 20 ms, two
of them. The env variable `AHIpaulaMixTaskPri` can move the mixing to a
process instead, but the default is the soft interrupt. Software
interrupts run whatever any task has `Forbid()`-ed; only `Disable()`
holds them off.

| Disturbance (every ~100 ms, 4 s) | ARI AHEAD 2 (10 ms x 2) | ARI AHEAD 4 (10 ms x 4) | AHI paula.audio (20 ms x 2) |
| --- | --- | --- | --- |
| none | 0 gaps, 0 jumps, 0 underruns | 0 gaps, 0 jumps, 0 underruns | 0 gaps, 0 jumps |
| Forbid() 5 ms | 0, 0, 0 | 0, 0, 0 | 0, 0 |
| Forbid() 10 ms | 0, 0, 0 | 0, 0, 0 | 0, 0 |
| Forbid() 20 ms | 8 gaps (72 ms), 0 jumps, 9 underruns | 0, 0, 0 | 0, 0 |
| Forbid() 40 ms | 27 gaps (591 ms), 0 jumps, 65 underruns | 4 gaps (36 ms), 0 jumps, 4 underruns | 0, 0 |
| Disable() 5 ms | 0, 0, 0 | 0, 0, 0 | 0, 0 |
| Disable() 20 ms | 0 gaps, 36 jumps, 0 underruns | 0 gaps, 39 jumps, 0 underruns | 0 gaps, 2 jumps |

The comparison is not on equal buffering: AHI's 20 ms x 2 holds about
40 ms of audio, ARI's default 10 ms x 2 (plus the block playing) about
30 ms and `AHEAD 4` about 50 ms. Even so the result is clear: AHI's
output is untouched by a 40 ms `Forbid()`, because its mixer runs in a
software interrupt that `Forbid()` cannot stop; ARI's mixer is a task, so
a `Forbid()` longer than the audio mixed ahead is a gap, as Phase 0 found
(`phase0/paula-ring.md`), and `AHEAD 4` still loses 4 blocks to 40 ms. ARI
queues silence when it is behind (an underrun each); AHI, when it is
late, has Paula replay the buffer still in its registers (a phase jump,
no silence). Under `Disable()`, which stops interrupts too, neither
mixes: the figures there measure the interrupt's slack, one buffer, and
AHI's 20 ms buffer rides out a 20 ms `Disable()` where ARI's 10 ms block
is replayed on nearly every spin (36 jumps for 33 spins); `AHEAD` does not
help, since the interrupt, not the task, is what is held off. Note that
the client side is not in this test: AriPlay refills its stream from a
task too, but with a ring of its own, and a program that `Forbid()`s is
usually the one playing.

**Lead:** mix the Paula output from Paula's interrupt, as AHI's Paula driver does
and `toccata.audio` does below 128 frames (`phase3.md`; read from their
behaviour, not copied): the AUD0 handler (or a
software interrupt it `Cause()`s, so that the hardware interrupt stays
short) runs the engine's pass for the next block, and the server task is
left with the clients and the control port. That makes the Paula output
immune to `Forbid()` at any `AHEAD`, and `AHEAD` could then come down,
taking latency with it. The costs to weigh: a pass in interrupt context
cannot `Wait()` or take semaphores (the stream rings are already
lock-free, so the engine itself is a candidate), it runs above every task
including the server's own control path, and the mixing time is then
charged to interrupt time (12–13% of a 68030/50 here, more under load:
the overload ladder would need another signal than the task falling
behind). A cheaper half-step is a longer block for the interrupt's slack
alone (the `Disable()` row), which is what `QUANTUM 20` already gives at
the cost of latency.

## Hardware mixing cards (post-1.0 lead)

The question (2026-12-13): is there Amiga hardware that mixes voices itself,
so that ARI could hand it the mixing instead of doing it on the 68k? Web
survey, behaviour read from public sources only (no code copied). AHI's
driver ABI already has the shape: a driver that leaves `AHISF_MIXING` and
`AHISF_TIMING` clear in `AHIsub_AllocAudio` gets every channel call routed
to it (`AHIsub_LoadSound`/`UnloadSound`/`SetVol`/`SetFreq`/`SetSound`/
`SetEffect`, `AHIsub_Start`/`Stop`) and calls the client's PlayerFunc and
SoundFunc itself; `AHIsub_GetAttr(AHIDB_MaxChannels)` gives the voice count
(https://arp2.sourceforge.net/ahi/docs/ahi_sub.html). ARI's adapter refuses
exactly those modes today (`server/out_ahi.c`, "the card mixes in hardware").

| Card | Hardware voices | Exposure | Driver, licence | Status, install base |
| --- | --- | --- | --- | --- |
| **ZZ9000AX** (MNT; Zorro II/III, 48 kHz fixed) | 32 voices in the card's "voice engine": 8/16-bit mono samples uploaded once to a 16–32 MiB bank on the card; per-voice freq/vol, nearest/linear/cubic interpolation, anticlick ramps, soft limiter; one voice session at a time | AHI non-mixing modes `$CAFE0002`–`0004` ("Hardware mixing, 32 voices"), via `zz9k.library` rev 42+ and firmware 3.0; `AHIST_DYNAMICSAMPLE` refused (Play16, datatypes); PlayerFunc runs 160–320 ms ahead (engine lead ≥160 ms); 32 voices cost 2.6 ms per 20 ms tick on a 68060 (13%). Stereo++ `$CAFE0000/1` stay software | `zz9000ax.audio` 4.35, BlitterStudio fork, GPL-3.0-or-later (https://github.com/BlitterStudio/zz9000-drivers, `ahi/README.md`); v3.0.0-rc1 2026-12-07 with matching RC1 firmware; qualified on Zorro III only (https://github.com/BlitterStudio/zz9000-drivers/pull/223) | Confirmed, pre-release; a few hundred ZZ9000s at most, fewer AX |
| **AmiGUS** (Alinea, Zorro II 2025; PCMCIA Mini in beta) | 32-voice wavetable, 8/16-bit, 32 MB sample RAM, per-voice pan, loop points, ADSR, mixed at 192 kHz/24-bit (https://amiga.resource.cx/exp/amigus) | Registers (register-map .xlsx in the repo), used by HippoPlayer's "wavetable support" and CAMD; the AHI driver uses the card's *stream* interface, i.e. AHI mixes on the 68k | `AmiGUS.audio` LGPL-3.0, AHI 4.18 (https://github.com/necronomfive/AmiGUS-pub); no AHI hardware-mixing mode | Confirmed hardware, no AHI voice mode; new, small but growing |
| Delfina / Lite / Plus / 1200 (Petsoff, 1996–2001) | DSP56002 mixes: "infinite number of virtual AHI channels" (https://amiga.resource.cx/exp/delfinaplus) | `delfina.audio` 4.x + `delfina.library`, presumably non-mixing AHI modes (not verified) | Closed, © Petsoff; no source found | Rare, out of production |
| Vampire V4 / Apollo (SAGA "Arne" core) | Several DMA channels, 16-bit (count unconfirmed) | The AHI driver plays AHI's *mixed* buffer on "Arne channel 7" (SAGADriver readme, https://aminet.net/driver/other/SAGADriver.readme): software mixing | Apollo-Team, binary only | Niche; no AHI voice mode |
| Toccata, Prelude, Melody, Concierto, ES1370/FM801 (Mediator), MiSTer/MiST Minimig AHI, AudioPi (Emu68) | None: codec plays one stereo stream | Software-mixing AHI modes only | Various; Mediator and Prelude closed, AudioPi GPL-3 | Already covered by ARI's hosted-driver output |
| Emu68 HDMI audio (`emu68hdmi.audio`, Pi 4, Emu68 1.1+; README only, not tested) | None: the driver sums up to four AHI clients in software into one 48 kHz stereo stream (16-bit or 24-bit HiFi) | AHI V4 driver; DMA ring, 2 x 96 ms or 3 x 16 ms (about 30-50 ms at best) | GPL-3.0-or-later; small, single-maintainer, lightly tested | An HDMI output through the hosted-driver output; 48 kHz only, so ARI resamples. Not a mixing offload |
| Paula, Z3660, PiStorm/Emu68 itself | Paula: 4 voices, 8-bit, no AHI hardware mode shipped; Z3660: no audio found | — | — | Nothing to offload to |

**What it would mean for ARI.** Only the ZZ9000AX has a shipped AHI
hardware-mixing path today, and it is a *channel* model (sample uploaded
once, voice retriggered), not a *stream* model: ARI's streams are endless
rings, which is exactly what those modes refuse (`AHIST_DYNAMICSAMPLE`).
So the natural fit is not ARI's engine but `ahi.device`'s low-level
clients (trackers, games): a per-allocation "hardware voice" path that, on
an output of a new type, forwards `AHI_LoadSound`/`SetSound`/`SetVol`/
`SetFreq` to the card's voices (through the card's own AHI driver's
`AHIsub_*` calls, hosted non-mixing, or its library) instead of the channel
mixer, and falls back to the channel mixer when voices run out or a sound
is dynamic. Costs: a second allocation path in `ahi.device`; voice
budgeting across clients (one session per card, so ARI would own it and
sub-allocate the 32 voices); pan and master gain mapped to the card
(AmiGUS has per-voice pan, the AX does not advertise it); the AX's 160 ms
lead against ARI's 40 ms targets; sample uploads over Zorro II; and
nothing else that plays on that card can be mixed with it except through
the card's own Paula/line inputs. Gain: HippoPlayer-class programs at a
few percent of the CPU on the AX (and nothing on AmiGUS, if its wavetable
registers were driven directly, since it has no AHI voice mode).

**Recommendation.** Not for 1.x. Revisit when (a) the AX modes leave RC
and are qualified on Zorro II, or (b) AmiGUS gets an AHI hardware-mixing
mode or a documented voice library. Both are GPL/LGPL: read for behaviour,
never copy. Decisions for Simon: whether `ahi.device` should ever bypass
the server's mix (it breaks the "every program through one mixer" rule
and the meters), and whether a card for testing is worth buying first.

## From the first outside tester (A1200, A4000, 68060; Dec 2026)

- **Three streams on the stock A1200: even the stream that is never dropped
  breaks up.** The server's priority starves the clients: AriPlay cannot
  refill its ring while the server runs flat out. Beyond the two-stream floor
  target, so not tuned (see "do not shape ARI around the floor machine");
  worth a look at how an overloaded server yields to its clients (a
  guaranteed idle slice per second, or degrading earlier), and at the drop
  order, which should free CPU before the surviving stream underruns.
- **The server's priority stayed at 19 for the whole session** after a few
  underruns (some caused by copying files) at about 11% load on a 68060.
  Done: it steps down one level after 60 s without trouble
  (`PRI_DECAY_SECS`), never below a level raised to clear a task sharing the
  CPU. Not measured on real hardware; watch for a raise-and-decay cycle.
- **RATESNAP is now asked at install time** (default yes on a 68020, no
  otherwise); the engine default stays exact resampling.
