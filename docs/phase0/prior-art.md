# Prior art

Desk research, 6 Dec 2026, for the Phase 0 item "Prior-art sweep (Aminet,
AROS tree, MorphOS SDK)" and the open item "Name-only search of the Aminet
index for 'ARI'" in `docs/proposal.md`.

Question: does anything already do what ARI proposes (one server mixing
several clients, native and AHI, with per-client gain, mute and meter,
over Paula or hosted AHI drivers), and is the name free?

## Method

| Source | How it was searched |
| --- | --- |
| Aminet | The full index, `https://aminet.net/INDEX.gz`, header "Aminet index, created on 6-Dec-2026", 85,976 lines. Searched by archive name (every name starting with "ari") and by keyword over all directories, with a closer read of `mus/misc`, `mus/play`, `mus/edit`, `driver/audio`, `util/libs`, `dev/misc`. Readmes and package pages (for dates and versions) fetched from `https://aminet.net/<dir>/<name>.readme` and `https://aminet.net/package/<dir>/<name>` |
| AROS | GitHub `aros-development-team/AROS`, master `1f38560` (6 Dec 2026): `workbench/devs`, `workbench/devs/AHI`, `workbench/devs/AHI/Drivers`, `workbench/devs/audio` |
| AHI upstream | `https://github.com/mheyer32/AHI`, HEAD `e3fe57e` (12 Oct 2026), full history from 1996 |
| MorphOS | MorphOS SDK include mirror `https://morphos-team.net/sdk/includes/devices/ahi.html`; Aminet MorphOS archives; web search |
| AmigaOS 4 | `https://wiki.amigaos.net/wiki/Workbench/Prefs/AHI`; Aminet OS4 archives; web search |
| GitHub | `gh search repos` for "AHI driver", "AHI", "amiga audio mixer server" |
| Web | Searches for `"ari.library"`, `"ari.audio"`, `"ari.device"` with "Amiga" |

Not searched: OS4Depot (its search did not return results to a script;
the home page came back instead), MorphOS Storage, Amiga Future and EAB
forum threads.

## Aminet name search: archives whose name is or starts with "ari"

Case-insensitive match on the archive name at the start of each index
line (`grep -i "^ari" INDEX`). Every hit:

| Archive | Directory | Description from the index |
| --- | --- | --- |
| `ArisDoors4MAXs.lha` | comm/bbs | MAX's BBS doors, utils + API's (+source) |
| `arirang1.6beta.lha` | comm/tcp | Arirang v1.6beta - WEB server security scanner |
| `Arise.Nutzlos.lha` | demo/euro | Nutzlos by Arise |
| `Arise.Real.lha` | demo/euro | RealTime Margherita by Arise |
| `ari_rabb.lha` | demo/file | Arise present an AGA intro called Rabbit |
| `Arise.Tracktro.dms` | demo/mega | 40kb tracktro by Arise & Drinks |
| `Ariadne.txt` | docs/rview | REVIEW: Ariadne II Ethernet card |
| `Arianna.lha` | mods/pro | Trance Love Song by PirlAGA |
| `ArisanCrossroa.lha` | mods/sidew | MOD by SideWinder |
| `ARingWEB.lha` | pix/anim | Animations for WEB page of AMIGA RING |
| `Aris_GFX-1.lha` … `Aris_GFX-10.lha`, `Aris_GFX_7.lha` (10 archives) | pix/art | Graphics sets made with DPaint |
| `ariane.jpg` | pix/astro | An Ariane rocket being launched |
| `AristIcons.lha` | pix/icon | 64-colour isometric drawer and disk icons |
| `Aristotelis.lha` | pix/irc | Pictures of Aristotelis "Grypas" |
| `Arizona.jpg` | pix/map | US state: Arizona |
| `AristWB.jpg`, `AristotelisWB.jpg` | pix/wb | Workbench screenshots |

29 archives, none of them audio software, a library or a driver. No
archive is named `ari` alone (`ari_rabb.lha` is a demo by the group
Arise). The index descriptions contain no `ari.library`, `ari.device` or
`ari.audio` (`grep -i -E "ari\.(library|device|audio)"`, no hits). A word
match for "ari" in descriptions found only two picture archives credited
to a photographer named Ari.

The web search for `"ari.library" OR "ari.audio" OR "ari.device" Amiga`
returned only AHI and `audio.device` pages.

## Projects found

### AHI itself and `device.audio`

| | |
| --- | --- |
| What | The standard retargetable audio system. The device interface already mixes several clients per unit; the low-level library interface gives one program one mixer and exclusive use of the hardware. AHI 6 added `device.audio`, a driver that plays through another AHI unit so low-level programs can share. Its readme: "A new driver, device.audio, can be used to make all low-level AHI applications, which normally open AHI in exclusive mode, behave as if they used the high-level API … (Note that this driver currently does not work with applications that require less than 20 ms latency.)" |
| Licence | `ahi.device` LGPL-2.0 (`Device/COPYING`, `Device/device.c` header); prefs, AddAudioModes GPL-2.0 (`AHI/COPYING`, `AddAudioModes/COPYING`); drivers may use any licence (`COPYING.DRIVERS`). `device.audio` reports its copyright as "Public Domain" (`Drivers/Device/device-main.c` lines 318–319) |
| Last update | AHI 6.0 on Aminet: 26 Jun 2006 (`driver/audio/m68k-amigaos-ahiusr`, `ahidev`, `ahisrc`). Source still maintained: `mheyer32/AHI` last commit 12 Oct 2026; AROS copy last changed 5 Dec 2026. In-tree versions: `ahi.device` 6.7, prefs 6.5 |
| ARI learns | `device.audio` is the closest prior art for `ari.audio`: an AHI driver that accepts several allocations and feeds another audio path from a slave process (`device-playslave.c`). Its 20 ms limit is the latency class to beat. AHI prefs hides its modes by mode ID (see `ahi-prefs.md`) |
| Must avoid | Mode ID hardware byte `0x03`. Hosting `device.audio` or `ari.audio` in the adapter (a loop), as the proposal already says |

### NallePUH (Paula-to-AHI redirector)

| | |
| --- | --- |
| What | Uses the MMU to trap custom-chip register accesses and turns Paula writes into AHI calls, patching programs on the fly. Readme: "It's a hack … A proof of concept. Nothing more." Works with audio.device, Protracker, OctaMED SoundStudio and a few others; not DeliTracker, NewTracker, PlaySID |
| Licence | Source included; licence not stated in the readme |
| Last update | 0.3, 4 May 2001 (`driver/audio/NallePUH`). OS4 port 0.3, 13 Feb 2005 (`driver/audio/nallepuh_os4`). "Final update!" |
| ARI learns | The only attempt found to bring software that drives Paula directly into a shared system. It needs an MMU and is slow until patched. ARI's proposal does not try this; the readme supports that choice. A later "Paula capture" input for ARI could start from this approach |
| Must avoid | Nothing to clash with. If both run, NallePUH's AHI output is an ordinary AHI client and would reach ARI through `ari.audio` |

### `newbaer` (Paula-to-AHI redirector for Amithlon)

| | |
| --- | --- |
| What | "GNU/GPL updated Paula-to-AHI redirector for AMIthlon" by Bernd Meyer |
| Licence | GPL (per the short description) |
| Last update | 17 Jan 2003 (`driver/audio/newbaer`) |
| ARI learns | Same class as NallePUH, for an x86 Amiga. Not relevant to 68k 1.0 |

### Enhanced `audio.device` (eaudio.device) and AROS `audio.device`

| | |
| --- | --- |
| What | A replacement `audio.device` that implements all `audio.device` commands (CMD_WRITE, ADCMD_ALLOCATE, ADCMD_LOCK, ADCMD_PERVOL …) on top of AHI, written for MorphOS by Emanuele Cesaroni, compiled for 68k as `eaudio.device` and started by a small tool (`ina`) |
| Licence | Author's statement in the AROS copy: "There is no license or restriction about the use of the source code" (`workbench/devs/audio/audio.device_readme`). AROS distributes its port under the AROS Public License, per the same file |
| Last update | Aminet: `eaudio_device_src` 26 Nov 2010, `eaudio_device_68k` 3 Dec 2010. AROS port: active, last change 5 Dec 2026 ("audio.device: Apply ADCMD_PERVOL to the sound that is playing") |
| ARI learns | A worked, maintained model of `audio.device` semantics (allocation keys, precedence, lock) on a non-Paula back end. Useful as a reference for the Phase 0 `audio.device` precedence and lock questions, and for a possible later "`audio.device` clients as ARI streams" feature |
| Must avoid | ARI's Paula driver allocates channels through `audio.device`. If a user has replaced `audio.device` with this AHI-backed one, and AHI in turn routes through `ari.audio`, ARI would allocate its own output path. Detecting a non-ROM `audio.device` is worth a line in the qualification notes |

### BoingCast (network AHI driver)

| | |
| --- | --- |
| What | Commodity plus AHI driver that sends AHI audio to AirPlay 2 and Google Cast receivers. Users pick the mode "BoingCast: 44.1 kHz 16 bit stereo" in AHI prefs. Has a "mirror mode" that also plays on a local AHI card or AmiGUS. About two seconds of latency (receiver buffering). Requires 68020+, AHI 4 |
| Licence | Apache-2.0 (readme; GitHub `akustikrausch/boingcast`) |
| Last update | 1.0.0, 2 Dec 2026 (`mus/misc/BoingCast`); GitHub pushed 4 Dec 2026 |
| ARI learns | A current example of a virtual AHI driver installed with its own mode file in `DEVS:AudioModes`, built for AHI 4 and later. It uses mode IDs `0x0B0C0001` and `0x0B0C0002`, outside the AHI ID registries (`src/ahi/boingcast_audio.c` lines 43–44). It overlaps with ARI's 1.5 network output |
| Must avoid | No name clash. Mode ID: ARI must not pick `0x0B0C`. A user may select BoingCast for a unit and `ari.audio` for another; each works alone. If the adapter is ever asked to host BoingCast's driver, it is a network driver with its own timing and should go through qualification like any other |

### VirtualPaula (MorphOS)

| | |
| --- | --- |
| What | "Simple mixer library for MorphOS meant to be used in mod player routines", by Ilkka Lehtoranta; used by `soundmonplay.library` |
| Licence | Not stated in the readme |
| Last update | 1.0, 22 May 2005 (`mus/play/VirtualPaula`) |
| ARI learns | A mixing library for one player, not a server. No clash |

### Reggae (MorphOS)

| | |
| --- | --- |
| What | "An object oriented, streamed multimedia processing framework … designed as an advanced replacement for AmigaOS datatypes system", by Grzegorz Kraszewski |
| Licence | Not stated in the developer readme; it is part of MorphOS |
| Last update | Developer archive release "C", 8 Mar 2007 (`dev/misc/reggae-devel`); later versions ship with MorphOS (not checked) |
| ARI learns | Reggae decodes and processes streams; nothing found says it replaces AHI as the output layer or mixes between applications. Inferred: its decoder classes cover on MorphOS what ARI 1.2's decoders would cover. Not verified in depth |

### AROS hosted AHI drivers

| | |
| --- | --- |
| What | AROS's AHI tree includes drivers that play through the host's sound system: `Alsa`, `OSS`, `PulseAudio`, `WASAPI`, plus `Bluetooth` (A2DP, added Oct 2026), `HDAudio`, `RPiHDMI`, `RPiI2S`, `RPiPWM` (`workbench/devs/AHI/Drivers`) |
| Licence | AHI parts (L)GPL as upstream; AROS's own code under the AROS Public License (based on MPL 1.1, `LICENSE`) |
| Last update | Active; AHI tree changed 5 Dec 2026 |
| ARI learns | No audio server or inter-application mixer was found in `workbench/devs`; AROS has more AHI drivers instead. The PulseAudio driver shows that on hosted AROS the host's server already does the multi-client mixing. For an ARI port to AROS, those drivers would be hosted outputs. AROS's mode ID list differs from upstream's (see `ahi-prefs.md`) |

### AmigaOS 4 and MorphOS AHI

| | |
| --- | --- |
| What | Both ship AHI 6 as a system component. The MorphOS SDK header is `$VER: ahi.h 5.5 (5.1.2005)`, "(C) Copyright 1994-2005 Martin Blom All Rights Reserved." The AmigaOS 4 wiki AHI prefs page says only "AHI allows multiple applications to share the audio hardware" (page last edited 3 Nov 2014) |
| Licence | AHI's (L)GPL; the vendors' changes were not found as source |
| Last update | Not determined |
| ARI learns | No successor to AHI was found on either platform. What they changed in AHI (and in AHI prefs) was not checked; the proposal's "with patches" statement remains unverified here |

### Smaller related items

| Item | What | Date | Relevance |
| --- | --- | --- | --- |
| `BetterAudioID.lzh` (driver/audio) | Patch, by Martin Blom, making `AHI_BestAudioID()` return a chosen mode | not fetched | Shows `BestAudioID` choices annoy users; ARI's later "best match" call should be overridable |
| `AHI-Paula.lha` 4.33 (driver/audio) | Updated `paula.audio` with improved 14-bit calibration, by Henryk Richter et al., (L)GPL | 3 Nov 2018 | This, not the 2006 build, is the current `paula.audio` to use as ARI's oracle and calibration reference |
| `Emu68PWM.lha` 4.10, `audiopi.lha`, `ca0106.lha` (driver/audio) | Current AHI drivers for PiStorm/Emu68 audio, Raspberry Pi jack, SB Audigy SE | Emu68PWM 13 Nov 2026 | Candidates for the adapter's qualified list on real hardware |
| `Emu68HDMI-AHI-Mixer` (GitHub `flype44`) | MUI master-volume and scope tool for one AHI driver | pushed 13 Oct 2026 | A per-driver mixer, not inter-application. No clash |
| `GhostMix`, `PrlMixer`, `toccatamixer`, OS4 `Mixer` | Sound-card hardware mixer controls | various | Hardware input/output gain only. No clash |
| SDL_mixer ports (dev/lib) | In-process mixing library for one program | various | No clash; SDL programs reach ARI through AHI |
| `cddapatch` (util/cdity, OS4) | Redirects old CD-DA code to AHI | 2 Aug 2012 | No clash |
| `Deli14BitGenie` (mus/play) | DeliTracker output mixer with AHI support | 2 Mar 2000 | In-player mixer. No clash |

## Conclusion

- **No existing equivalent found.** Nothing on Aminet, in the AROS tree,
  in the AHI source or on GitHub is a multi-client audio server with
  per-application gain, mute and metering for classic AmigaOS. The
  nearest pieces are AHI's own device-level mixing, `device.audio` (2004,
  low-level sharing with a 20 ms floor and no per-client controls),
  NallePUH (2001, Paula capture by MMU, a proof of concept) and the
  AHI-backed `audio.device` replacements. BoingCast (Dec 2026) shows that
  a virtual AHI driver with its own mode file is an accepted way to
  install on AHI 4 and later.
- **The name ARI looks clear.** No Aminet archive whose name is or starts
  with "ari" is audio software, a library or a driver, and no
  `ari.library`, `ari.device` or `ari.audio` was found on Aminet or the
  web. OS4Depot and MorphOS Storage were not searched.
- **Two things to settle before release:** an AHI hardware ID for
  `ari.audio` that is free in both the upstream and AROS registries
  (`ahi-prefs.md`), and a note on how ARI behaves when `audio.device` has
  been replaced by an AHI-backed one.
