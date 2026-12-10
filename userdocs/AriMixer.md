# AriMixer

`AriMixer` is the mixer window: the outputs and their streams as
sliders, switches and meters, following the server as programs come and
go. It is a commodity, so it stays running with its window closed and
comes back on a hotkey. Everything it does goes through `ari.library`,
as any program's would, so `AriCtl` and the mixer always agree.

It needs the ReAction classes (window, layout, button, slider, checkbox,
fuelgauge and label), which means OS 3.2, or OS 3.5 or 3.9. On an older
system it says so and quits.

Start it from its icon in `SYS:Tools` (or wherever the installer put
it), or from a Shell with `Run >NIL: SYS:Tools/AriMixer`. Starting a
second copy opens the first one's window instead, if it was closed.

## The window

The window has one group for each output, titled `Output n:` and its
name, with `(default)` after the default output. The group's first row
shows the output's state and rate, then:

- **Master**, a slider from 0 to 200%, the output's gain;
- **Mute**;
- **Release**, a button that stays pressed while the output's hardware
  is released, as `AriCtl RELEASE` does; press it again to resume;
- two meters, left above right, showing the top 60 dB of the output's
  peak level.

An output that failed to open shows its state and the reason, and no
controls.

Under the output's row is a row for each stream playing on it: its name
and owner and its state (and its underrun count, if any), a **Gain**
slider from 0 to 200%, a **Pan** slider from -100 to 100, a **Mute**
switch and its meters. Sliders take effect when released. `AriCtl` can
set gains above 200%; the slider then shows 200.

The window redraws itself when streams or outputs come and go, and the
controls follow changes made elsewhere, by `AriCtl` or by the program
itself. Meters are read ten times a second while the window is open. The
window shows up to 48 rows, outputs and streams together; beyond that it
says so.

When the server is not running the window says so and offers a **Start
the server** button. The mixer also looks for the server once a second
and fills the window when it appears, and empties it again if the server
quits.

Closing the window with its close gadget hides it; the mixer keeps
running. To end it, use Quit in the Project menu or Remove in Exchange.
Ctrl-C ends it too, but only reaches it from a Shell that started it in
the foreground; after `Run`, use the Shell's `Break` command on its
process, or Exchange.

## The menus

| Menu | Item | Key | Does |
| --- | --- | --- | --- |
| Project | About... | `?` | Shows the version |
| Project | Hide | `H` | Closes the window; the mixer runs on |
| Project | Quit | `Q` | Ends AriMixer |
| Settings | Use stream settings | `U` | Like `AriCtl USE` |
| Settings | Save stream settings | `S` | Like `AriCtl SAVE` |

The keys are used with the right Amiga key. Use and Save keep the gain
and mute of every stream now open, into `ENV:ARI/Streams` (Use) or into
`ENVARC:` as well (Save), as described under
[Keeping stream settings](Shell-Commands.md#keeping-stream-settings).

## Tool types

Set these in the icon's tool types, or as `KEY=value` arguments from the
Shell:

| Tool type | Default | Meaning |
| --- | --- | --- |
| `CX_PRIORITY=n` | `0` | The commodity's priority in Exchange |
| `CX_POPKEY=key` | `ctrl alt m` | The hotkey that shows the window |
| `CX_POPUP=YES` or `NO` | `YES` | Open the window when AriMixer starts |
| `RELEASEKEY=key` | none | A hotkey that releases the hardware |

Hotkeys are written as Commodities expects them: qualifiers and a key,
such as `ctrl alt m` or `lalt f10`. A hotkey that Commodities cannot
make is reported and left out.

The icon as shipped has the first three set, and `RELEASEKEY=ctrl alt r`
in parentheses, which disables it; remove the parentheses to use it.

`CX_POPUP=NO` starts the mixer hidden, which suits `WBStartup` or
`S:User-Startup`.

## Hotkeys and Exchange

The pop key opens the window if it is closed. The release key, if you
set one, releases the Paula output, or the default output if there is no
Paula, and pressing it again takes the hardware back. It works whether
the window is open or not, as long as the server is running. This is the
quickest way to hand Paula to a game or demo and get it back afterwards;
see [Release and resume](Sharing-Paula.md#release-and-resume).

In Exchange the mixer appears as `AriMixer`. Show and Hide open and
close the window, Disable and Enable switch its hotkeys off and on, and
Remove ends it.
