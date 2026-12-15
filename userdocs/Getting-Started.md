# Getting Started

With ARI [installed](Installation.md), these are the first things to
try. Everything here is from the Shell except the mixer, which runs from
Workbench.

## Play a file

```
AriPlay sound.wav
```

The server was not running, so `AriPlay` started it, which takes a
moment the first time. The file plays through Paula, the default output
on a fresh installation. `AriPlay` plays WAV, IFF 8SVX and AIFF files; press
Ctrl-C to stop early.

If nothing plays, `AriPlay` says why:

- `AriPlay: cannot open ari.library`: `LIBS:ari.library` is missing;
  install ARI again.
- `AriPlay: cannot open a stream: the ARI server is not running`: the
  server could not be started within two seconds. `C:ARI` is missing,
  or every output in `ENV:ARI/Settings` failed. Run `ARI` from a Shell
  to see its messages.
- `AriPlay: sound.wav: not a WAV, 8SVX or AIFF file`, or `a format AriPlay
  does not play`: try another file.
- `AriPlay: cannot open a stream: no such output, or it is not active`:
  the `OUTPUT` given is not an output that opened.

Anything else is in
[Troubleshooting and FAQ](Troubleshooting-and-FAQ.md#messages-from-the-tools).

## See what is playing

While it plays, from another Shell:

```
AriCtl
```

lists the outputs and the streams playing on them. You see one output,
Paula, marked `(default)`, and under it one stream named after the file,
with its state, format, gain, pan and peak level:

```
output 1 paula (default): active, 22030 Hz, 10 ms quantum, gain 100%,
  peak 42%/40%
  stream 2 "sound.wav" (AriPlay): playing, 16-bit stereo 44100 Hz,
  gain 100%, pan centre, priority 0, peak 42%/40%, underruns 0,
  latency 280 ms
```

(Each is one line on the screen; they are wrapped here.) The rate shown
for Paula is its true rate: 22,050 Hz is really 22,030 Hz on a PAL
machine.

## Change a gain

Streams are named, usually after the program or file, and `AriCtl` sets
every stream of a name at once:

```
AriCtl sound.wav GAIN=50 PAN=-100
AriCtl sound.wav MUTE=YES
AriCtl sound.wav MUTE=NO GAIN=-6dB
```

Gains are percentages or decibels; pan runs from -100 (left) to 100
(right). To keep a gain for the next time a stream of that name plays:

```
AriCtl sound.wav SAVE
```

The full command is in [Shell Commands](Shell-Commands.md#arictl).

## Open the mixer

From Workbench, double-click `AriMixer` in `SYS:Tools`. It shows the
same output and streams: an Output chooser at the top, with a Master
slider, Mute and a Release button for the output, and under them a strip
for each stream with its Gain and Pan sliders, Mute and left and right
meters. Move a slider and `AriCtl`'s
list shows the new value; set a gain with `AriCtl` and the slider moves.

Closing the window hides it; the mixer stays running as a commodity and
`Ctrl Alt M` brings the window back. Quit it from its Project menu. See
[AriMixer](AriMixer.md).

## When the sound stops

When the last stream has played, the server keeps running, idle, and
after three seconds it frees Paula, so that other programs can use it.
It takes Paula back when the next stream starts. A program that plays
through `audio.device` can also take Paula while ARI is playing; ARI's
streams then run on unheard until it is given back, and `AriCtl RELEASE`
hands Paula over on purpose, for a game or a demo. See
[Sharing Paula](Sharing-Paula.md).

To stop the server:

```
AriCtl QUIT
```

## AHI programs

If you have AHI programs, [AHI Programs](AHI-Programs.md) says how to
send them through the server. With ARI's own `ahi.device`, which the
installer sets up by default, nothing needs choosing and AHI need not be
installed; only if you keep AHI and use `ari.audio` do you choose an
"ARI:" mode for an AHI unit in AHI prefs. Each program then appears in `AriCtl`'s list and in the mixer
as a stream of its own.
