# MHI SDK: contents and licence

Desk research, 6 Dec 2026, added after the verdict. It closed the open
item "MHI SDK contents and licence: not yet read", since removed from
`docs/proposal.md`. Source:
Aminet `driver/audio/mhi_dev.lha`, version 1.2, dated 2022-09-06 (readme:
"Recompiled MASPlayerDriver with amiga-gcc"), read as text; nothing run.

## Licence

`Docs/MHI_Developer.guide`, node "legal": "This licence was adapted from
the BSD licence." Copyright Paul Qureshi, Thomas Wenzel and Dirk Conrad.
It is BSD-3-Clause in substance: keep the notice in source, reproduce it in
binary documentation, no endorsement by the authors' names, plus the usual
disclaimer. Its plain-English gloss adds "just don't change the original
source", which the licence conditions themselves do not say.

No other file in the archive carries a licence; the headers have no notice
at all.

What follows (inferred, not legal advice):

- An MHI driver library of ARI's own, and an adapter that calls hardware
  MHI drivers, can both be MPL-2.0. Using the API's constants and layouts
  needs nothing more.
- BSD-3-Clause code is compatible with MPL-2.0. Anything ARI ships that
  is built from MHI's headers or the MAS driver source must reproduce the
  authors' notice and disclaimer in the release documentation. If the headers are copied
  into the repository, keep them unmodified with the licence text beside
  them; simpler still, write ARI's own declarations from the `.fd` file and
  the autodoc, as for AHI.
- The MAS Player Pro driver source ("You are free to use the MAS Player Pro
  decoder as a base") may be used as a reference under the same terms.

## Contents

| Path | What |
| --- | --- |
| `Include/` | `libraries/mhi.h`, `clib`, `proto`, `pragma(s)`, `fd/mhi_lib.fd` |
| `Autodoc/mhi.doc`, `.guide` | The ten functions |
| `Docs/MHI_Developer.guide` | How to use MHI; licence |
| `MASPlayerDriver/` | Source of the MAS Player (Pro and standard) driver, the reference implementation |
| `MHIplay/` | Example player (SAS/C) |
| `Blitz/` | Blitz Basic includes |

## The interface

Each MHI driver is an ordinary shared library in `LIBS:MHI/`, chosen by the
user in the player. There is no central library, which matches the
proposal. Function table (`mhi_lib.fd`, bias 30):

| Function | Registers |
| --- | --- |
| `MHIAllocDecoder(task, signalmask)` → handle | A0, D0 |
| `MHIFreeDecoder(handle)` | A3 |
| `MHIQueueBuffer(handle, buffer, size)` → success | A3, A0, D0 |
| `MHIGetEmpty(handle)` → buffer or NULL | A3 |
| `MHIGetStatus(handle)` → `MHIF_PLAYING`, `STOPPED`, `OUT_OF_DATA`, `PAUSED` | A3 |
| `MHIPlay`, `MHIStop`, `MHIPause(handle)` | A3 |
| `MHIQuery(query)` → value or string pointer | D1 |
| `MHISetParam(handle, param, value)` | A3, D0, D1 |

How it works:

- **Compressed data in, sound out.** The client queues buffers of encoded
  data and is signalled when buffers are empty; it refills them and
  queues them again. The driver decodes and plays the result itself. There
  is no call that returns decoded PCM to the caller.
- **Allocation is the hardware claim.** `MHIAllocDecoder` takes the decoder
  and its hardware; some drivers allow several handles (several streams).
- **Queries are per library, not per handle** (`MHIQuery` takes no
  handle): name, version, author, hardware/68k/PPC, MPEG versions and
  layers, VBR, joint stereo, and which controls exist.
- **Controls:** volume (0–100, 100 = 0 dB), panning, cross-mixing, bass,
  mid, treble, prefactor, and from 1.2 a 5- and 10-band equaliser, all on a
  0–100 scale with 50 as unity for the tone controls.
- **Beyond MPEG (1.2):** `MHIQ_CAPABILITIES` returns a string of MIME types
  with codec sub-lists, for example `audio/mpeg{audio/mp2,audio/mp3}` or
  `audio/ogg{audio/vorbis,audio/opus}`.
- **No calling-context rules** are documented. The driver signals the
  client's task; the MAS driver feeds its hardware from an interrupt
  (`mas_interrupt.s`) and signals from there.

## Consequences for 1.2 (inferred)

- **ARI's own MHI driver** (`LIBS:MHI/mhiari.library`, name to be chosen)
  fits the interface directly: it accepts the queued buffers, decodes with
  a plugin, and plays the result as an ordinary ARI stream with its own
  gain, mute and meter. Its `MHIQ_CAPABILITIES` string lists what the
  installed plugins decode, so it extends naturally beyond MPEG. With no
  plugin installed (plugins ship separately) the string is empty and
  `MHIQ_LAYER3` and the rest answer unsupported, so a player does not send
  it streams it cannot decode. The list is read when the library opens.
- **The driver must work without the server.** Players call `MHIQuery`
  without allocating, often to list every driver in `LIBS:MHI/`. The
  library must open and answer queries when the server is not running, and
  fail only in `MHIAllocDecoder`.
- **Hardware MHI drivers can only be outputs for compressed data.** Since
  MHI returns no PCM, the server cannot mix a hardware decoder's output.
  Hosting one means passing a native client's compressed stream straight
  to it, unmixed, as the proposal's "compressed-only outputs" says. Its
  volume, if any, comes from `MHISetParam`.
- **Controls in both directions.** For ARI's own driver, a player's
  `MHIP_VOLUME` (0–100, 100 = 0 dB) sets the stream's gain and
  `MHIP_PANNING` its pan. The SDK does not define the taper: the MAS driver
  maps 0–100 linearly onto its chip's attenuation register, and pans by
  lowering one side's volume. ARI's taper is chosen in 1.2; the user's mixer gain applies on top. When ARI drives a
  hardware decoder, it maps the stream's gain the other way and clamps it
  at 100, so gain above unity cannot reach that decoder. The tone controls
  answer unsupported until ARI has an equaliser.
- **Scope beyond MPEG** follows from the plugins, not from MHI itself.
