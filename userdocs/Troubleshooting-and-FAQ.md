# Troubleshooting and FAQ

## Reporting a problem

Two things make a bug report useful. First, the report `AriCtl` writes:

```
AriCtl REPORT
```

It prints one block of text: the ARI version, the OS and CPU, free
memory, how long the server has run and how much of its stack it has
used at most, the settings in `ENV:ARI/`, every output and stream the
server has with its counters (underruns, missed buffers, passes and how
much of the time went on mixing), and the versions of what is installed
(`C:ARI`, `ari.library`, `ahi.device`, `ari.audio` and the AHI drivers in
`DEVS:AHI`). Run it while the problem is happening, if you can, and
paste the whole block into the report. `AriCtl REPORT >RAM:report.txt`
puts it in a file. It costs nothing to run and needs nothing switched on.

Second, if asked for one (or if the problem is hard to describe), an
event log. It is off by default. To turn it on, set the environment
variable `ARIDEBUG` and start the server again:

```
SetEnv ARIDEBUG 1
AriCtl QUIT
AriCtl START
```

Then reproduce the problem, and attach `T:ARI.log`. `1` means the
default file `T:ARI.log`; give a path instead (`SetEnv ARIDEBUG
Work:ari.log`, at most 63 characters; a path without a device or
assign is taken from the directory the server was started in, which is
`SYS:` when it was started on demand) to log elsewhere. `SetEnv ARIDEBUG
NO`, or `UnSetEnv ARIDEBUG`, and a server restart turn it off again. The
server also takes `DEBUG` on its command line (`ARI DEBUG=Work:ari.log`)
and in `ENV:ARI/Settings` (`DEBUG YES`), which win over the variable, so
`DEBUG NO` there keeps the log off whatever the variable says; see the
[Settings Reference](Settings-Reference.md#settings). The server's
choice is the one switch: `AriCtl REPORT` shows it as `event log on,
T:ARI.log` or `event log off`, and ARI's `ahi.device` logs exactly when
the server does. `T:` is in RAM on most systems, so the log is gone after
a reboot; copy it first.

The log records what the server does, each line stamped with the
seconds since it started: its start with the settings in force, outputs
opening or failing with the reason, Paula or a card taken, freed and
retaken, streams opening and closing with their name, owner, format and
rate, every state change (playing, underrun, drained, dropped,
silenced), overload steps, errors returned to programs, priority
changes, and every five seconds a line of mixing time per output. While
the log is on, ARI's `ahi.device` adds a line, marked `ahi.device:`, for
each unit opened or audio allocated and each error it hands an AHI
program, on the same clock. No sound data is ever written, only these
events; stream and program names are in the log, so look it over before
you send it if that matters to you.

The lines are collected in memory and written by a small process of the
server's own (`ARI log`, below every other program in priority), in
whole lines, never by the mixing task itself; if that process cannot
keep up, lines are dropped and the next one says how many. The file is
capped at 256 KB: when it fills, it is moved to `T:ARI.log.old` and a
new one started, so the last quarter megabyte is always there. Logging
costs the server a little when something happens and nothing in
between; still, turn it off when you are done.

## Nothing is heard

- Is the server running? `AriCtl` lists outputs if it is, and says
  `the ARI server is not running` if not. `AriCtl START` starts it; if
  that fails, see The server will not start, below.
- Is the output `active`? `standby` is normal while idle. `taken` means
  another program has the hardware; wait for it to finish, or stop it.
  `released` means you released it: `AriCtl RESUME`.
- Is the stream `playing`? `silenced` goes with a taken or released
  output. `dropped` means overload; see
  [Overload and priorities](#overload-and-priorities). `underrun` means
  the program is not keeping up.
- Is anything muted or turned down? The list shows `muted` and the gain
  of every stream and output. Remember that saved settings in
  `ENV:ARI/Streams` apply to new streams by name.
- Is the stream on the output you expect? With several outputs, a stream
  may be playing on a card that is not connected to your speakers. Move
  it with `AriCtl ... OUTPUT=`.
- For an AHI program: is the unit it uses set to an ARI mode in AHI
  prefs, and saved? Low-level programs use the Music unit.

## The server will not start

Start it from a Shell to see why: `ARI` (without `Run`). Messages begin
with `ARI:`.

| Message | Meaning |
| --- | --- |
| `already running` | There is a server; use it, or `AriCtl QUIT` |
| `no output could be opened` | Every `OUTPUT` failed; the reasons are printed above it |
| `... output ...: failed: ...` | That output could not open; the server runs on if another did |
| `... output ...: refused: ...` | That output cannot be used as asked |
| `cannot open utility.library or timer.device` | A system problem: very low memory, or a damaged installation |
| `HOLD must be 0-3600 s` | Fix the value |
| `ENV:ARI/Settings line N: ...; the line is ignored` | That line is skipped; fix it. Only the first bad line is reported, but every bad line is skipped |
| `...: only the first 4096 bytes are read` | `ENV:ARI/Settings` (or `Streams`) is longer than 4,096 bytes; the rest is ignored. Shorten it |

A program that starts the server on demand sees none of this; it only
finds no server after two seconds. `C:ARI` missing, or a `Settings` file
whose outputs all fail, are the usual causes.

## An output failed or was refused

The reason is in `AriCtl`'s list and in the mixer. The common ones:

| Reason | Meaning |
| --- | --- |
| `unknown output (paula, null, file, ahi:MODEID)` | The `OUTPUT` word is misspelt |
| `there is only one Paula` | `OUTPUT=paula` was given twice |
| `cannot open audio.device` | A system problem |
| `no FILE given` | The file output needs a file name |
| `cannot write ... (error n)` | The file output cannot create its file: check the path |
| `no audio mode ID (ahi:MODEID[,RATE])` | `ahi:` needs a mode ID |
| `bad audio mode ID ...` | Not hex; write it as AHI prefs shows it |
| `no audio mode 0x... in DEVS:AudioModes` | No mode file has that ID: is the card's driver installed? |
| `mode 0x... is mono: use a stereo mode` | Pick the stereo mode |
| `mode 0x... is AHI's own or ARI's: not hosted` | `device.audio` and `ari.audio` cannot be hosted |
| `cannot open DEVS:AHI/....audio` | The driver file is missing |
| `the card is in use, or missing` | On a failed output: an AHI program had the card when the server started, or the card is not in the machine. The output stays failed; start ARI while no AHI program uses the card, or restart it afterwards. On a `taken` output: an AHI program has the card now; ARI asks again once a second |
| `the card mixes in hardware: not hostable` | Choose a mode where the host mixes (a `Stereo++` mode on the ZZ9000AX) |
| `the driver takes no 16-bit stereo: not hostable` | That driver cannot be hosted |
| `the driver gave no buffer size` | That driver cannot be hosted |
| `cannot start the driver's task` | Very low memory |
| `MODE must be 8 or 14` | Fix the setting |
| `AHEAD must be 1-7 blocks` | Fix the setting |
| `rate out of range` | `RATE` is 4000 to 96000 |
| `quantum out of range` | `QUANTUM` is 2 to 100 ms for Paula and cards, 2 to 200 for null and file |
| `too many outputs` | More than eight `OUTPUT`s |

A refused or failed output stays in the list so you can read the reason.
Streams cannot be sent to it. Fix the setting and restart the server.

## Messages from the tools

| Message | Meaning |
| --- | --- |
| `AriCtl: cannot open ari.library 2` | `LIBS:ari.library` is missing or too old: reinstall |
| `AriPlay: cannot open ari.library` | The same, from `AriPlay` |
| `ari.library 2 or later is missing: install ARI.` | The same, from `AriMixer` |
| `the ARI server is not running` | Start it: `AriCtl START` |
| `no stream or output named "..."` | Check the name in the list; a card output's name has spaces, so quote it, or use `ID=` |
| `streams are open (QUIT FORCE quits anyway)` | Programs are still playing |
| `OUTPUT: no output "..."` | No output has that name or ID; check the list |
| `OUTPUT: output n is failed` | You cannot move a stream to a failed or refused output |
| `GAIN, MUTE, PAN and OUTPUT need a NAME or ID` | Say which stream or output to set (`MASTER` alone acts on the default output) |
| `SET needs GAIN, MUTE, PAN, OUTPUT or MASTER` | `SET` alone does nothing; give a setting |
| `SAVE and USE keep stream settings; ...` | You named an output. An output's gain is not saved; set it in `ENV:ARI/Settings`, as the rest of the message says |
| `ENV:ARI/Streams line N: ...; the file is left alone` | Fix the file by hand, or delete it |
| `... is longer than 4095 bytes; it is left alone` | `ENV:ARI/Streams` or `ENVARC:ARI/Streams` is too long for `AriCtl` to rewrite; shorten it by hand, or delete it |
| `no named streams to keep` | Nothing to save: the streams have no names |
| `not a WAV, 8SVX or AIFF file` | `AriPlay` plays only those |
| `a format AriPlay does not play` | Compressed, or more than two channels, or more than 16 bits |
| `read error or file cut short` | `AriPlay` could not read the file's headers: the file is damaged or truncated, or the disk gave an error |
| `AriPlay: not heard: ...` | The output lost its hardware; the reason follows |
| `window.class 44 or later is missing.` | `AriMixer` needs ReAction: OS 3.2, or 3.5/3.9 |
| `"..." is not a hotkey.` | Check the `CX_POPKEY` or `RELEASEKEY` tool type |

## AHI programs

- **The program says it cannot open or allocate audio.** With an ARI
  mode selected, this means the server could not be started: run `ARI`
  from a Shell to see why. It also happens when the unit's mode is gone,
  for instance an ARI mode left selected after ARI was removed.
- **The program plays but is not heard.** Check `AriCtl`'s list: the
  program's stream should be there, `playing`, with a non-zero peak. If
  it is `silenced`, the output is taken or released. If there is no
  stream, the unit is not using an ARI mode.
- **The sound breaks up.** Look at the stream's underrun count and the
  output's `degraded` level. On a 68030, choose the 16-bit mode rather
  than HiFi and the output's own rate, and run the card at 22,050 Hz.
- **An AHI program using a card directly fails.** If ARI hosts the same
  card and holds it, the program cannot have it. Wait for ARI's hold
  time, release ARI's output, or route the program through ARI.
- **An AHI program fails after ARI was removed.** Its unit in AHI prefs
  is still on an `ARI:` mode, which no longer exists. Open AHI prefs,
  choose a real driver's mode for the unit and save.
- **AHI prefs' volume slider does nothing.** That is expected for an ARI
  mode: set the stream's gain in ARI instead.

## Sound breaks up on Paula

- Something else is taking the CPU: see
  [Overload and priorities](#overload-and-priorities). Check the underrun
  counts in the list.
- A program disabled multitasking for longer than ARI had mixed ahead.
  Raise `AHEAD` (say 4) in `ENV:ARI/Settings` and restart the server; see
  below for how long a pause each setting rides out.
- Another program is writing to Paula directly at the same time. Release
  Paula while it runs.
- 14-bit calibration: if the server printed `... is not a calibration
  table; not used`, the file in `ENV:CyberSound/SoundDrivers/` is
  damaged; delete it or redo the calibration with AHI's tool.

## The settings file does not take effect

- You edited `ENVARC:ARI/Settings`. The server reads `ENV:ARI/Settings`:
  copy the file there too, or reboot.
- The setting is one that applies at the next start (`OUTPUT`, `RATE`,
  `QUANTUM`, `MODE`, `AHEAD`, `PRECEDENCE`). Quit the server and start it
  again.
- The setting was also given on the server's command line, which wins.
- The line is wrong: the server prints `line N: ...; the line is
  ignored` when it reads the file. Start the server from a Shell to see
  it.

## Slow machines

ARI is built for a 68020 and up. A stock A1200 (68EC020, 14 MHz) plays one
stream of 22,050 Hz stereo comfortably, and two in about half its CPU with
`RATESNAP YES` (see [Settings Reference](Settings-Reference.md)); with
`RATESNAP` off, Paula's 22,030 Hz means a 22,050 Hz stream is resampled and
costs about twice as much. Anything faster, even a modest accelerator, has
plenty to spare. Use `RATE 22050`, a 20 ms `QUANTUM` and Paula's 8-bit
`MODE 8` on a stock machine; files in the Amiga's own byte order (AIFF) cost
the player less than WAV.

## Overload and priorities

Mixing takes CPU in proportion to the number of streams, their rates and
the output's rate. Rough figures on a 68030 at 50 MHz, with Paula in
14-bit mode at 22,050 Hz: one 16-bit stereo stream costs about a third
of the CPU, two about 60%. A sound card at 44.1 kHz costs nearly twice
as much as at 22,050 Hz. An AHI program through `ari.audio` costs one
stream plus AHI's own mixer: about 35% for a 16-bit mode, about 50% for
HiFi. A 68060 has several times the headroom.

When the server cannot keep up, it degrades rather than letting every
stream break up. It times each mixing pass against the time its sound
plays for:

1. After three passes in a row taking over 75% of their time, it
   degrades one level. Level 1 switches resampling from linear to
   nearest-sample, which is cheaper and rougher.
2. Each further level drops one more stream, lowest priority first, and
   among equal priorities the newest first. A dropped stream is silent
   and shows `dropped`; its program keeps running. The highest priority
   stream is never dropped, so an output never goes silent from overload
   alone.
3. After 100 passes in a row under 40%, it recovers one level.

You see this as `degraded 1`, `degraded 2` and so on after the output in
`AriCtl`'s list and in the mixer's output row, and as streams in the
`dropped` state. A stream's priority is shown in the list; programs set
it when they open the stream, and most leave it at 0. There is no user
control for it in this release.

To make room: play at 22,050 Hz rather than 44,100; choose ARI's 16-bit
modes in AHI prefs rather than HiFi, and the output's rate for the AHI
unit; use Paula's 8-bit mode without dither on a slow machine; run fewer
programs at once. A longer `QUANTUM` cuts the per-pass costs a little,
at the price of delay.

A program that disables multitasking for a long time, as some do, can
cause dropouts. ARI mixes in a task, so it copes less well with this than
AHI's Paula driver, which mixes from an interrupt that multitasking being
off does not stop. In one set of measurements (a 68030/50, AHI's
14-bit mode), the default settings rode out about 10 ms with
multitasking forbidden, `AHEAD 4` about 20 ms, and AHI more than the
40 ms tried; a program that holds off multitasking for longer than that,
while loading say, can make ARI's sound break up where AHI's would not.
`AHEAD` is the defence on Paula: raise it, at the cost of delay. A
program that disables interrupts (not just multitasking) for 20 ms
breaks up both ARI and AHI, and `AHEAD` does not help against that.

## FAQ

**Does ARI replace AHI?** For playing, it can. ARI has an `ahi.device`
of its own, which AHI programs use with no AHI installed; if AHI is
there, the installer asks whether to use ARI's in its place (AHI's is
set aside and put back by `Deinstall-ARI`). Or you keep AHI and
`ari.audio` sends its output into ARI. ARI's device does not record, and
AHI's prefs program and `AUDIO:` handler are not part of it; see
[AHI Programs](AHI-Programs.md).

**Do I need AHI at all?** No. AHI programs play through ARI's own
`ahi.device`, and native ARI programs such as `AriPlay` play through
ARI. To play through a sound card, ARI uses the card's own AHI driver
file from `DEVS:AHI`, which comes with the card's software.

**Can a game that writes to Paula directly play while ARI runs?** Yes,
if ARI is idle (it holds Paula only while something plays and for the
hold time after), or if you release Paula first. If both play at once
they collide, as with AHI.

**Why does `AriCtl` show 22030 Hz for Paula?** That is Paula's true rate
for a 22,050 Hz request on a PAL machine; its rates are quantised. ARI
reports what is really played.

**Can one program play on two outputs?** Not in this release. Each
stream plays on one output; you can move it.

**Can ARI record?** Not in this release. The ARI modes report no
recording to AHI, and there is no capture.

**A game or demo has no sound, or crackles, while ARI plays.** It
writes to Paula directly, and so does ARI. Hand Paula over first:
`AriCtl RELEASE`, or the mixer's `RELEASEKEY` hotkey, or its Release
button. ARI's streams run on unheard. When the game is over, `AriCtl
RESUME` (or the hotkey again) takes Paula back. See
[Sharing Paula](Sharing-Paula.md#release-and-resume).

**The sound is late.** Three things add up. `QUANTUM` is how much sound
each mixing pass makes; with the default 10 ms and `AHEAD 2`, a native
stream is heard about 35 ms after it is written on Paula (measured on a
68030/50 under emulation, `docs/phase0/verdict.md`), and 33 to 37 ms on
a Toccata at 44.1 kHz (`docs/phase4.md`). `AHEAD` adds one Paula block
per step. A program's own buffer comes on top: `AriPlay` asks for 250 ms,
which is why its latency shows about 260 ms, and an AHI program adds
AHI's buffering, about 57 to 67 ms in all for a low-level AHI program on
the Toccata, more for a device unit, which adds AHI's own 20 ms passes.
Lower `QUANTUM` or `AHEAD` only if sound never breaks up; the figures
are from the test machines and yours will differ.

**How much memory does the server use?** Little. The program is about
100 KB on disk (plus 16 KB while the event log is on). Running, it has the mixing rings for each output (a few
kilobytes of chip RAM for Paula) and a ring for each open stream, freed
when the stream closes. With a 14-bit calibration file it also builds
one 128 KB table, or two when the two sides differ, so up to 256 KB,
taken from fast RAM when there is any.
