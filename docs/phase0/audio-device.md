# audio.device allocation, stealing and locks

Purpose: confirm the model the proposal took from recall ("Software that uses
Paula without asking": low precedence, theft detected through a lock
request, re-acquisition) on real Kickstart code.

## Method

`proto/adprobe/adprobe.c`, two processes: A holds all four channels, B
allocates all four. Scenarios in `proto/adprobe/scenarios`, run with:

```sh
scripts/machine run bench-030 Execute ARI:amiga/proto/adprobe-scenarios
```

Machine `bench-030` (Kickstart 3.2 / OS 3.2.2, 68030/50, Copperline 1.2.0).
Times are E-clock milliseconds, shared by both processes. B always sets
`ADIOF_NOWAIT`. Error codes from the NDK's `devices/audio.h`:
`ADIOERR_NOALLOCATION` −10, `ADIOERR_ALLOCFAILED` −11,
`ADIOERR_CHANNELSTOLEN` −12.

## Results

| # | A (holder) | B (thief) | What happened |
| --- | --- | --- | --- |
| 1 | −50, `ADCMD_LOCK` sent, frees 500 ms after the steal | 0 | A's lock replied −12 at once (1 ms). B's allocation was **held for 502 ms**, until A freed. A then reallocated with its old key, waiting; it got all four channels back 301 ms later, the moment B freed |
| 2 | −50, lock | −50 (equal) | B failed at once with −11. A undisturbed |
| 3 | −50, **no lock** | 0 | B got the channels at once (0 ms). A was not told. A's next command (2 s later) failed with −10, and its `io_Unit` mask came back 0 |
| 4 | 127, lock | 126 | B failed at once with −11 |
| 5 | −50, lock, frees **3 s** after the steal | 0 | B's allocation was held for **3002 ms**, despite `ADIOF_NOWAIT`. A got the channels back when B freed |

All five agree with the RKRM Devices chapter (3rd edition, "Allocation and
Arbitration" and `ADCMD_LOCK`), including point 3 of its lock outline: the
thief's `ADCMD_ALLOCATE` is suspended regardless of `ADIOF_NOWAIT` until the
holder frees.

## What this means for ARI's Paula driver

- **The proposal's model is confirmed.** Allocate at a low precedence, keep an
  `ADCMD_LOCK` outstanding, and treat its reply as "stop now".
- **The lock is mandatory, not optional.** ARI's Paula driver writes the
  hardware registers directly. Without a lock (scenario 3) a thief gets the
  channels with no notice to ARI, and both would drive Paula at once until
  ARI's next `audio.device` command failed.
- **ARI must free fast.** The thief is blocked, `ADIOF_NOWAIT` or not, for as
  long as ARI takes to free (scenario 5: 3 s of delay became 3 s of blocking).
  A program that expects `ADIOF_NOWAIT` to return quickly would hang that
  long. Target: stop Paula DMA and send `ADCMD_FREE` within one mix quantum
  (20 ms) of the lock reply. The lock reply should wake the server's main
  loop like any other signal; nothing in the free path may wait on clients.
- **Getting the channels back** works as the proposal assumed: reallocate
  with the same key and without `ADIOF_NOWAIT`. The request waits and
  completes as soon as the other program frees. While waiting, ARI's Paula
  output is unavailable; streams on it follow the proposal's overload and
  "release Paula" handling.
- **Equal precedence never steals** (scenario 2). A program allocating at the
  same precedence as ARI fails rather than taking Paula.
- **Choice of precedence.** The RKRM's suggested table puts background music
  at −100 to −80, sound effects at −70 to −50 and music programs at −50 to 50.
  Proposed for ARI: **−90**, so any program using `audio.device` for music or
  effects takes Paula from ARI, while ARI still outranks the "silence" level
  (−128). To be confirmed in the Paula prototype and listed as a prefs
  setting.

## Not covered

- Programs that write Paula's registers without `audio.device` at all
  (games, demos, most module players): unchanged, as the proposal says; no
  allocation is involved, so nothing can detect them.
- Partial steals (B asking for one channel). ARI allocates all four for the
  14-bit modes; a partial steal still replies the lock, and the driver stops
  all four. To check in the Paula prototype that the lock reply names which
  channels went.
