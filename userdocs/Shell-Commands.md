# Shell Commands

Three Shell commands: `ARI`, the server; `AriCtl`, which lists and
controls everything; and `AriPlay`, a player for sound files.

## ARI, the server

```
ARI OUTPUT/K/M,RATE/N,QUANTUM/N,FILE/K,MODE/N,AHEAD/N,HOLD/N,
    PRECEDENCE/N,DITHER/S,RATESNAP/S,DEBUG/K
```

The server is one program; a second copy says `ARI: already running`
and quits. Its keywords are those of the `Settings` file in the
[Settings Reference](Settings-Reference.md), and a keyword on the command
line overrides the file. `FILE` names the file output's file; `DITHER` and
`RATESNAP` are switches. `OUTPUT` may be given several times, one output each; see
[Outputs](Outputs.md). `DEBUG` turns the event log on (`DEBUG=YES` for
`T:ARI.log`, or a path) or off (`DEBUG=NO`); see
[Reporting a problem](Troubleshooting-and-FAQ.md#reporting-a-problem).

### Starting

Normally you do nothing. When a program opens a stream, when `AriCtl
START` is run, or when an AHI program uses an ARI mode, `ari.library`
starts `C:ARI` if it is not running and waits up to two seconds for it.
Started this way the server runs in `SYS:` with no window, so what it
prints goes nowhere.

To see its messages (which outputs opened, calibration found, settings
changed, priority changes, the report when it quits), start it yourself
from a Shell, with a command line if you want one:

```
Run ARI
Run ARI OUTPUT=ahi:0x000A0003,44100 OUTPUT=paula
```

To have it running from boot, put `Run >NIL: C:ARI` in `S:User-Startup`,
which the installer offers to add. The first sound of the day then does
not wait while the server starts, and Paula is ARI's from the start.
Idle, the server holds no hardware and uses almost no CPU.

### Stopping

`AriCtl QUIT` stops the server when no streams are open. With streams
open it is refused, and so is Ctrl-C in the server's own Shell, because
the programs playing would lose their sound.

`AriCtl QUIT FORCE` stops it anyway. Programs with streams open are told
the server has gone: a native program gets an error on its next write,
and an AHI program (through ARI's `ahi.device` or `ari.audio`) plays on
unheard until it stops by itself, so the machine carries on. Start the server again and restart
the programs.

When it quits, the server prints a report: how many mixing passes it
ran, how long it ran and how much of that time was spent mixing, and for
each hardware output how many times it ran dry (underruns) and, for a
card, how many buffers the driver played that ARI never filled (missed
buffers). Zero on both is what a healthy run looks like.

### Priority

The server's task runs at priority 10. While streams are open it raises
itself above tasks that compete with it for the CPU, to 11 at once and
higher if an output still falls behind, but never to 20 or above, where
`input.device` runs, so a heavy mix cannot freeze the mouse pointer.
Each change is printed (`ARI: priority 11, above "..." at 10`). It goes
back to 10 when the last stream closes. The task that mixes for an AHI
program (in ARI's `ahi.device`, or in `ari.audio`) runs at 60, so AHI
programs win when the CPU runs short, as they do under AHI itself.

## AriCtl

`AriCtl` lists outputs and streams, sets their gain, pan and mute, moves
streams between outputs, saves stream settings, frees and retakes the
hardware, starts and stops the server, and writes the bug report.

```
AriCtl NAME,ID/K/N,GAIN/K,MASTER/K,MUTE/K,PAN/K/N,SET/S,LIST/S,SAVE/S,
       USE/S,START/S,WATCH/S,RELEASE/S,RESUME/S,QUIT/S,FORCE/S,OUTPUT/K,
       REPORT/S
```

### Naming what to control

`NAME` is a stream's name, or an output's. A stream is usually named
after the program that opened it (`AriPlay` uses the file name); a
stream with no name is matched by its owner's name, the task that opened
it. Every stream with that name is controlled together, which is what
you want when a program has several. If no stream matches, the name is
tried as an output's. Names match ignoring case, by their first 31
characters.

Paula's output is named `paula`. A card output is named after its AHI
mode, with spaces and a colon in it, so put it in double quotes, or use
its ID:

```
AriCtl "Toccata:16 bit stereo++" MASTER=50
AriCtl ID=1 MASTER=50
```

`ID=n` picks one object, stream or output, by the number shown in the
list. IDs are unique while the server runs, so an ID is never reused for
something else.

### Listing

```
AriCtl
AriCtl LIST
AriCtl AmigaAMP
AriCtl ID=1
```

With nothing else to do, `AriCtl` lists every output and, under each,
the streams playing on it. A name or ID alone lists just that. `LIST`
with a setting lists after setting.

An output line (one line on the screen; wrapped here):

```
output 1 paula (default): active, 22030 Hz, 10 ms quantum, gain 100%,
  peak 42%/40%
```

An output that could not be opened shows its state and the reason
instead: `output 2 ahi:0x000A0002: refused: mode 0x000a0002 is mono:
use a stereo mode`. A degraded output adds `degraded 1` or higher; see
[Overload and priorities](Troubleshooting-and-FAQ.md#overload-and-priorities).

A stream line gives its ID, name, owner, state, format and rate, gain,
pan, priority, left and right peaks, underrun count and latency:

```
  stream 3 "sound.wav" (AriPlay): playing, 16-bit stereo 44100 Hz,
  gain 50%, pan 100% left, priority 0, peak 42%/40%, underruns 0,
  latency 280 ms
```

Peaks are a percentage of full scale after the stream's gain (after the
master gain for an output). Underruns count the times the program fed
its stream too slowly, and latency is how long sound written now takes
to be heard. The states are explained in
[Sharing Paula](Sharing-Paula.md#output-states).

### Setting gain, mute and pan

```
AriCtl AmigaAMP GAIN=80
AriCtl AmigaAMP GAIN=-6dB MUTE=YES
AriCtl ID=4 PAN=-50
AriCtl HippoPlayer MUTE=NO
```

`GAIN` is a percentage (`80`, `80%`, `50.5`) or decibels (`-6dB`,
`+3.5dB`), from 0 up to 800%, which is about +18 dB. 100% plays the
stream as it is. `MUTE` is `YES` or `NO` (`ON`, `OFF`, `1` and `0` also
work). `PAN` runs from -100 (fully left) to 100 (fully right); at the
centre both sides keep full gain, and towards one side the other fades.
`PAN` is for streams only.

`GAIN` and `MUTE` work on outputs too (`AriCtl paula MUTE=YES`), where
they set the master. `SET`, from an earlier version, is still accepted
alongside a setting; alone it is refused (`SET needs GAIN, MUTE, PAN,
OUTPUT or MASTER`).

### Master gain

```
AriCtl MASTER=50
AriCtl paula MASTER=50
AriCtl AmigaAMP MASTER=50
```

`MASTER` sets an output's gain: the named output's, or the output that
the named stream plays on, or the default output's with no name. The
master gain is applied after the streams are mixed, so it changes
everything on that output at once.

### Moving a stream to another output

```
AriCtl AmigaAMP OUTPUT=2
AriCtl ID=5 OUTPUT=paula
AriCtl HippoPlayer OUTPUT=0
```

`OUTPUT` moves the named streams to another output, given as an ID or a
name; `0` is the default output. The output must be running: a failed or
refused one is not accepted. The stream carries its gain, pan and mute
with it. `OUTPUT` and `MASTER` cannot be used together.

### Keeping stream settings

```
AriCtl AmigaAMP SAVE
AriCtl USE
AriCtl HippoPlayer GAIN=60 SAVE
```

`SAVE` writes the named streams' gain and mute into `ENV:ARI/Streams`
and `ENVARC:ARI/Streams`, so the next stream of that name gets them when
it opens. `USE` writes `ENV:` only, so the settings last until the next
boot. With no name, every stream now open is kept. Streams with no name
of their own are kept under their owner's name; a stream that has
neither is skipped.

Both rewrite the Streams file. Comments in it are lost, and a file with
a line `AriCtl` cannot read is left alone, with a message. At most 32
streams are kept. The file's format is in the
[Settings Reference](Settings-Reference.md#streams).

### Releasing and resuming

```
AriCtl RELEASE
AriCtl RELEASE paula
AriCtl RELEASE ID=2
AriCtl RESUME
```

`RELEASE` frees an output's hardware (Paula, or a card) for another
program, at once, and keeps it free. Its streams play on unheard.
`RESUME` takes the hardware back. Without a name, both act on the
default output. See [Sharing Paula](Sharing-Paula.md#release-and-resume).

### Starting, stopping and watching

```
AriCtl START
AriCtl QUIT
AriCtl QUIT FORCE
AriCtl WATCH
```

`START` starts the server (`C:ARI`) if it is not running, and waits for
it. `QUIT` stops it; it is refused while streams are open, and `QUIT
FORCE` stops it anyway, as described under [Stopping](#stopping).

`WATCH` prints a line for each change the server reports (objects added,
removed or changed, state changes, and the server quitting) until you
press Ctrl-C. It is useful for seeing what a program does. Each line
names the events, the kind of object, its ID and how many events the
line stands for; events that arrive while `AriCtl` is busy are merged
into one line. A player starting and ending might look like this:

```
AriCtl: watching; Ctrl-C to stop
 added stream 3 (1 event)
 changed state stream 3 (2 events)
 removed stream 3 (1 event)
 state output 1 (1 event)
```

The last line is the output going to `standby` after the hold time.
When the server quits, `WATCH` prints a line with `quit` and ends.

`START`, `QUIT`, `WATCH`, `RELEASE` and `RESUME` each go alone, with at
most a name or ID.

### The bug report

```
AriCtl REPORT
AriCtl REPORT >RAM:report.txt
```

`REPORT` prints, as one block to paste into a bug report: the ARI
version and build date; `exec.library` and `graphics.library` versions,
the CPU and FPU, and chip and fast RAM free and in all; `ENV:ARIDEBUG`'s
value and whether the server's event log is on, and to which file; the
server's running time, and its stack and how much of it has been used
at most; the lines of `ENV:ARI/Settings`, `Streams` and
`Units` (comments left out; a file over 8 KB is cut, and says so); every
output with its state and reason, rate, quantum, latency, gain, degraded
level, underruns, missed buffers, passes and the time spent mixing them
as a percentage of the time they played for (`n/a` where an output has no
such count: the null and file outputs have no hardware to run dry); every stream with its name,
owner, state, format, gain, pan, priority, buffer, underruns and
latency; and the version strings of `C:ARI`, `LIBS:ari.library`,
`DEVS:ahi.device` (and `ahi.device.stock`, AHI's own set aside by the
installer), `DEVS:AHI/ari.audio` and every `.audio` driver in
`DEVS:AHI`. Without a server it says so and prints the rest, returning
5. It goes alone. See
[Reporting a problem](Troubleshooting-and-FAQ.md#reporting-a-problem).

### Return codes

`AriCtl` returns 0 when it did what was asked, 5 (warn) when `QUIT` was
refused, `WATCH` was interrupted or `REPORT` found no server, 10 (error) for a bad argument, and
20 (fail) when the server could not be reached or `ari.library` is
missing. Its messages begin with `AriCtl:`; the common ones are in
[Troubleshooting and FAQ](Troubleshooting-and-FAQ.md#messages-from-the-tools).

### AriCtl in scripts

The return codes work with the Shell's `If WARN`, `If ERROR` and `If
FAIL`, so a script can act on them. A script that starts the server and
gives up if it cannot:

```
AriCtl START
If FAIL
    Echo "ARI could not be started"
    Quit 20
EndIf
AriPlay Work:Sounds/intro.wav
```

A script that hands Paula to a game and takes it back afterwards,
without complaining if the server was not running:

```
AriCtl RELEASE >NIL:
If NOT FAIL
    Work:Games/Game
    AriCtl RESUME
Else
    Work:Games/Game
EndIf
```

To quieten a player before a game instead of releasing, `AriCtl
AmigaAMP MUTE=YES` before and `MUTE=NO` after; `If ERROR` after the
first catches a misspelt name (`no stream or output named "..."`).

## AriPlay

`AriPlay` plays a sound file through the server, and is also a plain
example of an ARI program.

```
AriPlay FILE/A,GAIN/N,NAME/K,OUTPUT/N,LOOP/S
```

- `FILE` is a WAV file (uncompressed PCM, 8- or 16-bit, mono or stereo)
  an IFF 8SVX file (uncompressed, mono or stereo), or an AIFF (8- or
  16-bit, mono or stereo; the Amiga's own byte order, so the cheapest to
  play), at any rate from 4,000 to 96,000 Hz.
- `GAIN` is a percentage, 0 to 800, default 100. An 8SVX file's own
  volume setting is applied as well.
- `NAME` names the stream; without it the stream is named after the
  file. The name is what `AriCtl` and the Streams file match on.
- `OUTPUT` is an output's ID from `AriCtl`'s list; the default output
  without it.
- `LOOP` plays the file again from the start when it ends, until Ctrl-C.

```
AriPlay Work:Sounds/chime.wav
AriPlay loop.8svx LOOP OUTPUT=2
AriPlay music.wav GAIN=50 NAME=background
```

`AriPlay` starts the server if it is not running. It plays to the end,
waits until the last of the sound has been heard, and returns; Ctrl-C
stops it at once. If the output loses its hardware while the file plays,
`AriPlay` prints `not heard:` and the reason, and `heard again` when the
sound comes back.

If `GAIN` is not given and the file plays at full volume, a gain or mute
saved for the stream's name in `ENV:ARI/Streams` applies.
