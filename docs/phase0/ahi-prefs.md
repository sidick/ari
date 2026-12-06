# AHI prefs, the audio mode database, and the AHIsub driver interface

Desk research, 6 Dec 2026. Closes two items in `docs/proposal.md`:
"To check: AHI prefs hides `device.audio` modes from the unit lists by a
special case; confirm it does not also hide `ari.audio`" (section
"`ari.audio`"), and the open item "The AHIsub driver autodoc was not
available".

## Answer

AHI prefs (v6, and the AROS copy) hides modes from the **Unit 0–3** lists
by **mode ID**, not by driver name or file name. A mode is listed for a
device unit only when the driver reports `AHIDB_Realtime` as TRUE **and**
bits 16–23 of the mode ID are not `0x03`. `0x03` is the hardware ID
allocated to `device.audio`. The **Music unit** (the low-level default,
`AHI_NO_UNIT`) lists every mode, with no filter at all. AHI 4.18's prefs
(4.5) has only the realtime test; the `0x03` test was added in 2004 for
AHI 6.

So `ari.audio` is listed normally in every unit list, provided that:

1. its mode IDs do not have `0x03` in bits 16–23 (that is, it does not
   use `device.audio`'s hardware ID, or any upper word ending in `03`);
2. `AHIsub_GetAttr(AHIDB_Realtime, …)` returns TRUE for its modes;
3. the driver library opens even when the server is not running. If
   `OpenLibrary()` on the driver fails, AHI reports realtime as FALSE and
   the mode disappears from the Unit 0–3 lists (it still shows under
   Music unit).

AddAudioModes and the `ahi.device` mode database do not filter anything.

## Sources used

| Source | What it is | Where |
| --- | --- | --- |
| `mheyer32/AHI` | Git repository with AHI's full history, 1996 to now (1098 commits; 540 by Martin Blom, 447 by "lcs", his old login). Branch `BRANCH_6`, HEAD `e3fe57e` (12 Oct 2026). GPL-2.0 per GitHub | https://github.com/mheyer32/AHI ; cloned to scratchpad `src/ahi-mheyer` |
| Tag `ahi_6_0` (`ea674da`) | AHI 6.0 release | same repository |
| Tag `AHISRC_19981220` (`905ba1d`) | Source snapshot of 20 Dec 1998, two weeks after the 4.18 user archive's newest file (6 Dec 1998). Its prefs program is "AHI preferences 4.5" | same repository |
| `ahiusr_4.18.lha` | AHI 4.18 user archive. `ahi.device` reports `$VER: ahi.device 4.180 (31.10.97)`; both prefs binaries report `$VER: AHI preferences 4.5 (5.1.98)` | Aminet `driver/audio/ahiusr_4.18.lha`; local copy `/Users/simond/src/narrator.wyoming/copperline/bootvol/ahiusr_4.18.lha` |
| AROS tree | AROS's copy of AHI, `workbench/devs/AHI`, master `1f38560` (6 Dec 2026) | https://github.com/aros-development-team/AROS |
| `m68k-amigaos-ahidev.lha` | AHI 6.0 developer archive (files dated 20 Nov 2005) | Aminet `driver/audio/m68k-amigaos-ahidev.lha`; local `/Users/simond/src/amiga-gcc/download/m68k-amigaos-ahidev.lha`; extracted to scratchpad `ahidev/` |

No AHI 4.18 source archive exists on Aminet (the full Aminet `INDEX` of
6 Dec 2026 lists only `ahidev_4.16`, `ahidev_4.18`, `ahiusr_4.18` and the
v6 `ahisrc.tar.gz`). The 4.18 statement below is from the 1998 snapshot,
matched to 4.18 by the prefs version string; see "Verified and inferred".

## The special case

`AHI/support.c`, function `GetModes()`, at `e3fe57e` lines 503–519
(identical at tag `ahi_6_0`, line 510):

```c
        AHI_GetAudioAttrs(id, NULL,
            AHIDB_BufferLen,  80,
            AHIDB_Name,       (ULONG) t->node.ln_Name,
            AHIDB_Realtime,   (ULONG) &realtime,
            TAG_DONE);

        if((prefs->ahiup_Unit == AHI_NO_UNIT) ||
	   (realtime && (id & 0x00ff0000) != 0x00030000 /* Argh!! */)) {
          // Insert node alphabetically
```

Added by Martin Blom on 2 Jun 2004, commit `176c0f2`, message "Added a
not-so-beautiful hack to make sure modes from device.audio modes does not
show up in the Unit mode lists." Before it, the condition was
`(prefs->ahiup_Unit == AHI_NO_UNIT) || realtime`. The ChangeLog in the
developer archive records the same change under "Released AHI preferences
5.12" (`ChangeLog`, lines 536–539).

What it matches on:

| Test | Matches on | Effect |
| --- | --- | --- |
| `prefs->ahiup_Unit == AHI_NO_UNIT` | The unit being edited is the Music unit (`AHI_NO_UNIT`, named "Music unit" by `msgUnitMusic`, `AHI/ahiprefs.cd` line 82) | Every mode is listed |
| `realtime` | `AHI_GetAudioAttrs(AHIDB_Realtime)`, which asks the driver | Non-realtime modes (for example the file-save driver) are hidden from Unit 0–3 |
| `(id & 0x00ff0000) != 0x00030000` | Bits 16–23 of the 32-bit mode ID | Hardware ID `0x03` is hidden from Unit 0–3 |

The test does not look at the driver name, the mode file name, the mode
name or any attribute other than realtime.

Why `0x03`: `device.audio`'s mode file, `Drivers/Device/DEVICE.s` lines
10, 24, 38, 52, declares IDs `0x00030001` to `0x00030004` ("Unit 0" to
"Unit 3"; the driver takes the target unit from bits 12–15,
`Drivers/Device/device-main.c` line 59). The hardware-ID registry
`Drivers/MODE_ID` line 5 reads `03  Device  Martin Blom`.

How realtime is obtained (`Device/modeinfo.c`, `e3fe57e`): the driver is
opened at line 457; if `OpenLibrary()` fails, the attribute is never
asked for and `realtime` keeps the FALSE it was initialised to
(`AHI/support.c` line 501). If it opens, lines 543–546 call
`AHIsub_GetAttr(AHIDB_Realtime, 0, FALSE, …)`, so a driver that does not
answer gets FALSE. `device.audio` answers TRUE
(`Drivers/Device/device-main.c` lines 327–328), which is why the ID test
was needed.

### Other places checked

| Component | Finding | Source |
| --- | --- | --- |
| AHI 4.18 prefs (4.5) | Condition is `(prefs->ahiup_Unit == AHI_NO_UNIT) \|\| realtime`; no ID test | `AHI/support.c` line 321 at tag `AHISRC_19981220` |
| AROS AHI prefs | Same `0x00030000` test | AROS `workbench/devs/AHI/AHI/support.c` line 897 at `1f38560` |
| `AddAudioModes` | Loads `DEVS:AudioModes` (and `MOSSYS:DEVS/AudioModes` on MorphOS) with `AHI_LoadModeFile()`; no filtering | `AddAudioModes/AddAudioModes.c` lines 165–247 |
| `ahi.device` database | `AHI_LoadModeFile()` loads every file in the directory; `AHI_AddAudioMode()` filters nothing, but first removes any existing mode with the same ID | `Device/database.c` lines 574–640 and 318–319 |
| Audio mode requester | No ID-based filter (no `0x0003` or `0x00ff0000` constant in `Device/`) | grep of `Device/` at `e3fe57e` |
| AmigaOS 4 and MorphOS AHI prefs | Not checked: their AHI builds are not in the repositories above | — |

## Consequences for `ari.audio`

Verified from the code above:

- **Mode ID.** Bits 16–23 must not be `0x03`. The autodoc
  (`ahi_sub.doc`, `--background--`, "AUDIO ID NUMBERS") says the upper
  word is the hardware ID, allocated by Martin Blom; bits 0–4 select the
  mode, 8–11 the converter, 12–15 the card.
- **Duplicate IDs replace each other silently.** `AHI_AddAudioMode()`
  removes an existing mode with the same ID (`Device/database.c`
  line 319). If `ari.audio` reused another driver's ID, whichever mode file
  loads last would win, and the user would lose a mode with no message.
- **Realtime.** `AHIsub_GetAttr(AHIDB_Realtime)` must return TRUE.
- **Opening without the server.** The driver's library init must succeed
  without the server or `ari.library`, as the autodoc also requires ("The
  driver must be able to be OpenLibrary()'ed even if the hardware is not
  present"). Failure belongs in `AHIsub_AllocAudio`.
- **v4 hosts refuse newer drivers.** AHI 4.x will not use a driver whose
  `lib_Version` is higher than its own: "Never allow drivers that are newer
  than ahi.device" (`Device/audioctrl.c` lines 487–489 at
  `AHISRC_19981220`; v6 has the same test at line 513 of tag `ahi_6_0`).
  The autodoc says "AHI version 4 will not open V6 drivers". A single
  `ari.audio` binary for both hosts therefore needs `lib_Version` 4 and
  must not depend on V6-only fields at run time.

The hardware-ID registry has forked. Two lists exist, and they disagree
from `0x42` on:

| ID | `mheyer32/AHI` `Drivers/MODE_ID` (last change 6 Mar 2021) | AROS `workbench/devs/AHI/Drivers/MODE_ID.md` (last change 20 Oct 2026) |
| --- | --- | --- |
| `03` | Device | Device |
| `04` | (blank) | (blank) |
| `1F` | (Experimental) "Tell me when you want a real ID." | (Experimental) |
| `33` | AROS/hosted | OSS/AROS |
| `39`–`3F` | i8x0/AROS, EFIKA AC97, Poseidon USB, WinUAE, Mac Mini/MOS, ICH7/AROS, XAD | only `39` ac97/AROS and `3E` HDAudio/AROS listed |
| `42` | usb.audio | Alsa/AROS |
| `43` | radeon.audio | WASAPI/AROS |
| `44` | Replay | PulseAudio/AROS |
| `45` | radeon.audio/AmigaOS4 | NVHDMI/AROS |
| `46` | WM8776 | Bluetooth/AROS |
| `47` | hda.audio (OS4 hdaudio) | — |

Inferred recommendation: choose an ID unused in both lists (`0x48` or
above, checked again at the time), keep the upper byte zero, and ask for
it to be recorded in both files (a pull request to each). Avoid `0x04`:
it is blank in both lists, but nothing says why. Do not use `0x1F` in a
release. For comparison, BoingCast (Dec 2026, a network AHI driver) uses
`0x0B0C0001` and `0x0B0C0002`, outside both registries
(`src/ahi/boingcast_audio.c` lines 43–44 in
https://github.com/akustikrausch/boingcast).

## The AHIsub driver autodoc

From `Developer/Docs/ahi_sub.doc` in `m68k-amigaos-ahidev.lha` (AHI 6.0,
731 lines; extracted to scratchpad `ahidev/m68k-amigaos-ahi/`, read as
text, nothing run). Flags are from `Developer/Include/C/libraries/ahi_sub.h`.
Line numbers are those of the doc after removing form feeds (the line
count is unchanged).

### General rules (`--background--`, lines 13–61)

- "The driver must be able to be OpenLibrary()'ed even if the hardware is
  not present."
- "The lowest supported driver version is 2. If you use any feature
  introduced in later versions of AHI, you should set the driver version
  to the same version as the features were introduced with."
- "Note that AHI version 4 will not open V6 drivers, for obvious reasons."
- The autodoc itself says it "could be much better".

### Functions

| Call | Registers | What the driver does (autodoc) | Context and register rules (autodoc wording) |
| --- | --- | --- | --- |
| `AHIsub_AllocAudio(tags, audioctrl)` | D0 ← A1, A2 | Allocate the hardware; decide how to use AHI's mixer; return flags. The tags are "from the audio database (AHIDB_#? in <devices/ahi.h>), NOT the tag list the user called ahi.device/AHI_AllocAudio() with." | "You don't have to clean up on failure, AHIsub_FreeAudio() will always be called." |
| `AHIsub_FreeAudio(audioctrl)` | A2 | Free what AllocAudio took. `AHIsub_Stop()` is always called first. | "It must be safe to call this routine even if AHIsub_AllocAudio() was never called, failed or called more than once." |
| `AHIsub_Start(flags, audioctrl)` | D0 ← D0, A2 | Start play (`AHISF_PLAY`) and/or record (`AHISF_RECORD`). Returns `AHIE_OK` or an error. | "AHIsub_Stop() will always be called, even if this call failed." "The driver must be able to handle multiple calls to this routine without preceding calls to AHIsub_Stop()." |
| `AHIsub_Update(flags, audioctrl)` | D0, A2 | Re-read `ahiac_PlayerFunc`, `ahiac_MixerFunc`, `ahiac_SamplerFunc`, `ahiac_BuffSamples` / `ahiac_PlayerFreq` (which ones depends on the mode) | "This call must be safe from interrupts." |
| `AHIsub_Stop(flags, audioctrl)` | D0, A2 | Stop play and/or record, free what Start allocated | "It must be safe to call this routine even if AHIsub_Start() was never called, failed or called more than once." |
| `AHIsub_Disable` / `AHIsub_Enable(audioctrl)` | A2 | "If you are lazy, then call exec.library/Disable(). If you are smart, only disable your own interrupt or task." | "This call should be guaranteed to preserve all registers. V6 drivers do NOT have to preserve all registers. This call nests." |
| `AHIsub_GetAttr(attr, arg, default, taglist, audioctrl)` | D0 ← D0, D1, D2, A1, A2 | Answer `AHIDB_Bits`, `MaxChannels`, `Frequencies`, `Frequency`, `Index`, `Author`, `Copyright`, `Version`, `Annotation`, `Record`, `FullDuplex`, `Realtime`, `MaxPlaySamples`, `MaxRecordSamples`, and (V2) monitor, gain, volume ranges, `Inputs`/`Input`, `Outputs`/`Output`. "If the attribute is unknown to you, return the default." `taglist` and `audioctrl` "eventually will be fed to AHIsub_AllocAudio(), or NULL." | None stated |
| `AHIsub_HardwareControl(attr, arg, audioctrl)` | D0 ← D0, D1, A2 | Set or query `AHIC_MonitorVolume`, and (V2) `AHIC_InputGain`, `AHIC_OutputVolume`, `AHIC_Input`, `AHIC_Output`, each with a `_Query` form. Return TRUE when set, FALSE if unknown. | "This call must be safe from interrupts." |
| `AHIsub_SetEffect`, `SetFreq`, `SetSound`, `SetVol`, `LoadSound`, `UnloadSound` | as `ahi.device` | Without `AHISB_MIXING` all such calls go to the driver. With it, "the calls will first be routed to the driver, and only handled by 'ahi.device' if the driver returned AHIS_UNKNOWN." | — |

### `AHIsub_AllocAudio` return flags (`ahi_sub.h` lines 80–87)

| Flag | Bit | Autodoc meaning |
| --- | --- | --- |
| `AHISF_ERROR` | 0 | Allocation failed |
| `AHISF_MIXING` | 1 | Use AHI's mixing routines |
| `AHISF_TIMING` | 2 | With MIXING: the driver can play any length "from about 80 up to 65535" samples, and AHI sets the block size. Without it the driver sets `ahiac_BuffSamples` and calls the player hook itself at `ahiac_PlayerFreq`; "The buffer must take less than about 20 ms to play, preferable less than 10!" |
| `AHISF_KNOWSTEREO` | 3 | Driver accepts stereo mixer output |
| `AHISF_KNOWHIFI` | 4 | Driver accepts 32-bit ("hifi") mixer output |
| `AHISF_CANRECORD` | 5 | Driver can record, "regardless if you use the mixing routines in AHI or not" |
| `AHISF_CANPOSTPROCESS` | 6 | Mixer output is a wet and a dry buffer for card DSP effects (V4) |
| `AHISF_KNOWMULTICHANNEL` | 7 | Header only; the autodoc does not mention it (7.1 output, V6) |

Neither MIXING nor TIMING means the card mixes in hardware: "If your
hardware can handle everything without using the CPU to mix the channels,
you tell 'ahi.device' this by not setting either the AHISB_MIXING or the
AHISB_TIMING bit." In that case `ahiac_MixerFunc` and the buffer fields
are "undefined" (`AHIsub_Start`, lines 597–604). This confirms the
proposal's rule that only modes returning `AHISF_MIXING` can be hosted.

For comparison, `device.audio` returns
`AHISF_KNOWHIFI | AHISF_KNOWSTEREO | AHISF_MIXING | AHISF_TIMING`
(`Drivers/Device/device-main.c` lines 79–82).

### The hooks and how they are called (`AHIsub_Start`, lines 476–636)

For `AHISF_MIXING|AHISF_TIMING` the driver must "Create/start an
interrupt or task that will do 1-6 over and over again", with this
advice: "Note that it is not a good idea to do the actual mixing and
conversion in a real hardware interrupt. Signal a task or create a
Software Interrupt to do the number crunching." Each pass:

| Step | Hook | Registers | Register preservation (autodoc) |
| --- | --- | --- | --- |
| 1 | `ahiac_PlayerFunc` (user hook) | A0 hook, A2 audioctrl, A1 NULL | Not stated |
| 2 (optional) | `ahiac_PreTimer` (V4, function pointer) | A2 audioctrl | "All registers except d0 are preserved." Returns TRUE (Z cleared) to skip steps 3 and 4 "to avoid overloading the CPU" |
| 2 (optional) | `ahiac_PreTimerFunc` (V6 hook) | A0 hook, A2 audioctrl, A1 NULL | "The Hook is not guaranteed to preserve all registers and you must check the return value and not rely on the Z flag." |
| 3 | `ahiac_MixerFunc` | A0 hook, A2 audioctrl, A1 mixing buffer | "Note that ahiac_MixerFunc preserves ALL registers." It calls `ahiac_SoundFunc` itself |
| 4 | — | — | Convert and feed the hardware; clear CPU caches if DMA reads a cacheable buffer |
| 5 (optional) | `ahiac_PostTimer` (V4) | A2 audioctrl | "All registers are preserved." |
| 5 (optional) | `ahiac_PostTimerFunc` (V6 hook) | A0 hook, A2 audioctrl, A1 NULL | "The Hook is not guaranteed to preserve all registers." |
| 6 | — | — | "Wait until the whole buffer has been played, then repeat." "Use double buffering if possible!" |

Buffer format: signed 16-bit words, or 32-bit if `AHIACB_HIFI` is set in
`ahiac_Flags`; stereo interleaved left then right when `AHIDBB_STEREO` is
set. From V2, `ahiac_BuffType` gives the format (`AHIST_M16S`,
`AHIST_S16S`, `AHIST_M32S`, `AHIST_S32S`). `ahiac_BuffSamples` "will
never be greater than 65535"; `ahiac_BuffSize` is the largest buffer
needed until Stop; the mixing buffer "must be long aligned".

Timing for `AHISF_MIXING` without `TIMING`: the player hook "should be
called ahiac_PlayerFreq times per second, clocked by timers on your sound
card or by using 'timer.device' or 'realtime.library'. No other Amiga
resources may be used for timing (like direct CIA timers)."

Recording: the driver fills a long-aligned buffer, size divisible by 4,
always `AHIST_S16S`, at the mixing rate, and calls `ahiac_SamplerFunc`
(A0 hook, A2 audioctrl, A1 `struct AHIRecordMessage *` with `ahirm_Type`,
`ahirm_Buffer`, `ahirm_Samples`). "You must not destroy the buffer until
next time the Hook is called." The suggested rate is at least 4 calls per
second at the lowest sample rate. No register rule is stated for this
hook.

### What this means for the adapter and for `ari.audio` (inferred)

- The autodoc does not say in which context the driver calls the hooks.
  It allows an interrupt, a software interrupt or a task, and advises
  against mixing in a hardware interrupt. The adapter's mixer hook must
  therefore be interrupt-safe, as the proposal assumes.
- The autodoc promises the driver that `ahiac_MixerFunc` and the V4
  pre/post-timer functions preserve all registers. An adapter that
  replaces them must preserve all registers too, or v4-era drivers may
  break. This matches the proposal.
- `AHIsub_Update` and `AHIsub_HardwareControl` "must be safe from
  interrupts", so `ari.audio`'s versions of these must not take a
  semaphore or call DOS.
- `ari.audio` should return `AHISF_MIXING|AHISF_TIMING` (with
  `KNOWSTEREO`, and `KNOWHIFI` if wanted), as `device.audio` does, so AHI
  mixes and `ari.audio` chooses the block size it pulls.

## Verified and inferred

Verified (read in the source or archive named):

- The `0x00030000` test, its wording, date and author, and that it is in
  AHI 6.0, current `mheyer32/AHI` and current AROS.
- The 1998 prefs source has only the realtime test, and the 4.18 user
  archive's prefs binary has the same version number (4.5) as that source.
- Realtime comes from the driver and is FALSE if the driver will not open.
- Duplicate mode IDs replace each other; v4 and v6 refuse drivers newer
  than themselves.
- The autodoc text quoted above.

Inferred or not checked:

- That the 4.18 prefs binary was built from exactly the 1998 snapshot. The
  version strings match, and AHI 4 predates `device.audio`, so no
  `device.audio` test is expected; the binary was not disassembled.
- AmigaOS 4 and MorphOS AHI prefs: not available, not checked.
- No test on a running system yet. The Phase 0 item "AHI prefs lists
  `ari.audio` modes" can be closed on a test machine with a stub
  `ari.audio` and a mode file that uses the chosen ID.
