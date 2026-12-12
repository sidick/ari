# AriMixer 1.0: the main window

The design for AriMixer's window, to be built in `tools/arimixer.c`. It
follows the Amiga User Interface Style Guide (1991) and the ReAction
classes of OS 3.2 (also 3.5/3.9 with their classes). What is agreed and
not reopened here: an operational mixer, not an administration console;
640x256 with Topaz 8 is the case it must fit; an output selector across
the top, the selected output's controls under it, channel strips for that
output's streams, a status line; output management is a later tool.

Terms: "Q12" is the API's gain unit (4096 = 100%, up to 32768 = 800%);
"percent" is what AriCtl shows and what the mixer shows too. Pan is
−100 (left) to 100 (right), 0 centre, as AriCtl's PAN. Peaks are 0 to
32767 after gain, released by the server at about 20 dB/s (`docs/api.md`).

## 1. Layout

### 1.1 The 640x256 case (PAL, Topaz 8)

The window opens on the default public screen, 640 wide, below the screen
title bar: outer 640x245 at (0,11). Title bar 11, side borders 4, bottom
border 11 with the sizing gadget (`WA_SizeBBottom`), so the layout gets
632x223. One `window.class` object, `WINDOW_Layout` a vertical
`layout.gadget` with `LAYOUT_SpaceOuter` (4 px) and inner spacing 4.

```
+-[o]--AriMixer---------------------------------------------------[^][#]+
| Output [1: paula (default)        v]  22030 Hz, active        [Release]|  row 1: 14 px
| _Master [=========|==============] [100%] [ ] Mute                     |  row 2: 14 px
| +-tone.wav--+-tone.8svx-+-third-----+-AmigaAMP--+-HippoPlay-+-ProTrack-+|
| | AriPlay   | AriPlay   | AriPlay   | AmigaAMP  | HippoPlay | PT-Play  ||  name 8
| | playing   | playing   | underrun  | playing   | silenced  | dropped  ||  owner 8
| |  ^  ||    |  ^  ||    |  ^  ||    |  ^  ||    |  ^  ||    |  ^  ||   ||  state 8
| |  |  ||    |  |  ||    |  |  ||    |  |  ||    |  |  ||    |  |  ||   ||
| |  #  ||    |  |  ||    |  #  ##    |  #  ##    |  |  ||    |  |  ||   ||  gain slider
| |  |  ##    |  #  ##    |  |  ##    |  |  ##    |  #  ||    |  #  ||   ||  + L/R meters
| |  v  ##    |  v  ##    |  v  ##    |  v  ##    |  v  ||    |  v  ||   ||  (64 px)
| |  [ 50%]   |  [100%]   |  [100%]   |  [ 80%]   |  [100%]   |  [100%]  ||  14
| | <---|--->  | <--|---->  | <---|--->  | <-|----->  | <---|--->  | <---|--->||  pan 12
| | [C] [ ]Mute| [L50][x]Mute| [C] [ ]Mute| [R25][ ]Mute| [C] [ ]Mute| [C] [ ]Mute||  14
| +-----------+-----------+-----------+-----------+-----------+----------+|
| [<][=======|                                                        ][>]|  scroller 11
| Server running: 7 streams, 3 outputs                                    |  status 8
+-------------------------------------------------------------------[\]--+
```

Rows and their classes:

| Row | Height | Contents (left to right) |
| --- | --- | --- |
| 1 Output | 14 | `label` "_Output"; `chooser` (`CHOOSER_DropDown`, labels "1: paula (default)", "2: null", "3: nonesuch"); `button` `GA_ReadOnly` display box with rate and state ("22030 Hz, active"), weight 100; `button` "Re_lease"/"Resu_me", fixed width of the longer label |
| 2 Master | 14 | `label` "_Master"; `slider` horizontal, `SLIDER_Min` 0 `SLIDER_Max` 200, weight 100; `button` level "100%" (6 chars wide; a click resets to 100%); `checkbox` "Mu_te" |
| 3 Strips | rest (152) | horizontal `layout.gadget`, `LAYOUT_BevelStyle` none, holding up to N strip layouts (section 2) and a trailing `space` so partial fits do not stretch |
| 4 Scroller | 11 | `scroller` horizontal, `SCROLLER_Arrows`; `SCROLLER_Total` streams, `SCROLLER_Visible` N, `SCROLLER_Top` first strip. Hidden (zero height, `space`) when all strips fit |
| 5 Status | 8 | `label` left-aligned; the text in section 3 |

Arithmetic: 223 − (14 + 14 + 11 + 8) − 4·4 (gaps) − 2·4 (outer) = 152 px
for the strips. A strip is 104 px wide (12 Topaz characters plus the
group bevel and 4 px of spacing), so floor(632 / 104) = 6 strips fit
before the scroller appears. A bevelled strip 152 px high leaves 64 px of
gain-slider travel (section 2.1), against about 14 px today.

Why a single ReAction scroller and not a scrollable layout: `layout.gadget`
has no virtual area. The strips area holds N fixed strip objects
(N = how many fit) and binds them to streams; scrolling rebinds them with
`SetGadgetAttrs` (name, owner, state, levels), never a relayout. This is
the cheapest honest implementation and also how the window stays
responsive on a 68030 with 20 streams.

### 1.2 Larger windows and other fonts

Everything is sized from the screen font (`layout.gadget` does this; the
"12 characters" of the strip width are `12 * tf_XSize`, which on a
proportional font is generous rather than tight). The window is resizable
(`WA_SizeGadget`, `WA_Zoom` to the title bar) with `WA_MinWidth`/
`WA_MinHeight` = the layout's minimum: rows 1–2, one strip at its minimum height (the
fixed parts plus 32 px of slider travel), the scroller and the status
line. On growth: width gives more strips (N recomputed on `WMHI_NEWSIZE`,
strips created or disposed, `RethinkLayout`); height goes entirely to the
strips (gain travel and meters), rows 1, 2, 4, 5 are fixed height
(`CHILD_WeightedHeight` 0). At 640x512 interlaced the travel is about 320
px; at 1024x768 with a 13-px font, 9 strips of 156 px.

```
 larger (e.g. 800x600, 10-px font): same rows, 7 strips, tall sliders
+-[o]--AriMixer--------------------------------------------------------[^][#]+
| Output [1: paula (default)   v]  44100 Hz, active                 [Release]|
| Master [==============|========================] [100%] [ ] Mute           |
| +--------+--------+--------+--------+--------+--------+--------+           |
| | strip  | strip  | strip  | strip  | strip  | strip  | strip  |  (space)  |
| |  ...   |  ...   |  ...   |  ...   |  ...   |  ...   |  ...   |           |
| | (gain travel grows with the window)                          |           |
| +--------+--------+--------+--------+--------+--------+--------+           |
| Server running: 4 streams, 2 outputs                                       |
+-----------------------------------------------------------------------[\]--+
```

If the user's font makes the minimum window wider or taller than the
screen (style guide: design for Topaz 8, fall back to it), the tool opens
`topaz 8` and passes it as `GA_TextAttr` to the layout tree before
opening; it does not refuse.

### 1.3 Scrolling the strips

- Scroller: arrows one strip, trough a viewful less one (so no strip is
  skipped), drag live.
- Mouse wheel over the window (`IDCMP_RAWKEY` `NM_WHEEL_UP`/`DOWN`,
  `NM_WHEEL_LEFT`/`RIGHT`): one strip per notch. Wheel over a slider is
  deliberately not a value change: on 3.2 the slider class takes the wheel
  itself when the pointer is over it, which is fine and expected.
- Keyboard: section 4.

## 2. Strips

### 2.1 Orientation: vertical

Vertical, like a hardware mixer, for three reasons. (a) Travel: 64 px at
640x256 and all of any extra height, versus a horizontal row where a
decent slider steals the width the name needs and 9 rows of 16 px put
every slider at the same small knob and the meter at a 6-px bar. (b) The
meter stands beside the fader it answers to, the one glance that an
operational mixer is for. (c) Six strips in 632 px are plenty for the
usual case (one to four players); more scroll. The cost is a 12-character
name, handled in 2.5.

### 2.2 Contents, top to bottom

A strip is a vertical `layout.gadget`, `LAYOUT_BevelStyle BVS_GROUP`,
`LAYOUT_Label` the stream name (the group's title, so it costs no row),
`LAYOUT_SpaceOuter`, inner spacing 2, `CHILD_MinWidth` 96:

| Part | Class | Height | Notes |
| --- | --- | --- | --- |
| Name | the group label | — | `ARIA_Name`, truncated (2.5) |
| Owner | `label` | 8 | `ARIA_Owner`, truncated |
| State | `label` | 8 | playing, waiting, underrun, drained, silenced, dropped (3.6) |
| Gain + meter | horizontal layout: `slider` vertical, `SLIDER_Invert` (100% nearer the top), `SLIDER_Min` 0 `SLIDER_Max` 200, `SLIDER_Ticks` 5 (0, 50, 100, 150, 200), `SLIDER_ShortTicks`; `fuelgauge` x2 vertical (`FGORIENT_VERT`), 6 px wide each, no text | flexible, min 32 | The slider gets the weight; the gauges are fixed width |
| Gain value | `button` "100%" | 14 | The value; a click resets to 100% (4.3) |
| Pan | `slider` horizontal, −100..100, `SLIDER_Ticks` 3 (left, centre, right) | 12 | |
| Pan value + mute | horizontal layout: `button` "C"/"L50"/"R100"; `checkbox` "Mute" (no shortcut letter, there are many) | 14 | The pan button resets to centre |

Fixed heights sum to 8+8+14+12+14 = 56, plus 5 gaps of 2 and 12 for the
bevel and outer spacing: 78; 152 − 78 = 74 px for the gain/meter row, of
which the slider's end caps take about 10, so ~64 px of travel.

### 2.3 Values and units

- Gain: percent, as AriCtl prints it, integer, 0 to 200 on the slider.
  Above 200% (set by AriCtl, up to 800%) the knob pins at the top and the
  value button shows the true figure ("350%"); the first drag brings it
  into range. Shown on the button only, not beside the slider
  (`SLIDER_LevelFormat` would widen the strip). No dB: AriCtl accepts dB
  but prints percent, and a 12-character strip has room for one unit.
- Pan: "C", "L50", "R100" on the button (AriCtl's "50% left" does not
  fit under the slider; the bubble help spells it out: "Pan: 50% left").
- Master gain: the same scale and button as a strip gain, horizontal.

### 2.4 The meter

Two `fuelgauge.gadget`s (left, right) beside the gain slider, filled from
`ARIA_PeakLeft`/`Right`. The level shown is not linear: the server's
0..32767 is mapped through a 32-entry table to a dB scale of −48 dB at
the bottom to 0 dB at the top (so a −12 dB signal fills three quarters,
instead of a quarter). Updated at 10 Hz from a `timer.device` `UNIT_VBLANK`
request while the window is open and the server runs; a gauge is only
`SetGadgetAttrs`'d when its mapped level changed, so a silent mixer costs
nothing. Peak hold: none in 1.0; the server's 20 dB/s release gives the
ballistics, and a hold mark would need a custom gauge. Colour: the
gauge's own fill (`FILLPEN`, blue on a stock palette); no red zone — the
mix format clips at 32767 and a value at the top is the warning. On a
2-bitplane Workbench the fill pen is still distinct.

Where a stock class falls short: the vertical fuelgauge is V47
(OS 3.2). On 3.5/3.9 (`fuelgauge.gadget` 44) `FUELGAUGE_Orientation` is
unknown and the gauge draws horizontally; the tool then puts the two
gauges horizontally under the gain value instead (same objects, a
different layout branch, 12 px taller). No custom BOOPSI class is needed
anywhere in this design.

### 2.5 Names, owners and long text

The name is truncated to the strip's width (12 characters at Topaz 8) by
cutting at the last whole character, no ellipsis (Topaz has no narrow
one; three dots cost a quarter of the width). The full name, owner and
state are the strip's bubble help (`GA_HintInfo` on every gadget of the
strip, the window's `WINDOW_GadgetHelp`): "tone.8svx (AriPlay), playing,
gain 100%, pan centre". On 3.5/3.9 there is no hint class and the help
is simply absent. Two streams with the same name and owner are shown as
they are; the order is the server's ID order, which is open order.

## 3. States

### 3.1 No server

Rows 1–4 are replaced by one centred `label` and a `button`; the menu
strip stays:

```
|                                                              |
|            The ARI server is not running.                    |
|                      [ _Start ]                              |
|                                                              |
| Server not running                                           |
```

"Start" calls `AriStartServer()`; while it waits (up to 2 s) the button
is ghosted and the window's pointer is the wait pointer. On failure a
requester: "AriMixer could not start the ARI server.\n\n<text of the
ARIERR_ code>" with "Continue". On success the window rebuilds with the
default output selected. The tool also notices the server going away
(`ARINF_QUIT`) and returns to this state.

### 3.2 Running, no streams

Rows 1 and 2 as usual; the strips area holds one centred `label`, "No
streams on this output." Status: "Server running: no streams, 2 outputs".

### 3.3 Output failed or refused

The chooser label reads "3: nonesuch (failed)" / "(refused)". When it is
selected: the display box reads "failed" or "refused", Master and Mute
are ghosted, Release is ghosted, and the strips area is one `label`
(wrapped to the width) with `ARIA_Reason`:

```
| Output [3: nonesuch (failed)      v]  failed                  [Release]|
| Master [=====================] [100%] [ ] Mute        (all ghosted)    |
|                                                                        |
|   Failed: unknown output (paula, null, file, ahi:MODEID)               |
|                                                                        |
```

### 3.4 Released, standby, taken, silenced

| Output state | Display box | Release button | Strips |
| --- | --- | --- | --- |
| active | "22030 Hz, active" | "Re_lease" | as usual |
| released | "22030 Hz, released" | "Resu_me" | as usual; each playing stream's state reads "silenced" |
| taken | "22030 Hz, taken: <ARIA_Reason>" | "Re_lease", enabled (the server stays released when it comes back) | streams "silenced" |
| standby | "22030 Hz, standby" | "Re_lease" | "No streams on this output." (standby implies none) |

One button, two labels, because the agreed design wants one control and
the state it toggles is visible beside it; the style guide's objection to
changing labels is to labels that hide what will happen, and
Release/Resume name the action each time.

### 3.5 Degraded

The status line carries it, in words, from `ARIA_Degraded` of the
selected output: level 1 "Overloaded: resampling reduced"; level n ≥ 2
"Overloaded: resampling reduced, n−1 stream(s) dropped". The dropped
streams' strips show the state "dropped". No colour and no gauge: a
level in words is honest about a ladder of six, and it must read on a
monochrome screen.

### 3.6 Stream states

The state line shows `ARIA_State` as one lower-case word: playing,
waiting (opened, nothing written yet), underrun (with the count in the
hint: "underrun, 3 underruns"), drained, silenced, dropped. A muted
stream is shown by its check box, not by the word. Removed streams
(`ARINF_REMOVED`) leave the strips area at once; strips to the right
shift left and the scroller's total shrinks.

### 3.7 The selected output disappearing

Outputs do not come and go while the server runs, so this happens only
with `ARINF_QUIT`, which returns to 3.1. Defensively, if `AriGetAttrs` on
the selected output fails with an error other than `ARIERR_NOSERVER`, the
chooser is rebuilt and the default output selected.

### 3.8 Very long names

A 60-character stream name or owner truncates per 2.5; the output
chooser's labels truncate to the chooser's width, which is 32 characters
(enough for "1: ahi:0x00020003 (default)"), and the full name is in the
output display box's hint.

## 4. Interaction

### 4.1 Keyboard

ReAction dispatches an underlined letter in a gadget's label to that
gadget (`window.class` handles `GA_Text` underscores). The letters, all
unique in the window:

| Key | Gadget | Shifted |
| --- | --- | --- |
| O | Output chooser: next output | previous |
| M | Master slider: +1% | −1% (auto-reverse at the ends per the style guide) |
| T | Master Mute toggle | — |
| L | Release | — |
| E | Resume (same button, other label) | — |
| S | Start (no-server state only) | — |

Strips have no letters (there may be twenty). Instead the window keeps a
"current strip", shown by rendering its name label in the highlight pen
(`FILLTEXTPEN` on a `FILLPEN` bar, as a selected list item), and handles
`WMHI_RAWKEY`:

| Key | Action |
| --- | --- |
| Cursor left/right | previous/next strip, scrolling to keep it visible |
| Cursor up/down | current strip's gain +1%/−1%; with Shift ±10% |
| Alt + cursor left/right | current strip's pan ∓5; with Shift ∓25 |
| Space | toggle the current strip's Mute |
| Backspace | reset the current strip's gain to 100% and pan to centre |
| Help | open the user guide at AriMixer's node (amigaguide.library; absent: a requester naming the guide) |
| Esc | nothing: the window is not a requester (Hide is in the menu; Right-Amiga-H) |

Return is not bound (style guide). Tab is left to ReAction (no string
gadgets, so it does nothing). Menu shortcuts are Right-Amiga, section 5.

### 4.2 Gain mapping

Linear in percent, 0 to 200, 100 at the centre of the travel, 1% per
step, ~3% per pixel at 640x256. Reasons: it is what AriCtl and
`ENV:ARI/Streams` use, so a figure seen in one is the same in the other;
the centre detent at 100% is found by eye and by the reset button; a dB
or audio-taper curve would need a table, a second unit and a choice
nobody has asked for. The range stops at 200% because 800% on a 64-px
slider makes 100% a 8-px zone; values above 200% remain reachable through
AriCtl and are displayed (2.3). No snapping: the slider's integer steps
are the snap, and 100% is exact at the centre tick.

### 4.3 Reset gestures

The gain value button resets to 100% and the pan value button to centre;
the Master value button likewise. These are real buttons (hint: "Gain
100%. Select to reset."), chosen over a double-click on the slider,
which `slider.gadget` does not report, and over Shift-click, which is not
discoverable. Backspace does both for the current strip (4.1).

### 4.4 Changes from elsewhere

The tool holds an `AriAddNotify` with `ARIN_Port` for `ARINF_ADDED |
REMOVED | CHANGED | STATE | QUIT`. On `CHANGED` it re-reads the object
and sets the gadgets, except the one the user is dragging: while a
slider's `GA_RelVerify`/`SLIDER_Level` drag is in progress (between the
first `WMHI_GADGETUP`-less level update and the release), updates to that
gadget from notifications are held, and applied at release only if the
user's final value was not sent (it always is, so in practice the user
wins and the next notification confirms). Everything else (another
stream's gain, a mute from AriCtl) updates live, which is what a mixer
driven from two places should do. Levels are sent on every slider
movement (`GA_RelVerify` with `SLIDER_Level` polling in `WMHI_GADGETUP`
and `IDCMP_MOUSEMOVE`), so the sound follows the knob; to keep the server
unflooded, at most one `AriSetAttrs` per `INTUITICKS` (10 Hz) per gadget,
and the final value on release.

### 4.5 The release-Paula hotkey

`RELEASEKEY` (tooltype and argument, as today) toggles `ARIA_Release` on
the Paula output, else the default output, whether or not the window is
open. The window, if open, follows through the notification: the display
box reads "released", the button reads "Resu_me". The popup hotkey
(`CX_POPKEY`, default `ctrl alt m`) opens or raises the window.

## 5. Menus, labels and messages

Project (Right-Amiga shortcuts): "About..." (?), "Hide" (H), "Quit" (Q).
Settings: "Use stream gains" (U), "Save stream gains" (S), separator,
"Create Icons?" is not applicable and is omitted. "Use" applies the
current stream gains and mutes for this session's future streams of those
names (AriCtl USE); "Save" writes them to `ENVARC:ARI/Streams` (AriCtl
SAVE). Both are ghosted without a server.

**Stream menu (added after review: the agreed design has a stream move to
another output, which the first draft left out).** A third menu, "Stream",
acts on the current strip (4.1) and is ghosted with no strip or no server:
"Move to output" opens a submenu with one item per output, labelled as the
chooser labels them ("1: paula (default)", "2: null"), the stream's current
output checkmarked and failed or refused outputs ghosted; choosing one sets
`ARIA_Output` on the stream, and the strip leaves this output's list (the
notification does the rest) with the status line saying "Moved tone.wav to
2: null". The same menu has "Mute" (M) and "Reset" (R, as Backspace). A
refusal from the server (`ARIERR_*`, for instance a stream whose ring cannot
serve the new output's quantum) is a requester with the text of the error and
"Continue". Right-Amiga shortcuts: Mute M, Reset R; Move has none (a submenu).

Gadget labels, exact: "_Output", "_Master", "Mu_te", "Re_lease" /
"Resu_me", "_Start", "Mute" (strips), the value buttons as in 2.3.

Hint texts (bubble help, OS 3.2): "Which output the strips below belong
to" (chooser); "The output's rate and state" (display box); "Frees the
hardware for another program" / "Takes the hardware back" (button);
"Gain of everything on this output" (master); "Mutes this output";
strips: "Gain 100%. Select to reset.", "Pan centre. Select to reset.",
"Mutes this stream", and the name/owner/state text of 2.5 on the name,
owner, state and meters.

Messages (style guide tone: short, say what happened, offer the way on):

- About: "AriMixer 1.0 (12.12.2026)\nThe mixer for ARI 1.0.\nServer:
  running, 2 outputs. Hotkey: ctrl alt m." Gadget: "Continue".
- Could not start: "AriMixer could not start the ARI server.\n\n<reason>"
  / "Continue".
- ReAction missing (OS 3.0/3.1): "AriMixer needs ReAction: AmigaOS 3.2,
  or 3.5/3.9 with its classes.\nARI itself runs on 3.0; AriCtl works
  there." / "Quit". (The requester is shown only when started from
  Workbench or a Shell with a window; from WBStartup with no window the
  tool just exits, as today.)
- Bad hotkey: "\"<text>\" is not a hotkey." / "Continue", then runs
  without it, as today.
- Second instance: none; the first's window is raised and the second
  exits (as today).

Window title: "AriMixer"; no project name, no version (About has it).

## 6. Visual rules

- Only system pens, through the classes: `TEXTPEN` labels, `FILLPEN`
  for the meter fill and the current-strip bar, `SHINEPEN`/`SHADOWPEN`
  bevels drawn by the layout. No custom imagery; the chooser's arrow,
  scroller arrows and check mark are the classes' own.
- Fonts: the screen font for everything; Topaz 8 only as the fallback of
  1.2. Nothing is sized in pixels except the meter width (6 px per
  channel, which Topaz-grid or not is readable) and spacing.
- The 640x256 case lies on the Topaz 8 grid: rows of 14 and 8, strips
  of 104 = 13 characters, labels at 8-px multiples, so no text is cut or
  straddles a bevel.
- 2-bitplane Workbench: the four pens are what the classes already use;
  the meter is blue on grey, the current strip bar blue with white text,
  ghosting is the stock dot pattern. Nothing depends on a colour beyond
  these, and every state is also a word (sections 3.4–3.6).
- Custom BOOPSI work: none. Stock classes cover it; the two compromises
  are the horizontal-meter branch on 3.5/3.9 (2.4) and no peak-hold mark.
  If a hold mark is wanted later, a subclass of `fuelgauge.gadget`
  drawing one line in `GM_RENDER` is the smallest custom class that
  would do it.

## 7. Implementation plan

Order, each step testable on volamos or by eye under Copperline:

1. The skeleton: window, menus, rows 1–2 and 5 bound to the live server,
   the no-server state with Start. Commodity, hotkeys, one-instance and
   the ReAction-missing exit come across from the current code unchanged.
2. One strip bound to one stream (gain, pan, mute, value buttons, name/
   owner/state), then N strips with the binding table and the scroller.
   Test with seven AriPlay loops.
3. Notifications: live updates, the drag rule of 4.4, remove/add.
4. Meters and the timer, the dB table (`tests/` gets a host test of the
   mapping, since it is a pure function; put it in `core/` only if the
   server also wants it, otherwise beside the tool).
5. The keyboard of 4.1 and the current-strip highlight.
6. Hints, About, the 3.5/3.9 meter branch, the Topaz fallback.
7. Resize behaviour; the user guide section and `docs/api.md` are not
   touched (the tool adds no API).

`scripts/mixertest` (Copperline, bench-030, OS 3.2.2, 640x256 Workbench)
keeps its structure and takes these screenshots, each after the
`Echo >ARI:run/mixer-N` marker as today:

| Screenshot | State |
| --- | --- |
| mixer-1 | opened with two streams on paula; paula selected |
| mixer-2 | after AriCtl sets one stream to 50% and master to 80% |
| mixer-3 | a third player added |
| mixer-4 | seven players: six strips and the scroller, then scrolled one right (mixer-4b) by a click on the arrow (coordinates from mixer-4) |
| mixer-5 | the chooser on "3: nonesuch": the reason in the strips area, master ghosted |
| mixer-6 | the release hotkey pressed: "released", "Resume", strips "silenced" |
| mixer-7 | the window resized taller by dragging the size gadget (keyboard-free, via CCP mouse) |
| mixer-8 | server quit (`AriCtl QUIT`): the Start button; then Start pressed and the window rebuilt (mixer-8b) |
| mixer-9 | optional: overload, by many 48 kHz players resampling on the 50 MHz 030; recorded if it reproduces, not a gate |

The script checks the window exists and the markers were hit; the
screenshots are for review by eye, as now. `scripts/failtest` keeps the
ReAction-missing and bad-hotkey cases.

Risks: (0) **the pan row is tight**: "[R100] [x]Mute" is a 4-character
button, a check box image and "Mute" in 96 px of strip, which at Topaz 8 is
about 100 to 104 px; check it first in step 2 and, if it does not fit, drop
the check box label to its image with the word in the hint, or put Mute on its
own 14-px row (the strips area has 74 px for the gain row and can lose 14);
(1) the slider's drag reporting on 3.2 versus 3.5 differs (the
drag rule of 4.4 needs both tried); (2) `FUELGAUGE_Orientation` absence on
3.5/3.9 needs the alternate branch tested on a 3.9 machine, which the
manifests do not yet have; (3) 10 Hz meter refresh with 6 strips and 12
gauges on a 68030 under RTG could cost a few percent, measured in the
soak test; (4) a proportional screen font widens the strip to
`12 * tf_XSize`, which on a wide font may fit only four strips at 640;
acceptable, scrolling covers it.

## 8. Decisions and open questions

Where the style guide and general practice disagreed:

- Changing button label (Release/Resume): chose one button with a label
  that names the next action, over two buttons or a check box
  ("Released?"); the guide's check box is for an attribute, and freeing
  the hardware is an action the user wants to see as one.
- Value buttons that also reset: the guide has no "display box that
  acts". A raised button with the value in it is honest (raised means
  selectable) and discoverable; a recessed display box would be purer but
  would need a second, hidden gesture.
- Cursor keys for strips: the guide binds letters, but twenty strips
  cannot have twenty letters; cursor keys with a visible current strip
  is the list-like convention it allows for scrolling lists.
- Gain linear 0–200%, not 0–800% and not dB: chosen for agreement with
  AriCtl and the usable 100% centre; the top of the API's range remains
  AriCtl's.
- The meter fill is dB-mapped, not linear: general practice (readable at
  normal levels) over "one value one length"; the mapping is documented
  with the gauge in the user guide.

Open questions, with the recommended answer:

1. Should the strips' Mute be a check box (as here) or a button that
   stays pressed (`GA_Selected` toggle button, as on a hardware mixer)?
   Recommend the check box: it is the guide's control for an on/off
   attribute and costs no width.
2. Should the meter keep a one-second peak-hold mark, which needs the
   small `fuelgauge` subclass of section 6? Recommend no for 1.0; record
   it in `docs/optimisation.md` as a UI lead.
3. Should "Save stream gains" also save the master gains (they are
   server settings, `ENV:ARI/Settings`, not stream lines)? Recommend no:
   the menu says stream gains, and the config tool will own the rest.

## 9. As built

The window of `tools/arimixer.c` follows sections 1–6; where OS 3.2.2's
classes (the test machine, `scripts/mixertest` on bench-030) would not do
what the design assumed, this is what was built instead, and why.

- **Meter class.** `fuelgauge.gadget`'s minimum width is 48 px (six
  characters, for its percentage figure) in either orientation, with or
  without text, and `CHILD_MinWidth`/`CHILD_MaxWidth` do not go below a
  class's own minimum (measured with `GM_DOMAIN`). The design's fallback,
  horizontal gauges under the value, costs 2 × 18 px of travel. So the
  meters are a private subclass of `fuelgauge.gadget` that overrides
  `GM_DOMAIN` alone (`meter_dispatch`, 20 lines; the rendering is the
  stock class's): the one custom class in the tool. A meter is 8 px wide
  (a 6 px fill inside the gauge's bevel), not 6.
- **Chooser.** `CHOOSER_PopUp`, not `CHOOSER_DropDown`: a drop-down shows
  a title, a pop-up shows the choice. Its label is "Output" without the
  underscore: window.class dispatches the O key to the chooser, which
  opens the list; the window handles O and Shift-O itself (next, previous
  output), as section 4.1 wants.
- **Strip Mute** is the check box without the word (risk 0 came true: with
  "Mute" the pan row is 84 px inside a 78 px strip at Topaz 8); the hint
  says "Mutes this stream". The pan row has no trailing space either.
- **Owner and state** are two read-only text buttons, 12 px each, not a
  two-line label of 8 px lines: a label image is not cleared when its text
  changes (the old text shows through, on scrolling and on a state
  change), and `button.gadget` draws "\n" as a box. The gain slider has
  about 60 px of travel at 640x256, against the design's 64.
- **Strip width.** A group's bevel takes 12 px of the strip's 96, so the
  name and owner are cut to 10 characters at Topaz 8, not 12. The group's
  `LAYOUT_InnerSpacing` 4 is 8 px between strips on 3.2; the pitch is
  measured from the laid-out strips after the first open and the window
  built again once if the estimate held too many (`measure_strips`).
- **Nothing is disposed while the window is open.** window.class keeps
  pointers to the gadgets for its keyboard handling: a key after
  `LAYOUT_RemoveChild` or `CHILD_ReplaceObject` in an open window crashed
  (80000004, 80000008). So the strips area is a `page.gadget` (page 0 the
  strips, page 1 the text of 3.2/3.3), strips are only ever added
  (`LAYOUT_AddChild` on OM_SET, layout.gadget 47; before 47 a new stream
  builds the window again), a stream that has gone leaves a blank, ghosted
  strip until the window is next opened, the scroller row is always there
  and ghosted when every strip is shown (not hidden), and a resize that
  changes the strip count builds the window again at its new size rather
  than creating or disposing strips in place.
- **The strips area's text** (no streams, failed, refused) is one line,
  not wrapped: a text button, for the same clearing reason as above.
- **`LAYOUT_DeferLayout`** is not used: with it, a child replaced from the
  input loop showed one relayout late. Resizes go through a rebuild, so
  nothing heavy runs in input.device's context.
- **Stack.** ReAction's layout overflowed a Shell's 4 KB stack (a double
  fault); the tool declares libnix's `__stack` of 32 KB.
- **Server gone.** `AriCtl QUIT FORCE` ended the server without an
  `ARINF_QUIT` reaching the tool; the 3.7 defence (`ARIERR_NOSERVER` from a
  call) returns the window to the Start state.
- **Live drag.** Sliders use `ICA_TARGET ICTARGET_IDCMP`, which window.class
  reports as `WMHI_GADGETUP` for every movement; a level is sent at most
  once per 100 ms tick and the last one at the next tick, and the server's
  notifications for that gadget are ignored for 300 ms after a send
  (section 4.4). Not exercised by the gate.
- **`scripts/mixertest`.** Markers are acknowledged both ways (the host
  writes `ack-N` when its actions for marker N are done; the guest waits
  for it): under seven players the 50 MHz 030 runs the window well below
  real time and fixed waits were not enough. Players four to seven play a
  22030 Hz tone (no resampling) and the server still reports degraded, so
  mixer-4's status line is also the overload case of 3.5 (mixer-9 is not
  taken separately). mixer-7 resizes the window smaller (a 256-line screen
  has no room to grow). mixer-8b needs the server in `C:`, which the
  script copies. The strips' keyboard is checked too (cursor right twice
  and space mute the third stream).
- **The scroller** is kept to the proportional gadget's contract
  (1 <= visible <= total, top <= total - visible): outside it (total 6,
  visible 6, or a text page's 0) a click on its arrow hung input.device.
- **Outputs changing** while the window is open (3.7 says they do not): a
  different count rebuilds the window; a changed label (failed, say) is
  edited with the list detached from the chooser, as the class requires.
- **"Moved ... to ..."** holds the status line for 3 s, since the move's
  own notification refreshes the line at once.
- The gate also checks Stream > Move to output (by mouse, `mixer-menu.png`
  and `mixer-3b.png`), the wheel (`mixer-4c.png`) and a live drag of the
  master knob (`AriCtl paula` shows the new gain).
- **Not tested here:** the 3.5/3.9 branch (horizontal meters, hints
  absent, the rebuild on a new stream), the Topaz 8 fallback of 1.2, and
  Help (amigaguide, `PROGDIR:ARI.guide` node `AriMixer`).
