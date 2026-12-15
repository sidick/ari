# Sharing Paula

Paula and a sound card can each be used by one program at a time. ARI
holds the hardware only while it has something to play, asks for it
politely, and gives it up when asked. This page is about Paula; a card
hosted through its AHI driver is shared the same way, as noted.

## The hold time

While no stream is open, ARI holds nothing. When the first stream opens,
ARI allocates Paula's channels through `audio.device` (all four in
14-bit mode, 0 and 1 in 8-bit mode) or takes the card. When the last
stream closes, ARI waits `HOLD` seconds (default 3) and then frees the
hardware again, reporting the output as `standby`. The next stream takes
it back.

So a program that plays through `audio.device` in the ordinary way, and
an AHI program using a card directly, can run between ARI's streams
without you doing anything. Set `HOLD 0` to free the hardware as soon as
the last stream closes, or a long hold to avoid the small cost of taking
it again. `HOLD` is in `ENV:ARI/Settings` and applies at once.

## Programs that take Paula from ARI

ARI asks `audio.device` for Paula's channels at precedence -90, which is
low. A program that asks at a higher precedence, which is nearly every
program that asks at all, takes the channels from ARI within a few
milliseconds. ARI's output then reports `taken`, with the reason `Paula
is in use by another program`. Its streams keep running in real time and
their sound is thrown away; each shows `silenced` instead of `playing`,
and programs that want to know are told (`AriPlay` prints `not heard`).
When the other program frees Paula, ARI takes it back and the streams
are heard again.

If a program already holds Paula when ARI's first stream opens, ARI
waits for it in the same way: `taken`, until the program lets go.

A card behaves the same way when an AHI program allocates it directly:
ARI's output reports `taken`, with the reason `the card is in use, or
missing`, and asks for the card again once a second until it gets it
back. One difference: the server allocates the card once when it
starts, to learn what the driver can do. If an AHI program has the card
at that moment, the output is `failed` with the same reason, and stays
so for the whole run; `taken` and the asking again apply only after the
output opened. Start ARI while no AHI program is using the card, or
restart ARI afterwards.

Games, demos, WHDLoad installs, trackers and most module replayers do
not ask: they write to Paula's registers directly. ARI cannot see them.
While ARI is playing through Paula, such a program and ARI will collide,
each disturbing the other's sound, exactly as with AHI. Use release for
them.

## Release and resume

Release frees an output's hardware at once and keeps it free until you
resume, whatever streams open meanwhile. There are three ways:

- `AriCtl RELEASE` and `AriCtl RESUME`, with an output's name or ID, or
  the default output;
- the **Release** button at the top of the mixer window (it reads Resume while released);
- the mixer's `RELEASEKEY` hotkey, which toggles Paula (or the default
  output if there is no Paula).

While released the output reports `released`, and its streams are
`silenced`, as when taken. Programs keep playing into the void and carry
on when you resume, so a music player left running comes back mid-track
rather than stopping.

To play a game that drives Paula directly: release Paula, play, resume.
Programs playing through ARI are unheard meanwhile but nothing breaks.

## Output states

An output's state is shown in `AriCtl`'s list and in the mixer, with a
reason where there is one:

| State | Meaning |
| --- | --- |
| `active` | Running and heard |
| `standby` | Idle: the hardware was freed after the hold time, or is being taken for a stream that just opened |
| `taken` | Another program has the hardware; ARI waits for it |
| `released` | Freed on request until `RESUME` |
| `failed` | Could not open; the reason says why |
| `refused` | Could not be hosted or used as asked; the reason says why |

The null and file outputs have no hardware and are always `active`.

The reasons that go with `standby`, `taken` and `released`:

| Reason | Output |
| --- | --- |
| `Paula freed while idle` | Paula, standby |
| `Paula was taken by another program while idle` | Paula, standby |
| `asking audio.device for Paula` | Paula, standby |
| `Paula is in use by another program` | Paula, taken |
| `Paula released (ARIA_Release)` | Paula, released |
| `card freed while idle` | card, standby |
| `starting the card` | card, standby |
| `the card is in use, or missing` | card, taken |
| `card released (ARIA_Release)` | card, released |

## Stream states

| State | Meaning |
| --- | --- |
| `waiting` | Opened, nothing written yet |
| `playing` | Being mixed and heard |
| `underrun` | Ran dry: the program is not writing fast enough |
| `drained` | Played to the end; the program has finished |
| `dropped` | Switched off by overload; see [Troubleshooting](Troubleshooting-and-FAQ.md#overload-and-priorities) |
| `silenced` | Playing, but its output is taken or released |
