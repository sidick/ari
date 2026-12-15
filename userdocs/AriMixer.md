# AriMixer

`AriMixer` is the mixer window: an output chosen at the top and a strip
of slider, switches and meters for each stream playing on it, following
the server as programs come and go. It is a commodity, so it stays running with its window closed and
comes back on a hotkey. Everything it does goes through `ari.library`,
as any program's would, so `AriCtl` and the mixer always agree.

It needs the ReAction classes (window, layout, button, slider, checkbox,
chooser, scroller, fuelgauge and label), which means OS 3.2, or OS 3.5
or 3.9. On an older
system it says so and quits.

Start it from its icon in `SYS:Tools` (or wherever the installer put
it), or from a Shell with `Run >NIL: SYS:Tools/AriMixer`. Starting a
second copy opens the first one's window instead, if it was closed.

## The window

The window is made for 640x256 and is laid out from the top down. It
can be resized, and uses the extra room for taller strips and more of
them.

**The top rows** belong to one output at a time:

- **Output**, a pop-up chooser listing every output as `1: paula
  (default)`, with `(failed)` or `(refused)` after an output that did not
  open. Choose one and the rest of the window shows that output. Beside
  it a box shows the output's rate and state: `22030 Hz, active`,
  `released`, `standby`, or `taken` with the reason.
- **Release**, which hands the output's hardware to another program, as
  `AriCtl RELEASE` does. While it is released the button reads
  **Resume**; press it to take the hardware back.
- **Master**, a slider from 0 to 200%, the output's gain, with its value
  as a button (press it to return to 100%) and **Mute** for the whole
  output.

**The strips** fill the middle of the window: one vertical strip for each
stream playing on the selected output, in the order they were opened.
From the top a strip has the stream's name, its owner (the program that
opened it), its state, a vertical **gain** slider from 0 to 200% beside
two meters (left and right), the gain as a value button, a **pan**
slider from -100 to 100 with its value button (`C`, `L50`, `R100`), and
a **mute** check box. The states are `playing`, `waiting`, `underrun`,
`drained`, `silenced` and `dropped`. Names and owners are cut to fit the
strip; hold the pointer over a strip for a hint with the full text
(OS 3.2). The meters show the top 48 dB of the stream's peak level, ten
times a second while the window is open. A gain set above 200% with
`AriCtl` shows its true figure on the button, and the slider rests at the
top. The value buttons reset: gain to 100%, pan to centre.

When more streams are playing than the window has room for, a **scroller**
under the strips moves along them: its arrows one strip, its trough a
screenful. The mouse wheel scrolls too, one strip a notch.

**The status line** at the bottom says what the server is doing, such as
`Server running: 2 streams, 3 outputs`. When ARI is out of time and has
reduced its resampling it says so: `Overloaded: resampling reduced`, and
how many streams it has dropped if it has had to. A stream that was
dropped shows `dropped` as its state.

The window follows the server. Streams appear and leave, and the sliders
move when `AriCtl` or the program itself changes a value. Sliders take
effect as you drag them.

**Other states.** If the output chosen is released, standby, failed or
refused, the master controls and the area below say so: a released
output's streams read `silenced`; an output with no streams shows `No
streams on this output.`; one that failed or was refused shows its
reason in place of the strips, with the master controls ghosted.

When the server is not running the window says `The ARI server is not
running.` with a **Start** button. The mixer also looks for the server
once a second: the window fills when it appears, and returns to this
state if the server quits.

Closing the window with its close gadget hides it; the mixer keeps
running. To end it, use Quit in the Project menu or Remove in Exchange.
Ctrl-C ends it too, but only reaches it from a Shell that started it in
the foreground; after `Run`, use the Shell's `Break` command on its
process, or Exchange.

## Keyboard and mouse

The underlined letters in the window work with no qualifier: `O` opens
the output chooser (`O` and Shift-`O` step to the next and previous
output), `M` and Shift-`M` move the master slider by 1%, `T` toggles the
master Mute, `L` Release, `E` Resume, and `S` Start when the server is not
running.

One strip is the current strip, its name highlighted. Cursor left and
right move to the previous and next strip, scrolling to keep it in view.
For the current strip:

| Key | Does |
| --- | --- |
| Cursor up, down | Gain up or down by 1%; with Shift, by 10% |
| Alt and cursor left, right | Pan left or right by 5; with Shift, by 25 |
| Space | Toggles its Mute |
| Backspace | Resets gain to 100% and pan to centre |

## The menus

| Menu | Item | Key | Does |
| --- | --- | --- | --- |
| Project | About... | `?` | Shows the version |
| Project | Hide | `H` | Closes the window; the mixer runs on |
| Project | Quit | `Q` | Ends AriMixer |
| Settings | Use stream gains | `U` | Like `AriCtl USE` |
| Settings | Save stream gains | `S` | Like `AriCtl SAVE` |
| Stream | Mute | `M` | Toggles the current strip's Mute |
| Stream | Reset | `R` | Gain to 100%, pan to centre |
| Stream | Move to output | | Moves the current stream to another output |

The keys are used with the right Amiga key. Move to output opens a list
of the outputs, the stream's own checkmarked and any that failed
ghosted; the stream's strip leaves this output and the status line says
`Moved tone.wav to 2: null`. If the server refuses the move, a requester
gives the reason. The Stream menu is ghosted when there is no current
strip or no server.

Use and Save keep the gain and mute of every stream now open, into
`ENV:ARI/Streams` (Use) or into `ENVARC:` as well (Save), as described
under [Keeping stream settings](Shell-Commands.md#keeping-stream-settings).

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
