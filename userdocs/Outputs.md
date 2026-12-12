# Outputs

An **output** is somewhere the mix goes: Paula, a sound card driven
through its AHI driver, a WAV file or nowhere (the null output). The
server opens one output for each `OUTPUT` it is given, on its command
line or in `ENV:ARI/Settings`. With none, it opens Paula. The first
output to open is the default output, the one streams play on unless
they ask for another.

```
ARI OUTPUT=paula
ARI OUTPUT=ahi:0x000A0003,44100 OUTPUT=paula
ARI OUTPUT=file FILE=RAM:out.wav
ARI OUTPUT=null
```

In `ENV:ARI/Settings` the same outputs are one `OUTPUT` line each, in
order. All outputs run at the server's `RATE` (default 22,050 Hz) unless
the output has a rate of its own, as a sound card can. Streams at other
rates are resampled to the output's rate. The settings that shape the
outputs are in the [Settings Reference](Settings-Reference.md); they are
read when the server starts, so changing outputs means restarting it.

## Paula

`OUTPUT=paula` plays through the Amiga's own sound chip. There are two
modes, chosen with `MODE`:

- **14-bit** (`MODE 14`, the default) uses all four channels, two for
  each side, to play 16-bit sound with about 14 bits of precision.
- **8-bit** (`MODE 8`) uses channels 0 and 1 only, one for each side,
  and leaves channels 2 and 3 to other programs. 16-bit sound is cut to
  8 bits; with `DITHER YES` it is dithered instead, which costs a little
  CPU and sounds smoother.

Paula channels 0 and 3 play on the left, 1 and 2 on the right.

### Calibration

14-bit output on Paula depends on how the two channels of each side add
up, which differs a little from one Amiga to the next. If a calibration
table is present at `ENV:CyberSound/SoundDrivers/14Bit_Calibration`,
the file that CyberSound's and AHI's calibration tools write, ARI uses
it and prints `ARI: 14-bit calibration from ...` when it starts. Without
one the plain split is used, as AHI does when uncalibrated. If the file
is damaged, ARI says `is not a calibration table; not used` and goes on
without it. Calibration costs about 1% of a 68030/50.

### Rates

Paula cannot play at every rate. On a PAL machine 22,050 Hz is really
22,030 Hz, and the highest rate on an ordinary 15 kHz screen mode is
about 28.6 kHz; asking for more gives that. 44.1 kHz material is
resampled down. ARI reports the true rate in `AriCtl`'s list, and the
timing follows it.

### Sharing

Paula is shared with other programs that ask for it through
`audio.device`, and can be taken from ARI by them; ARI frees it after a
hold time with nothing playing, and you can release it by hand. See
[Sharing Paula](Sharing-Paula.md).

## Sound cards

ARI plays through a sound card by hosting the card's AHI driver: the
same `DEVS:AHI/*.audio` file AHI uses, run by ARI in place of
`ahi.device`. The output is named by an AHI audio mode ID:

```
ARI OUTPUT=ahi:0x000A0003
ARI OUTPUT=ahi:$A0003,44100
```

The ID is written in hex as AHI prefs shows it: `0x000A0003`, `$A0003`
and `A0003` all mean the same mode. A rate may follow after a comma;
without one the card runs at the server's `RATE`. The driver rounds the
rate to one the card supports, and that is the output's rate. The output
appears in lists under the mode's name, for example
`Toccata:16 bit stereo++`.

Not every mode can be hosted. The output's state and reason are in
`AriCtl`'s list and in the mixer. ARI **refuses** a mode it can tell is
unusable from the mode file:

- mono modes (ARI mixes in stereo; choose a stereo mode);
- mode IDs that are not in any file in `DEVS:AudioModes`;
- AHI's own `device.audio` and ARI's `ari.audio`, which would loop.

Other modes are tried: the server allocates the card once when it
starts, to learn whether the driver can be hosted and at what rate and
buffer size, then frees it again. An output whose driver cannot be
hosted is listed as **failed**, with the reason: modes where the card
mixes voices in hardware (`the card mixes in hardware: not hostable`)
and drivers that cannot take 16-bit stereo (`the driver takes no 16-bit
stereo: not hostable`).

That first allocation also means the card must be free when the server
starts. If an AHI program has the card then, the output fails with `the
card is in use, or missing` and stays failed for the whole run; the
`taken` state, where ARI waits and asks for the card again, applies
only after the output opened. Start ARI while no AHI program is using
the card, or restart ARI afterwards (`AriCtl QUIT`, then `AriCtl
START`).

On a 68030, run a card at 22,050 Hz. One stream at 44.1 kHz takes more
than half of a 68030/50.

The card is taken when the first stream opens and freed again after the
hold time with no streams, so AHI programs can still use it directly
while ARI is idle. Do not select the same card in AHI prefs while ARI
uses it; see [Sharing a card](AHI-Programs.md#sharing-a-card).

### Other sound cards

Only the Toccata has been tested so far, and only under emulation. Other
cards' drivers follow the same interface and may well work. What ARI
needs from a card's AHI driver is what any AHI program needs, plus:

- a stereo mode, in a mode file in `DEVS:AudioModes`;
- a driver that lets the host mix (AHI's `AHISF_MIXING`) and takes
  16-bit stereo, which is how nearly every card driver works;
- the driver's own libraries installed, as for AHI.

To find a mode's ID, open AHI prefs, select the mode and read the ID it
shows (`0x000A0003` for the Toccata's `16 bit stereo++`), or look at the
card's file in `DEVS:AudioModes`. Then put `ahi:` and the ID in an
`OUTPUT` line and check the output's state in `AriCtl`'s list, and the
server's report when it quits, for underruns and missed buffers.

Untested candidates, if you have one:

- The cards Amiberry emulates: Prelude, Prelude 1200, ES1370, FM801 and
  the UAESND Z2 and Z3.
- The ZZ9000AX. Its AHI driver now also has hardware-mixing modes for up
  to 32 voices; give ARI one of its `Stereo++` modes instead, since ARI
  plays one premixed stream and a hardware-mixing mode fails as
  `not hostable`. A program that opens one of the hardware-mixing modes
  directly takes the card, and ARI sees it as `taken`.
- AudioPi, for the headphone jack on a PiStorm with Emu68. It plays at
  22,050 or 44,100 Hz only, so give the output one of those rates.

Please report what you find with any card, working or not, with the
mode ID and the output's reason, at the
[repository](https://github.com/sidick/ari).

## The null output

`OUTPUT=null` plays nothing, in real time. It is useful for testing, or
as a place to send a stream you want to keep running but not hear.

## The file output

`OUTPUT=file` records the mix into a 16-bit stereo WAV file at the
output's rate. Name the file with `FILE`, or after a colon:

```
ARI OUTPUT=file FILE=RAM:out.wav
ARI OUTPUT=file:Work:Recordings/out.wav
```

Recording runs in real time; a file output is an ordinary output that
streams can be sent to, so one can record while Paula plays. If the disk
fills, the server prints `file output: write failed` and the rest is not
recorded; the file keeps what was written.

## Several outputs at once

Give several `OUTPUT`s and the server runs them all, up to eight, each
mixed separately. Each stream plays on one output: the default unless
the program chose another, or you move it with `AriCtl ... OUTPUT=` or
start it there with `AriPlay ... OUTPUT=`. So one program can play on a
sound card while another plays on Paula.

Each active output costs CPU for its own mix. A stream cannot play on
two outputs at once in this release.

### A worked example

A Toccata as the default output and Paula as a second, in
`ENV:ARI/Settings` (and `ENVARC:ARI/Settings`):

```
OUTPUT ahi:0x000A0003,44100
OUTPUT paula
```

Start the server from a Shell to see the outputs open, then play a file
on the second output, Paula, by its ID:

```
Run ARI
AriPlay Work:Sounds/loop.wav LOOP OUTPUT=2
```

Start a second player with no `OUTPUT`, and it plays on the card. Now
move the first stream to the card too, and turn Paula's master down for
later:

```
AriCtl loop.wav OUTPUT=1
AriCtl paula MASTER=50
```

`AriCtl` then lists something like this (each output and stream is one
line on the screen; they are wrapped here). The second player, running
`chime.wav`, was started with no `OUTPUT`:

```
output 1 Toccata:16 bit stereo++ (default): active, 44100 Hz,
  10 ms quantum, gain 100%, peak 42%/40%
  stream 3 "loop.wav" (AriPlay): playing, 16-bit stereo 44100 Hz,
  gain 100%, pan centre, priority 0, peak 42%/40%, underruns 0,
  latency 260 ms
  stream 4 "chime.wav" (AriPlay): playing, 16-bit stereo 22050 Hz,
  gain 100%, pan centre, priority 0, peak 21%/21%, underruns 0,
  latency 260 ms
output 2 paula: standby, 22030 Hz, 10 ms quantum, gain 50%, peak 0%/0%
```

Paula is `standby` because nothing plays on it now; the master of 50%
is kept for the next stream sent there. The peak and latency figures
are examples; yours will differ. The card output's name is the mode's
name, with a colon and spaces in it, so to name it on `AriCtl`'s command
line put it in quotes, or use its ID: `AriCtl "Toccata:16 bit stereo++"
MASTER=80` or `AriCtl ID=1 MASTER=80`.

## The default output

The first output that opens is the default. Programs that do not ask for
an output play on it, including AHI programs (through ARI's `ahi.device` or `ari.audio`), and
`AriCtl MASTER=`, `RELEASE` and `RESUME` act on it when no output is
named. `AriCtl`'s list and the mixer mark it `(default)`. If the first
`OUTPUT` fails to open, the first one that does open becomes the
default.

## Failed and refused outputs

An output that cannot be opened is still listed, with its state and the
reason, so you can see what went wrong:

- `failed` means it should have worked but did not: a file that cannot
  be written, `audio.device` that will not open, a driver file that is
  missing, no memory, a card that was in use when the server started,
  or a card driver that turned out not to be hostable (it mixes in
  hardware, or takes no 16-bit stereo).
- `refused` means it cannot be used as asked: a mono mode, a mode ID in
  no file, a bad setting such as `MODE 12`, `OUTPUT=paula` given twice.

The server runs on with the outputs that did open. Streams cannot be
sent to a failed or refused output. Fix the setting and restart the
server. If no output opens at all, the server prints `no output could
be opened` and quits. The reasons are listed under
[An output failed or was refused](Troubleshooting-and-FAQ.md#an-output-failed-or-was-refused)
in Troubleshooting and FAQ.
