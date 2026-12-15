# ARI API, version 2

The native interface of the ARI audio server: `ari.library` for clients,
the stream ring, notifications, and the output driver interface. Headers:
`include/libraries/ari.h` (public), `include/ari/driver.h` (drivers),
`sfd/ari_lib.sfd` (functions), `include/ari/private/protocol.h`
(library to server, private).

**Frozen from 1.0:** function offsets and signatures in the SFD; every tag,
error, type, format and flag value in `libraries/ari.h`; the client-visible
fields of `struct AriStream`; the layouts of `struct AriRing`,
`struct AriNotifyMessage` and the driver interface's structures. Later
versions only append: new functions after the last one, new tags and
values, new structure members at the end, announced by a version or size
field. Reserved tags (`ARIA_Direction` and the rest) are accepted by 1.0
when their value means what 1.0 does anyway (playback, no input, not
compressed, no plugin, no hook) and refused with `ARIERR_BADTAG`
otherwise; `ARIA_Requirements` and `ARIA_Role` are hints and are
ignored. Unknown tags are ignored, as usual for tag lists. Tag ranges:
`ARIA_` from `ARIA_Dummy` + 1 to + 0xfff, `ARIN_` from `ARIN_Dummy`
(`ARIA_Dummy` + 0x1000) + 1 to + 0xfff.

## Conventions

- Calls that take options take a tag list (`...A` form, plus a varargs
  form). Tag data is `ti_Data` (a `ULONG` on 68k).
- Objects are named by a 32-bit ID, never 0, unique for the server's
  lifetime. A stream's ID is also in `as_ID`.
- Every structure the server and a client share starts with a version.
- Gain is Q12 (`ARI_GAIN_UNITY` = 4096 = 0 dB, up to 32767). Pan is a
  balance from `ARI_PAN_LEFT` (−4096) to `ARI_PAN_RIGHT` (4096): at centre
  both sides keep full gain; towards one side the other side fades
  linearly.
- Samples are signed, interleaved left first, in native byte order.
  1.0 accepts 8- and 16-bit mono and stereo at any rate from 4,000 to
  96,000 Hz; 32-bit and float are reserved.
- Errors: functions that return a pointer or a count report errors
  through an `ARIA_Error`/`ARIN_Error` tag or an error pointer
  (`AriNextObject`); `AriWriteStream` returns a frame count or a negative
  `ARIERR_` code; the other `LONG` functions return 0 or an `ARIERR_`
  code. `AriErrorText()` gives English text.
- Callbacks, when they come, use `struct Hook` (`ARIA_Hook` is reserved).
  1.0 notifies only by message or signal.

## The server

The server program is `C:ARI`. It may be started from the startup
sequence or by hand; otherwise `AriOpenStream()` starts it when it is not
running, as does `AriStartServer()` (version 2), which returns 0 or an
`ARIERR_` code. Starting needs a process (a plain task cannot run a
program) and waits up to 2 s for the server's port. Other calls never
start it and fail with `ARIERR_NOSERVER`; opening the library does not
need the server. `ari.audio` starts it when an AHI program allocates one
of its modes, so that program's first allocation may take up to 2 s. The
server starts in `SYS:`, so it holds no lock on the caller's directory.

The server runs at priority 10, and while streams are open it raises
itself as other tasks compete (docs/phase4.md, "Application corpus").

**Settings** come from the command line, else from `ENV:ARI/Settings`
(the server's keywords, one per line), else the defaults.
`ENV:ARI/Streams` keeps settings per stream name (`"name" GAIN=80
MUTE=NO`): a stream opened with that `ARIA_Name`, or without a name by an
owner of that name, gets them unless it gave its own `ARIA_Gain` or
`ARIA_Mute`. Names match ignoring case, by their first 31 characters. The format is in
`core/include/ari/core/prefs.h` and the user guide. The server watches
both files: stream settings apply to streams opened afterwards, `HOLD`,
`DITHER`, `RATESNAP` and `DEBUG` at once, the rest at the next start.

**The event log** (`DEBUG`, or the environment variable `ARIDEBUG`; user
guide, "Reporting a problem") is the server's and `ahi.device`'s, not
the library's: a client logs nothing and sees nothing of it. The server
decides whether it is on and, while it is, publishes a ring in memory
(`core/src/log.c`) as the public semaphore `ARI log`
(`include/ari/private/logfile.h`, private); the server and `ahi.device`
put lines into it under `Forbid()`, and a logger process of the server's
alone writes the file. Off, it costs one flag test where an event would
be logged; the mixing task never does I/O for it.

**Outputs that fail.** An `OUTPUT` that cannot be opened stays listed as
an output in `ARIS_FAILED` or `ARIS_REFUSED` with `ARIA_Reason`, and the
server runs on with the others; it quits only if none opens.

**Stack** (`docs/stack.md`). The server runs on a stack of its own, 16 KB,
whatever it was started on (it moves at start if the Shell's is smaller),
and paints it, so `ARIA_StackSize` and `ARIA_StackUsed` give its size and
the most of it used so far; `AriCtl REPORT` prints them and the server's
exit line says the same. `ari.library`'s functions run on the caller's
stack and need little of it: at most 200 bytes, measured, but for
`AriStartServer()` and an `AriOpenStream()` that finds no server running,
which start the program through `SystemTagList()` and need about 600. A
client with the Shell's default 4 KB has room to spare. ARI's `ahi.device`
likewise runs AHI's calls on the caller's stack: most need under 400
bytes; `AHI_AllocAudio()` and `OpenDevice()` on a unit read
`ENV:ARI/Units` and may start the server, and need up to 2 KB; the mode
requester lays its window out on the caller's stack, as stock AHI's
does. A program that calls either with a very small stack should give
itself 4 KB.

## Streams

```c
struct AriStream *s = AriOpenStream(
    ARIA_Format, ARIFMT_S16_STEREO,
    ARIA_Rate, 44100,
    ARIA_Name, (ULONG)"my player",
    ARIA_Error, (ULONG)&err,
    TAG_DONE);
```

Open tags: `ARIA_Format` and `ARIA_Rate` (required), `ARIA_Name`,
`ARIA_Output` (0 = default), `ARIA_BufferMs` and `ARIA_WatermarkMs`,
`ARIA_Priority`, `ARIA_Gain`, `ARIA_Pan`, `ARIA_Mute`, `ARIA_Error`.

- **Buffering.** The stream's ring holds `ARIA_BufferMs` of audio,
  rounded up so its size is a power of two; the server's default is two
  mix quanta. The default watermark is half the ring. The library
  allocates one signal in the opening task (`as_SignalMask`); the server
  signals it when the ring holds less than the watermark. A stream belongs
  to the task that opened it, and only that task may write to it or close
  it.
- **Writing.** `AriWriteStream(s, buf, frames, flags)` copies in as many
  frames as fit and returns how many it took (0 if the ring is full), or
  −`ARIERR_CLOSED` once the server has closed the stream; with
  `ARIWF_WAIT` it waits until all are written. For no copy,
  `AriGetWriteBuffer(s, &ptr, &frames)` returns 0 and the largest
  contiguous free space in the ring (`frames` may be 0), or an `ARIERR_`
  code; `AriCommitWrite(s, n)` publishes `n` frames of it.
- **Playback** starts with the first mix pass after data arrives. If the
  ring runs dry the stream underruns (`ARIS_UNDERRUN`, `ARIA_Underruns`
  counts them) and resumes when written to; it is not padded with silence
  in the ring.
- **Ending.** `AriDrainStream(s, 0)` waits until everything written has
  played: the stream stays `ARIS_PLAYING` until the output has played its
  last frame (by the output's latency), then becomes `ARIS_DRAINED`. With
  `ARIDF_NOWAIT` it marks the end and returns.
  `AriCloseStream()` stops at once.
- **Ctrl-C** (version 2) breaks a waiting `AriWriteStream()` or
  `AriDrainStream()`: the write returns the frames it took, or
  −`ARIERR_BREAK` if none; the drain returns `ARIERR_BREAK`. The break
  signal is consumed: the error is how the caller hears of it.
- **Latency** (`ARIA_Latency`) is the time from a write now to it being
  heard: what is buffered in the ring plus the output's latency.
- **Position** (`ARIA_Position`) counts frames played since the open:
  frames mixed, less those still in the output's buffers. No output
  reports exactly when a frame is heard, so the second part is estimated
  from the output's latency; for a hosted AHI driver, whose interface has
  no position call, the estimate is coarser (about one driver buffer).

## Objects and attributes

```c
ULONG id = 0;
while ((id = AriNextObject(ARIOT_STREAM, id, NULL)))
    AriGetAttrs(id, ARIA_Gain, (ULONG)&gain, TAG_DONE);
```

`AriNextObject(type, previd, &err)` returns the next ID of that type
after `previd` (0 starts), in ID order, so enumeration survives objects
coming and going; it returns 0 at the end or on an error, which it stores
in `err` (may be NULL), so "no objects" and "no server" differ.
`AriGetAttrsA` fills each tag's `ti_Data` pointer and returns how many it
understood, and reports errors through `ARIA_Error` in the same list; string attributes are copied into a buffer of
`ARIA_BufferLen` bytes given earlier in the same list (the last one
before it, so strings of different lengths can share a list).
`AriSetAttrsA` changes the settable ones (gain, pan, mute, priority,
output, name, release) and fails with `ARIERR_READONLY` on others.

| Attribute | Streams | Outputs |
| --- | --- | --- |
| `ARIA_Name` | get, set | get |
| `ARIA_Format`, `ARIA_Rate` | as opened | the mix format and true rate |
| `ARIA_Gain`, `ARIA_Mute` | get, set | get, set: the master |
| `ARIA_Pan` | get, set | — |
| `ARIA_PeakLeft`, `ARIA_PeakRight` | after gain | after master gain |
| `ARIA_Output` | get, set (moves the stream) | — |
| `ARIA_Priority` | get, set | — |
| `ARIA_Latency`, `ARIA_Position` | get | latency of the output |
| `ARIA_Underruns` | get: passes that found the ring empty | get (version 2): times the hardware found nothing mixed |
| `ARIA_State` | `ARIS_WAITING` … `ARIS_SILENCED` | `ARIS_ACTIVE`, `FAILED`, `REFUSED`, `STANDBY`, `RELEASED`, `TAKEN` |
| `ARIA_Release` | — | get, set |
| `ARIA_Default`, `ARIA_Reason`, `ARIA_Quantum`, `ARIA_Degraded` | — | get |
| `ARIA_Passes`, `ARIA_MixMs`, `ARIA_Missed`, `ARIA_Uptime` | — | get (version 2) |
| `ARIA_StackSize`, `ARIA_StackUsed` | — | get (appended after 0.9.0) |
| `ARIA_Owner` | the opening task's name; for a Shell command, the command's | — |

**Report figures** (version 2, appended for `AriCtl REPORT`; read-only,
outputs only, a server before version 2 leaves them unfilled and
`AriGetAttrsA` does not count them). `ARIA_Passes` is the mix passes run
for the output and `ARIA_MixMs` the milliseconds they took together, so
`MixMs / (Passes × quantum / rate)` is the share of real time spent
mixing. `ARIA_Underruns` on an output counts the times the hardware
played a block nothing had been mixed into, `ARIA_Missed` the buffers a
hosted AHI driver played that the server never filled; an output with no
hardware to count (the null and file outputs), or one that is not
running, leaves both unfilled and uncounted, and `ARIA_Passes` and
`ARIA_MixMs` are unfilled for an output that is not running. `ARIA_Uptime`
is the seconds since the server started, the same on every output, as are
`ARIA_StackSize` and `ARIA_StackUsed` (appended after 0.9.0: a 0.9.0
server leaves them unfilled), the server task's stack in bytes and the
most of it used since it started ("Stack", above).

Peak meters run from 0 to 32767 with a release of about 20 dB per second.

**Overload.** The server times each mix pass against the time its
quantum plays for. After three passes in a row over 75% it degrades one
level, in a fixed order: level 1 turns linear resampling into
nearest-sample; each level above drops one more of the lowest-priority
streams (`ARIS_DROPPED`: silent, still consuming its ring; equal
priorities drop the newest first). The highest-priority stream is never
dropped, so an output does not go silent for overload alone. After 100
passes in a row under 40% it recovers one level. The dropped set is
recomputed every pass, so a priority change or a new stream takes effect
at once. `ARIA_Degraded` on the output reports the level.

**Losing the hardware.** An output that drives hardware another program
can take (Paula, or a sound card through its AHI driver) has three more
states. `ARIS_STANDBY`: it freed the hardware after a hold time with no
streams, and takes it back when a stream opens. `ARIS_TAKEN`: another
program has it (for Paula, an `audio.device` allocation at a higher
precedence; for a card, an AHI program, which keeps it until it frees
it). `ARIS_RELEASED`: freed on request,
by setting `ARIA_Release` to TRUE, until it is set to FALSE again. In
`TAKEN` and `RELEASED` the output keeps mixing in real time and discards
the result: streams keep consuming their rings, so writes and drains
never stall, and each playing stream reports `ARIS_SILENCED` instead of
`ARIS_PLAYING`. A client that wants to know it is not being heard asks
for `ARINF_STATE` on its stream: it gets one when it is silenced and one
when it is heard again. `ARIA_Reason` on the output says why.

## Notification

```c
APTR n = AriAddNotify(ARIN_Port, (ULONG)port,
                      ARIN_Events, ARINF_ADDED | ARINF_REMOVED | ARINF_CHANGED,
                      TAG_DONE);
```

With `ARIN_Port` the server sends `struct AriNotifyMessage`s, which the
client must reply. While one is outstanding, further events for that
handle are merged into the next message (`anm_Events` ORed,
`anm_Count` added, `anm_ID` 0 if more than one object changed), so a slow
client is never flooded. With `ARIN_Task` and `ARIN_SignalBit` it is only
signalled, and re-reads what it needs. `ARINF_QUIT` is the last event a
handle gets; `AriRemNotify()` is still called.

## Client and server lifetime

- The server allocates and owns every ring; a client holds a handle.
- Every stream and notify handle records its opening task, by address,
  stack bounds (`tc_SPLower`, `tc_SPUpper`) and identity: for a Shell
  process the command it is running (`cli_Module` and the command's
  name), for another process its `pr_SegList`, for a task its name. A
  new task that reuses the address does not pass as the old one, nor
  does a Shell's next command, unless it is the same command run again
  (then the first one's handles are closed once another command runs). A
  Shell command that changes its name (`SetProgramName()`) after opening
  a stream or notification is taken for gone.
  A task with its identity on another stack is the same task (OS 3.2's
  `layout.gadget` lays out and draws on a stack of its own); the stack
  bounds decide only when the identity is null. Immediately before each
  signal or notification message, and once a second for every handle,
  the server checks under `Disable()` that the task is still in exec's
  task lists; streams and handles of tasks that have gone are closed and
  their rings freed. A client must call `AriRemNotify()`
  before deleting the port it gave. A client that crashes while writing
  a ring can still corrupt that ring.
- The server never frees a ring whose owning task still exists unless that
  task closed the stream. It refuses to quit while streams are open unless
  forced; forced, it marks every open ring `ARIRF_CLOSED`, sends
  `ARINF_QUIT`, and leaves those rings to their clients: `AriCloseStream()`
  on a ring marked closed frees it. Writes and drains on a closed stream
  fail with `ARIERR_CLOSED`.

## The ring

`struct AriRing` (in `libraries/ari.h`) is written only by `ari.library`
and the server. Positions are free-running byte counts; each index has one
writer (the client owns `ar_Write` and `ar_ClientFlags`, the server `ar_Read` and
`ar_ServerFlags`), and each side stores its data before advancing its
index, so no locking is needed. On 68k an aligned 32-bit store is atomic
with respect to task switches and interrupts. The fill is
`ar_Write - ar_Read`; the free space is `ar_Size - fill`. A drain sets
`ARICF_DRAIN` in `ar_ClientFlags` after the last write: the stream ends at
`ar_Write`, and the server sets `ARIRF_DRAINED` once it has played it.

## Client and server protocol (private)

`ari.library` sends a `struct AriCommand` (`include/ari/private/protocol.h`)
to the public port `ARI` and waits for the reply on a port of its own.
Commands: open, close, next, get, set, add and remove notify, quit.
Writes and drains need no command: the library works on the ring and
waits on the stream's signal. The server reads the caller's tag lists in place and copies what it
keeps. A version mismatch fails with `ARIERR_VERSION`.

## Driver interface

`include/ari/driver.h`. An output driver is a `struct ari_driver_ops`:

- `open`: given the requested rate and quantum and a wake function, it
  returns its true rate, block size, latency and the sample layout it
  wants mixed (16-bit stereo, split 8-bit, or Paula 14-bit planes).
  Failures come back as failed or refused with a reason, which clients
  see as the output's `ARIA_State` and `ARIA_Reason`.
- `start`, `stop`, `close`.
- `get_block` gives the next free block (or none yet) and `commit` hands
  it over. The driver calls `wake` (from any context, interrupts
  included) when it can take another block; the server then fills every
  free block.
- `latency_us` reports the current latency for `ARIA_Latency`.
- `control` (NULL for a driver whose hardware cannot be taken away):
  the server asks for the driver's state after every wake (active,
  standby, released or taken, with a reason), tells it how many streams
  the output has (for the hold time), and passes on `ARIA_Release`. A
  driver without the hardware still takes blocks in real time and
  discards them. It also reports how often the hardware found nothing
  mixed (underruns) and how often it played a buffer it was not given
  (missed buffers, from the AHI adapter), which the server prints when it
  quits.

All calls come from the server's mix task, and none may wait for long:
the server feeds every output from that one task. Mixing never happens in
an interrupt. In 1.0 the null, file and Paula drivers are built into the
server, and so is the adapter for hosted AHI drivers, behind this same
interface (`docs/phase3.md` in the repository). The server runs several outputs at
once, one per `OUTPUT` argument.
