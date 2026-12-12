# Developer Guide

This is a walk-through of `ari.library`, the native interface of the ARI
audio server, for programs that want to play sound through it directly.
The API reference, `api.md` (in `Developer` in the archive, and
[in the repository](https://github.com/sidick/ari/blob/main/docs/api.md)),
has every call, tag, state and rule. The example client, `simpleplay.c`
(in `Developer/Examples` in the archive, `examples/` in the source), is
the code this guide describes.

A program that already plays through AHI needs no change: through ARI's
own `ahi.device` (or `ari.audio` chosen in AHI prefs) it plays through
ARI as it is. Use the
native interface when you want what AHI does not give: your own stream
with a name the user sees in AriCtl and AriMixer, its gain kept by name
across runs, its state (playing, silenced because another program has
Paula, dropped under overload), and the control side: listing and
setting every stream and output, and hearing about changes.

## What you need

- The headers: `libraries/ari.h` (types, tags, errors), and the
  `proto/`, `inline/` and `clib/` headers made from `sfd/ari_lib.sfd`.
  `fd/ari_lib.fd` is there for compilers that make their own stubs or
  pragmas from an fd file (fd2pragma for SAS/C or VBCC).
- With m68k-amigaos-gcc the proto header calls the library inline, so
  there is no link library.
- A 68020 or better, like ARI itself. Your program may be built for any
  CPU, but ARI will not be running on a 68000.

Building the example with m68k-amigaos-gcc:

```
m68k-amigaos-gcc -m68020 -O2 -noixemul -I Developer/include \
    simpleplay.c -o SimplePlay
```

Open the library like any other. Version 1 is the 1.0 interface;
version 2 adds `AriStartServer()` and Ctrl-C breaking a waiting write or
drain. Opening the library does not need the server to be running.

```c
struct Library *AriBase;

AriBase = OpenLibrary(ARINAME, 2);
```

## Playing a stream

A stream is your program's sound: one format and rate, a ring buffer in
the server, and a set of attributes (gain, pan, mute, output, priority)
that you and the user can change while it plays.

```c
LONG err;
struct AriStream *s = AriOpenStream(ARIA_Format, ARIFMT_S16_STEREO,
                                    ARIA_Rate, 22050,
                                    ARIA_Name, (ULONG)"SimplePlay",
                                    ARIA_Error, (ULONG)&err,
                                    TAG_DONE);
```

- **Format and rate** are required: 8 or 16-bit, mono or stereo, signed,
  interleaved left first, big-endian as the 68k stores them, at any rate
  from 4,000 to 96,000 Hz. The server converts to each output's rate.
- **Name** it. The user sees it in `AriCtl LIST` and AriMixer, and a
  gain saved for that name (`AriCtl SAVE`) is applied when the stream
  opens, unless you pass `ARIA_Gain` or `ARIA_Mute` yourself. Without a
  name the stream is known by your program's.
- **Output**: leave it out for the default output, which is what the
  user expects. `ARIA_Output` takes an output's ID.
- **Buffering**: `ARIA_BufferMs` sets the ring's length. The default is
  two mix passes (about 20 ms), right for a game or a tracker that wants
  low latency; a file player can ask for 250 ms and ride out slow disks.
- If the server is not running, opening a stream starts it (from
  `C:ARI`, waiting up to two seconds), so a process must open it, not a
  plain task.

`AriOpenStream()` returns NULL on failure, with the reason in `err`;
`AriErrorText(err)` gives it in English.

### Writing

The simple way is to let the library wait for room:

```c
n = AriWriteStream(s, buf, frames, ARIWF_WAIT);
```

It returns the frames written, all of them unless Ctrl-C broke the wait
(then it returns what it took, or `-ARIERR_BREAK` if nothing), or a
negative error, `-ARIERR_CLOSED` if the server closed the stream (when
forced to quit). A loop of these runs exactly as fast as the server
plays.

Without `ARIWF_WAIT` the call takes what fits and returns at once, 0 if
the ring is full. Then wait for `s->as_SignalMask`, which the server
signals when the ring falls below its watermark (half the ring unless
`ARIA_WatermarkMs` says otherwise), alongside your other signals:

```c
sigs = Wait(s->as_SignalMask | SIGBREAKF_CTRL_C | window_sigs);
```

To avoid a copy, `AriGetWriteBuffer(s, &ptr, &frames)` hands you the
largest free stretch of the ring itself; fill some or all of it and
publish it with `AriCommitWrite(s, n)`. AriPlay works this way, decoding
straight into the ring.

### Ending

`AriDrainStream(s, 0)` waits until everything you wrote has been heard;
`AriCloseStream(s)` then frees the stream. Closing without draining
stops at once, cutting off whatever was still buffered. With
`ARIDF_NOWAIT` the drain only marks the end, and the stream's state
becomes `ARIS_DRAINED` once it has played out.

A stream belongs to the task that opened it: only that task writes to
it and closes it. If your program exits without closing, the server
notices the task has gone and closes the stream for you, but close it
yourself.

### Running dry

If you stop writing, the stream underruns: it falls silent, its state is
`ARIS_UNDERRUN`, and it picks up again when you write. Nothing is padded
into the ring for you. `ARIA_Underruns` counts how often it happened.

## Asking about a stream

Every stream and output has an ID (`s->as_ID` for your stream), and
attributes read with `AriGetAttrs()`:

```c
ULONG state, latency;

AriGetAttrs(s->as_ID, ARIA_State, (ULONG)&state,
                      ARIA_Latency, (ULONG)&latency,
                      TAG_DONE);
```

- `ARIA_State`: `ARIS_PLAYING`; `ARIS_SILENCED` when its output has lost
  the hardware (another program took Paula, or the user released it) and
  the stream plays on unheard; `ARIS_DROPPED` when overload has silenced
  it.
- `ARIA_Latency` is the time, in microseconds, from a write now to it
  being heard. `ARIA_Position` counts the frames played since the open,
  for keeping pictures in step with sound.
- String attributes (`ARIA_Name`, `ARIA_Owner`, an output's
  `ARIA_Reason`) are copied into your buffer, whose size comes before
  them in the same list as `ARIA_BufferLen`.

`AriSetAttrs()` changes what can be changed: gain (Q12, `ARI_GAIN_UNITY`
is 4096), pan, mute, priority, output (which moves the stream), a
stream's `ARIA_Name` (a player can rename its stream after the track it
is playing), and on an output its master gain and mute, and
`ARIA_Release`. These are the
user's controls too: a player should set its stream's gain only when its
own user asks it to.

## Hearing about changes

To be told instead of polling, register a notification:

```c
APTR n = AriAddNotify(ARIN_Task, (ULONG)FindTask(NULL),
                      ARIN_SignalBit, bit,
                      ARIN_Events, ARINF_STATE,
                      ARIN_Types, 1UL << ARIOT_STREAM,
                      TAG_DONE);
```

With a task and a signal bit you are only signalled and re-read what you
need; with `ARIN_Port` you get an `AriNotifyMessage` saying what
changed, which you must reply. A slow client is never flooded: events
that come while a message is out are merged into the next one. Remove
the notification with `AriRemNotify()` before you free the port or the
signal. `ARINF_QUIT` tells you the server is going away.

AriPlay uses this to say when it is not being heard: it asks for
`ARINF_STATE` on streams, and each time compares its stream's state with
`ARIS_SILENCED`.

## Controlling the server

Everything AriCtl and AriMixer do goes through the same calls, so a
program can do it too. Enumerate objects with `AriNextObject()`:

```c
ULONG id = 0;
LONG err;

while ((id = AriNextObject(ARIOT_OUTPUT, id, &err)))
    ...;
if (err)
    ... /* the server is not running, or another error */
```

Enumeration is by ID, so it survives objects coming and going between
calls. An output that could not be opened is still listed, in
`ARIS_FAILED` or `ARIS_REFUSED`, with its `ARIA_Reason`. Only opening a
stream, or `AriStartServer()`, starts the server; the other calls fail
with `ARIERR_NOSERVER` if it is not running.

## Things to get right

- Check every error. Writes and drains can fail with `ARIERR_CLOSED` at
  any time, if the user forces the server to quit.
- Don't keep the stream's ring or `struct AriStream` after closing it.
- Don't write to a stream from a task other than the one that opened
  it, and don't hand the stream to another task.
- Give the server real time: write in chunks of a mix pass or more,
  not a few frames at a time.
- Respect the user's settings: don't reset gain, mute or output that the
  user may have changed in AriMixer.

## Compatibility

The library's function offsets, the tags, values and structures in
`libraries/ari.h` are frozen from 1.0; later versions only add. A
program built for version 1 runs on every later library. Ask for the
version whose features you use, and check `AriBase->lib_Version` if you
can do without a newer feature. Tags reserved for later releases
(recording, compressed streams, plugins) are accepted now only with the
values that mean what 1.0 does anyway; see `api.md`.
