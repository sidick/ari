# AHI Programs

AHI programs do not know about ARI. They play through it when the AHI
mode they use is one of `ari.audio`'s, the AHI driver the installer puts
in `DEVS:AHI` with its mode file in `DEVS:AudioModes`. Nothing else
changes: `ahi.device` is still AHI's own, and AHI prefs is where you
choose.

Each AHI program becomes its own ARI stream, named after the program,
with its own gain, mute and meter, and two low-level AHI programs (a
tracker and a game, say) can play at once, which plain AHI does not
allow. Programs that share an AHI device unit are merged into one stream
for that unit, named `AHI device unit`.

## Choosing an ARI mode in AHI prefs

Open AHI's preferences program. For each unit you want to route through
ARI, choose one of the modes whose name starts with `ARI:` and save.
Low-level programs (most trackers, players and games) use the **Music
unit**; programs that play through the device interface (such as
AmigaAMP) use **Unit 0** to **Unit 3**, usually unit 0.

The modes are listed whether or not the server is running. When an AHI
program starts playing, `ari.audio` starts the server if it is not
running, which can take up to two seconds the first time. If the server
cannot start, the program's allocation fails and the program reports it
as it would any AHI error.

The volume slider in AHI prefs has no effect on an ARI mode; gain
belongs to the stream, set in `AriCtl` or `AriMixer`. The ARI modes do
not record; a program that records needs a real driver's mode.

## Which mode to choose

| Mode ID | Name |
| --- | --- |
| `0x00480001` | ARI:16 bit stereo++ |
| `0x00480002` | ARI:16 bit mono |
| `0x00480003` | ARI:HiFi 16 bit stereo++ |
| `0x00480004` | ARI:HiFi 16 bit mono |

The plain 16-bit modes come first because they suit a 68020 or 68030.
AHI's HiFi mixer costs about 15 percentage points more of a 68030/50 for
the same program, and ARI's output is 16-bit anyway. Use HiFi on a 68040
or 68060 if you want AHI's better mixing.

Frequencies offered: 8,000, 11,025, 16,000, 22,050, 32,000, 44,100 and
48,000 Hz. Whatever the program asks for is rounded to the nearest of
these. The stream is then resampled to ARI's output rate, so choosing
the output's own rate in AHI prefs (22,050 Hz for Paula, or the card's
rate) saves CPU.

The stream plays on ARI's default output. Move it to another with
`AriCtl` once it is playing: `AriCtl HippoPlayer OUTPUT=2`.

## AHI 4 and AHI 6

`ari.audio` works under both AHI 4 (4.18 is the common version) and AHI
6. Under both, the same program plays the same samples through ARI as it
does on a card directly; this is checked by the tests. One difference
to know about: a device unit (AmigaAMP's path) adds AHI's own 20 ms
passes, and under AHI 6 that path is a little slower to be heard than
under AHI 4, about 80 to 90 ms from a sound being started to it being
heard, against 50 to 70 ms. Low-level programs are heard in about 60 ms
under either, sooner than on a card directly.

## Switching back

Choose a real driver's mode for the unit in AHI prefs again, and save.
Nothing else is needed. The AHI program sees ARI's mode and a card's
mode alike. Do this before uninstalling ARI, or the unit is left on a
mode that no longer exists and its programs fail to open.

## Sharing a card

If ARI hosts a sound card (`OUTPUT=ahi:...`), do not also select that
card's own mode for an AHI unit. Both would want the card, and whichever
takes it first has it. A card such as the Toccata is held by one program
at a time:

- If ARI has it, the AHI program's allocation fails, as it would if
  another AHI program had the card.
- If the AHI program has it, ARI's output reports `taken`, its streams
  play on unheard (`silenced`), and ARI asks for the card again once a
  second until the program frees it.

ARI holds the card only while it has streams and for the hold time
after, so an AHI program that uses the card directly between ARI's
streams gets it. See [Sharing Paula](Sharing-Paula.md); a card is
shared the same way.

With `ari.audio` selected for the unit instead, both play through ARI
and the card is never fought over.

## What costs CPU

An AHI program through `ari.audio` costs ARI's stream plus AHI's own
mixer, which runs once per program. On a 68030/50 with the card and ARI
at 22,050 Hz, one program with one voice is about 35% in a 16-bit mode
and about 50% in HiFi, against about 14% on the card directly through
AHI alone; two 16-bit programs are about 48%. On a 68060/50 at 44.1 kHz,
players such as Play16, HippoPlayer and DeliTracker take about a third,
and AmigaAMP decoding MP3 about three quarters, against about half
directly. What happens when the CPU runs out is under
[Overload and priorities](Troubleshooting-and-FAQ.md#overload-and-priorities).

If the server quits while an AHI program plays (`AriCtl QUIT FORCE`),
the program carries on unheard until it stops by itself; the machine is
not disturbed.
