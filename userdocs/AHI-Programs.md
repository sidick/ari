# AHI Programs

AHI programs do not know about ARI, and they do not need to. ARI has an
`ahi.device` of its own, and AHI programs that use it play through ARI
unchanged, with no AHI installed. Each AHI program becomes its own ARI
stream, named after the program, with its own gain, mute and meter, and
several can play at once: two trackers, a player and a game, and the
programs that use AHI's device units (AmigaAMP, say) alongside them.

There are two ways to run AHI programs through ARI:

- **ARI's own `ahi.device`** (the usual way, and the default when AHI is
  not installed). It goes in `DEVS:`. If AHI is installed, the installer
  asks whether to use ARI's in its place; AHI's is set aside as
  `DEVS:ahi.device.stock`, and `Deinstall-ARI` puts it back.
- **Keeping AHI** and adding `ari.audio`, an AHI driver. You choose one
  of its "ARI:" modes in AHI prefs, and AHI's own mixer sends its output
  to ARI. This is for a machine that needs AHI itself.

Either way the AHI program is unchanged. See
[Installation](Installation.md) for choosing.

## ARI's own ahi.device

Nothing needs setting up. A program that opens `ahi.device`, or asks
AHI for its default mode, plays through ARI's default output (see
[Outputs](Outputs.md)). The device starts the server if it is not
running, which can take a moment the first time. If the server cannot
start, opening a unit or allocating audio fails and the program
reports it as it would any AHI error.

Both of AHI's interfaces work:

- **The low-level interface** (most trackers, players and games). Each
  program that allocates audio is its own stream, with its own channels,
  sounds, player hook and sound hook. Several programs can do this at
  once, which plain AHI does not allow.
- **The device interface** (units 0 to 3, `CMD_WRITE`; AmigaAMP and
  most players use this). Each program that opens a unit is its own
  stream too, so two programs on one unit are mixed by the server and
  each has its own volume, where plain AHI would give them one. A
  program's writes play together unless it links them for double
  buffering, which plays without a gap. `CMD_STOP`, `CMD_START`,
  `CMD_FLUSH`, `CMD_RESET` and aborting a write all work.

The mixing is AHI's: what a program plays through ARI sounds as it does
through AHI 4.18, volume for volume and pan for pan. This was measured
against AHI 4.18 for the pan and volume laws, how loud a voice is for
the number of channels the program asked for, 8-bit and 16-bit
samples, and the rate conversions; they agree to a hundredth of a
decibel. A program that plays one voice on a unit of four channels is
a quarter as loud as one on a unit of one channel, as it is in AHI.

### The modes

AHI's mode requester and `AHI_BestAudioID()` list ARI's modes. Programs
that save a mode ID in their settings keep working:

| Mode ID | Name |
| --- | --- |
| `0x00480001` | ARI:16 bit stereo++ |
| `0x00480002` | ARI:16 bit mono |
| `0x00480003` | ARI:HiFi 16 bit stereo++ |
| `0x00480004` | ARI:HiFi 16 bit mono |

The plain modes play the nearest sample when a sound is played at a rate
other than the mixing rate; the HiFi modes interpolate, which sounds
better and costs more CPU (about 12% of a 68030/50 a voice, against 5%).
A mode ID ARI does not know, such as one saved for a sound card under
AHI, plays on the default mode rather than failing. The mixing rates
offered are 8,000, 11,025, 16,000, 22,050, 32,000, 44,100 and 48,000 Hz;
a program's request is rounded to the nearest.

The mode requester a program opens with `AHI_AudioRequest()` is ARI's:
it lists these modes, with a rate gadget and a default entry when the
program asks for them. It has no information window.

### Which unit plays how

AHI prefs does not apply, because there is no AHI to read it. Each unit,
and the low-level interface, plays as `ENV:ARI/Units` says: the mode, the
rate, the channels a unit's writes are scaled by, and which of ARI's
outputs it plays on. A unit with no line plays at 22,050 Hz in
`ARI:16 bit stereo++` on the default output, scaled for four channels,
which is AHI's own default. The low-level line gives what a program gets
by asking for AHI's default mode or rate. See
[Settings Reference](Settings-Reference.md#units). The volume in an AHI
program's own settings still works; it is the program's.

Once playing, a stream is moved to another output like any other, with
`AriCtl` or `AriMixer`: `AriCtl AmigaAMP OUTPUT=2`.

### What it does not do

ARI's `ahi.device` is for playing. It does not:

- record (`CMD_READ`, the record hook): a program that records needs a
  real driver's mode and AHI itself;
- play samples backwards (ping-pong loops), or 32-bit and 7.1 samples,
  which are AHI 6 additions;
- do AHI's echo, DSP mask or output-buffer effects (master volume and
  channel information work);
- provide the `AUDIO:` handler or AHI's preferences program, which are
  parts of AHI and not used here;
- offer a hardware mixing mode: AHI programs are mixed in software,
  as AHI does for Paula.

It reports itself as AHI version 4, which is what nearly all Amiga AHI
software is written for. A program that asks for version 6 of the device
fails to open it. Two small differences from AHI 4.18: a volume above 2.0
plays (AHI is silent at 4.0), and `AHI_SetSound()` with a length of 0 and
an offset plays to the end of the sample rather than past it.

## Keeping AHI: ari.audio

If you keep AHI, `ari.audio` is an AHI driver the installer puts in
`DEVS:AHI` with its mode file in `DEVS:AudioModes`. Open AHI's
preferences program. For each unit you want to route through ARI, choose
one of the modes whose name starts with `ARI:` (the same four as above)
and save. Low-level programs use the **Music unit**; programs that play
through the device interface use **Unit 0** to **Unit 3**, usually unit
0.

Here AHI is doing the mixing, so a program costs ARI's stream plus AHI's
own mixer, and the mixing rate is AHI prefs' rather than
`ENV:ARI/Units`'. The volume slider in AHI prefs has no effect on an
ARI mode; gain belongs to the stream. Programs that share an AHI device
unit are merged into one stream for the unit, named `AHI device unit`.
Under both AHI 4 and AHI 6 the same program plays the same samples
through ARI as on a card directly; the tests check this. The device
unit's path adds AHI's own 20 ms passes, and under AHI 6 it is a little
slower to be heard, about 80 to 90 ms from a sound being started to it
being heard, against 50 to 70 ms under AHI 4. Low-level programs are
heard in about 60 ms under either.

A program that plays through `ari.audio` costs more CPU than through
ARI's own device, because AHI's mixer runs first. On a 68030/50 with the
card and ARI at 22,050 Hz, one program with one voice is about 35% in a
16-bit mode and about 50% in HiFi, against about 14% on the card
directly through AHI alone. What happens when the CPU runs out is under
[Overload and priorities](Troubleshooting-and-FAQ.md#overload-and-priorities).

## Switching

Run `Install-ARI` again and answer the question about ARI's own
`ahi.device` the other way (at the Average or Expert level). Choosing
ARI's device sets AHI's aside and removes `ari.audio`; choosing to keep
AHI puts AHI's `ahi.device` back and installs `ari.audio`. Restart the
Amiga afterwards, so that programs load the right `ahi.device`.

`Deinstall-ARI` puts AHI's `ahi.device` back if ARI's had replaced it.
With ARI's device installed and no AHI to put back, AHI programs need
AHI installed again once ARI is removed. With `ari.audio`, choose a real
driver's mode in AHI prefs for the units first, or they are left on a
mode that no longer exists.

## Sharing a card

If ARI hosts a sound card (`OUTPUT=ahi:...`), do not also select that
card's own mode for an AHI unit under real AHI. Both would want the
card, and whichever takes it first has it. A card such as the Toccata is
held by one program at a time:

- If ARI has it, the AHI program's allocation fails, as it would if
  another AHI program had the card.
- If the AHI program has it, ARI's output reports `taken`, its streams
  play on unheard (`silenced`), and ARI asks for the card again once a
  second until the program frees it.

ARI holds the card only while it has streams and for the hold time
after, so an AHI program that uses the card directly between ARI's
streams gets it. See [Sharing Paula](Sharing-Paula.md); a card is
shared the same way. With ARI's own `ahi.device`, or an `ari.audio`
mode, the AHI programs play through ARI and the card is never fought
over.

## What costs CPU

Through ARI's own device, an AHI program costs the mixing of its voices
and ARI's stream. Measured on a 68030/50, a voice at 44.1 kHz mixed to a
22,050 Hz output costs about 5% in the plain modes and about 12% in HiFi,
and ARI's mix of the stream comes on top. A program that plays many
voices at once, or many programs, adds up; ARI's overload policy then
drops streams (never the oldest), where AHI would slow down. Each
program is a stream of its own: in a test of six programs at once on a
68030/50 the server dropped some, where AHI played all six. See
[Overload and priorities](Troubleshooting-and-FAQ.md#overload-and-priorities).

If the server quits while an AHI program plays (`AriCtl QUIT FORCE`),
the program carries on unheard until it stops by itself; the machine is
not disturbed. ARI's `ahi.device` starts the server again the next time
a program that has a unit open writes to it, or opens one.

AmigaOS closes nothing for a program that ends without freeing its audio
or closing its unit. ARI's device notices the program has gone and stops
its sound; the few kilobytes it held stay until you restart, as they
would for any program that leaves a device open. A program started
from a Shell with no `Run` is the Shell's task, so its end is noticed when
the Shell runs another command.
