# Settings Reference

ARI keeps three text files in `ENV:ARI/`, with their permanent copies in
`ENVARC:ARI/`:

- `Settings`, the server's own settings: which outputs to open, at what
  rate, and how Paula is used.
- `Streams`, settings remembered per stream name: gain and mute.
- `Units`, for ARI's `ahi.device`: what each AHI unit plays as and where.

Edit them with any text editor. The server reads `ENV:ARI/`, so edit
there (or copy your `ENVARC:` copy to `ENV:` afterwards); `ENVARC:` is
what survives a reboot. The server creates the `ENV:ARI` drawer if it is
missing.

Both files have one entry per line. Words are separated by blanks or by
`=`, so `RATE 22050` and `RATE=22050` are the same. A word in double
quotes may contain either. `#` starts a comment, to the end of the line.
A line the server cannot read is skipped; the rest of the file is still
used. Only the first bad line is reported (`ARI: ENV:ARI/Settings line
N: ...; the line is ignored`), so after fixing it, check the server's
output again. Only the first 4,096 bytes of a file are read; a longer
file is reported (`only the first 4096 bytes are read`).

## Settings

Each line is one of the server's keywords and a value, the same keywords
as on its command line, with two differences: `DITHER` and `RATESNAP` are
switches on the command line but take `YES` or `NO` in the file, and `FILE` is a
command-line keyword only; in the file, name the file output's file
after a colon, `OUTPUT file:path`. Anything given on the command line
overrides the file.

| Setting | Default | Meaning |
| --- | --- | --- |
| `OUTPUT spec` | `paula` | An output to open; one line per output |
| `RATE hz` | `22050` | The mixing rate, 4000 to 96000 |
| `QUANTUM ms` | `10` or `20` | How much sound is mixed per pass: 2 to 100 ms for Paula and cards (default 10), 2 to 200 for the null and file outputs (default 20) |
| `HOLD s` | `3` | Seconds idle before the hardware is freed, 0 to 3600 |
| `MODE 14` or `8` | `14` | Paula's mode |
| `AHEAD n` | `2` | Paula blocks mixed ahead, 1 to 7 |
| `PRECEDENCE n` | `-90` | ARI's `audio.device` precedence, -128 to 127 |
| `DITHER YES` or `NO` | `NO` | Dither Paula's 8-bit output |
| `RATESNAP YES` or `NO` | `NO` | Play a stream within 0.2% of an output's rate at exactly that rate (see below) |
| `DEBUG path`, `YES` or `NO` | off | The event log, for bug reports: a file to write it to (at most 63 characters), `YES` for `T:ARI.log`, `NO` for none (see below) |

`RATESNAP` exists because Paula cannot make exactly 22,050 Hz: its period
rounds to 22,030 Hz, so a stream at 22,050 Hz is resampled, which costs
about three times as much as playing it as it is. With `RATESNAP YES` a
stream whose rate is within 0.2% of its output's plays at the output's
rate, with no resampling: it is 0.09% slow on Paula (under 2 cents, below
what anyone hears), and much cheaper on a slow machine. It is the same
choice as AHI's `AHIpaulaFakeMixFreq`. Off, every rate is exact.

`DEBUG` is the event log described under
[Reporting a problem](Troubleshooting-and-FAQ.md#reporting-a-problem).
It is normally switched on with the environment variable `ARIDEBUG`
instead; `DEBUG` here, or on the server's command line, wins over the
variable, so `DEBUG NO` keeps the log off whatever the variable says.
Off by default. The file is capped at 256 KB with one older copy kept
(`.old`).

`OUTPUT` lines are taken in order and the first is the default output;
up to eight. The output specs are those described in
[Outputs](Outputs.md): `paula`, `null`, `file:path`, `ahi:MODEID` or
`ahi:MODEID,RATE`.

### Starting points

Settings to start from, by machine. They come from the figures measured
on the test machines under emulation (`docs/phase0/verdict.md`,
`docs/phase2.md` to `docs/phase4.md`); treat them as starting points and
adjust by what you hear and what `AriCtl`'s list reports.

| Machine | Settings, and why |
| --- | --- |
| 68030 on Paula | `OUTPUT paula`, `RATE 22050`, `MODE 14`, `QUANTUM 10`, `AHEAD 2`: the defaults. One 16-bit stereo stream costs about a third of a 68030/50, two about 60%. Raise `AHEAD` to 4 if sound breaks up when programs disable multitasking |
| 68030 with a card | `OUTPUT ahi:MODEID,22050`, then `OUTPUT paula`. At 44.1 kHz one stream takes more than half of a 68030/50; at 22,050 Hz the card costs what Paula does. Choose ARI's plain 16-bit modes in AHI prefs, at 22,050 Hz |
| 68060 with a card | `OUTPUT ahi:MODEID,44100`, then `OUTPUT paula`. Players through `ari.audio` take about a third of a 68060/50 at 44.1 kHz, AmigaAMP about three quarters; AHI's HiFi modes are affordable |

The installer's default file plays through Paula and has every other
setting commented out. A `Settings` file for a Toccata at 44.1 kHz as
the default output, with Paula as a second output in 8-bit mode:

```
# ARI settings. The first OUTPUT is the default.
OUTPUT ahi:0x000A0003,44100
OUTPUT paula
RATE 22050
MODE 8
DITHER YES
HOLD 5
```

`QUANTUM` is the length of each mixing pass in milliseconds, and so of
each Paula block: 10 ms gives about 35 ms from a program's write to
Paula's output. Longer passes cost less CPU and more delay. `AHEAD` is
how many Paula blocks are mixed in advance: more rides out longer pauses
in multitasking, at the cost of delay. Leave both alone unless sound
breaks up; see
[Troubleshooting and FAQ](Troubleshooting-and-FAQ.md#sound-breaks-up-on-paula).

`PRECEDENCE` is ARI's priority when it asks `audio.device` for Paula's
channels: a program asking at a higher precedence takes Paula from ARI.
The default, -90, lets almost any program take it. See
[Sharing Paula](Sharing-Paula.md).

## Streams

Each line is a stream name in double quotes, then `GAIN` and/or `MUTE`:

```
# ARI: settings kept per stream name
"AmigaAMP" GAIN=80 MUTE=NO
"HippoPlayer" GAIN=-6dB
"AHI device unit" MUTE=YES
```

When a stream of that name opens, it starts with that gain and mute,
unless the program asked for a gain or mute of its own. A stream with no
name is matched by its owner's name. Names match ignoring case, by the
first 31 characters. Gains are written as a percentage (`80`, `80%`,
`50.5`) or in decibels (`-6dB`, `+3.5dB`), as for `AriCtl`; `MUTE` is
`YES` or `NO`. Up to 32 streams.

`AriCtl SAVE` and `USE`, and the mixer's Settings menu, write this file
for you. Written by them, it starts with the comment line shown above
and keeps nothing else: your own comments are lost.

## Units

ARI's `ahi.device` has the four units AHI programs open (0 to 3), and a
low-level interface (what programs that mix their own sounds use). Each
line names one and says how it plays:

```
# ARI: ahi.device's units
UNIT 0 MODE=00480003 RATE=44100
UNIT 1 CHANNELS=2 OUTPUT=paula
UNIT LOWLEVEL MODE=00480001 RATE=22050
```

- `MODE`: an audio mode, as AHI's mode requester shows it (a hexadecimal
  ID). ARI offers `00480001` (16 bit stereo++), `00480002` (16 bit mono),
  `00480003` (HiFi 16 bit stereo++) and `00480004` (HiFi 16 bit mono). The
  HiFi modes interpolate when a sound is played at a different rate from
  the unit's and cost more CPU; the others play the nearest sample. The
  default is `00480001`.
- `RATE`: the unit's rate in Hz, 8000 to 48000; the nearest of 8000,
  11025, 16000, 22050, 32000, 44100 and 48000 is used. The default is
  22050.
- `CHANNELS`: 1 to 32. AHI plays a unit's writes at one over its number of
  channels, so that several of them cannot overload; ARI does the same,
  and 4 is AHI's own default. Units only.
- `OUTPUT`: the name of an output as `AriCtl LIST` shows it. The unit's
  streams play on that output; without it, on the default. A name that
  matches no output means the default output.

`UNIT LOWLEVEL` gives what a program gets when it asks for AHI's default
mode (`AHI_DEFAULT_ID`) or default rate (`AHI_DEFAULT_FREQ`), and the
output for all programs that use the low-level interface. A program that
asks for a particular mode or rate gets it.

The file is read each time a unit is opened or a program allocates audio,
so a change applies to the next one. Programs already playing keep what
they started with.

## Which changes apply at once

The server watches both files and reads them again when they change:

- `Units` is read by `ahi.device` itself, each time a unit is opened or
  a program allocates audio, not by the server.
- `Streams` applies to streams opened from then on. Streams already
  playing keep their settings.
- `HOLD`, `DITHER`, `RATESNAP` and `DEBUG` apply at once, unless they were given on the
  server's command line, which always wins.
- `OUTPUT`, `RATE`, `QUANTUM`, `MODE`, `AHEAD` and `PRECEDENCE` shape
  the outputs, which are opened once. They apply at the next start; the
  server prints `outputs, RATE, QUANTUM, MODE, AHEAD and PRECEDENCE
  change at the next start` when they change. Quit and restart the
  server for them to take effect.

A file that is missing or empty at the moment it changes (an editor or
`AriCtl SAVE` rewriting it) is left as it was for a second and then read
again, so nothing flips off and on while it is written; a file that is
still empty or missing then counts as empty, so deleting a line, or the
file, does take effect, a second late.

Remember that the server watches `ENV:ARI/`, not `ENVARC:ARI/`.
