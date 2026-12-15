# Installation

The archive extracts to a drawer called `ARI`. In it are the installer
(`Install-ARI` and `Deinstall-ARI`), the guide (`ARI.guide`, this
documentation in AmigaGuide form, for MultiView), `ARI.readme`,
`LICENSE`, the files themselves in `C`, `Libs`, `Tools`, `Devs` and
`Prefs`, and a `Developer` drawer for programmers.

## Requirements

- A 68020 or better. The installer refuses a 68000 or 68010.
- AmigaOS 3.0 or later. The installer refuses anything older.
- For `AriMixer`, the ReAction classes: OS 3.2, or OS 3.5 or 3.9. The
  rest of ARI works on 3.0 and 3.1.
- Not AHI: ARI has an `ahi.device` of its own, so AHI programs play
  through ARI with no AHI installed. To play through a sound card, ARI
  drives the card through the card's own AHI driver in `DEVS:AHI`, so
  that driver and its support libraries must be installed, as for AHI.

## Installing with the installer

Double-click `Install-ARI`. It is a script for Commodore's Installer
(`C:Installer`, or `SYS:System/Installer` on OS 3.2), which must be on
your system.

The icon starts the Installer at the Novice level, so a double-click
asks nothing. To be asked anything, choose Intermediate (the Installer's
Average level) or Expert on the Installer's first screen.

- At the **Novice** level it asks nothing and installs everything to the
  standard places. It does not touch `S:User-Startup` on a first
  install; on a reinstall it keeps the boot choice made before.
- At the **Average** level it also asks whether to start the server at
  boot, and, if AHI is installed, whether to use ARI's own `ahi.device`
  in place of AHI's (see below). Where there is no settings file yet it
  also asks about `RATESNAP` (see below).
- At the **Expert** level it also asks where `AriMixer` and `ARI.guide`
  go (`SYS:Tools` by default).

If a server is running, the installer stops it first with `AriCtl QUIT`.
With programs still playing the server refuses to quit; the old one then
runs on until it is quit, and the new one starts after that.

What is installed:

| Installed | Notes |
| --- | --- |
| `C:ARI`, `C:AriCtl`, `C:AriPlay` | The server and the Shell commands |
| `LIBS:ari.library` | |
| `SYS:Tools/AriMixer` and its icon | Or the drawer an expert chose |
| `SYS:Tools/ARI.guide` and its icon | The same drawer as `AriMixer` |
| `ENVARC:ARI/Settings` | Only if there is none yet: a commented default that plays through Paula, with the `RATESNAP` choice added |
| `ENV:ARI/Settings` | A copy, so the settings apply without a reboot |
| `ENVARC:ARI/Installed` | Where `AriMixer` went, for the deinstall |
| `ENV:ARI/Installed` | A copy of the same |
| `ENVARC:ARI/Boot` | Present while `S:User-Startup` starts the server; a later install reads it to keep the boot choice |
| `ENVARC:ARI/Units`, `ENV:ARI/Units` | Only if there is none yet: a commented default for ARI's `ahi.device`'s units |
| `DEVS:ahi.device` | ARI's own AHI device: with no AHI on the machine, or if you chose it in place of AHI's |
| `DEVS:ahi.device.stock` | AHI's own `ahi.device`, set aside when ARI's takes its place |
| `ENVARC:ARI/OwnDevice` | Present while `DEVS:ahi.device` is ARI's |
| `DEVS:AHI/ari.audio` | Only where AHI is kept |
| `DEVS:AudioModes/ARI` | Only where AHI is kept |

### AHI programs: ARI's own device, or AHI's

AHI programs play through ARI by way of ARI's own `ahi.device`. With no
AHI on the machine the installer puts it in `DEVS:` and asks nothing.
Where AHI is installed:

- At **Novice** level nothing changes about which it is: AHI is kept
  and `ari.audio` is installed for it, unless ARI's device is already
  installed, which stays.
- At **Average** and **Expert** it asks "Use ARI's own ahi.device, in
  place of AHI's?". **Yes** sets AHI's `ahi.device` aside as
  `DEVS:ahi.device.stock`, installs ARI's in its place and removes
  `ari.audio`. **No** keeps AHI's, and installs `ari.audio` (putting
  AHI's back first if ARI's had replaced it).

AHI's drivers, its prefs program and its `AUDIO:` handler are never
touched. The installer does not change your AHI prefs. Restart the Amiga
after changing the answer, so that programs load the right
`ahi.device`. [AHI Programs](AHI-Programs.md) says what each way gives.

### RATESNAP: 22,050 Hz without resampling

Paula cannot make exactly 22,050 Hz; its nearest rate is 22,030 Hz, so
by default ARI resamples 22,050 Hz sound to be exact. The `RATESNAP`
setting plays it directly instead: it saves about 40% of the CPU on a
stock A1200, at a pitch error of about 0.1%. When the installer writes a
new `Settings` file it puts `RATESNAP YES` or `RATESNAP NO` at the end of
it:

- At **Average** and **Expert** it asks "Play 22,050 Hz sound without
  resampling?". The answer offered is **Yes** on a 68020 (the 68EC020
  too) and **No** on a 68030 or better, which have the CPU to resample.
- At **Novice** it asks nothing and uses that same default for the CPU.
- Where a `Settings` file exists already, it is not asked and the file
  is not touched.

The last screen says which was written. To change it later, edit the
`RATESNAP` line in `ENVARC:ARI/Settings` (and `ENV:ARI/Settings`); see
[Settings Reference](Settings-Reference.md).

### Starting the server at boot

The installer can add `Run >NIL: C:ARI` to `S:User-Startup`. It asks at
the Average and Expert levels and does not do it on a first install at
Novice. It is optional: programs start the server when they need it.
Starting it at boot means the first program does not wait a moment for
the server, and Paula is ARI's from the start. Idle, the server holds no
hardware and uses almost no CPU. See
[Starting and stopping the server](Shell-Commands.md#ari-the-server).

The choice is remembered: while the line is in `S:User-Startup`,
`ENVARC:ARI/Boot` exists. Installing again keeps the earlier choice: a
Novice reinstall keeps it without asking, and at Average and Expert the
question offers the earlier answer. Answering No after an earlier Yes
takes the line out of `S:User-Startup` and deletes `ENVARC:ARI/Boot`.

## Upgrading

Run `Install-ARI` from the new archive over the old installation. Your
settings in `ENVARC:ARI` are kept (the default `Settings` file is only
written where there is none), and so is the boot choice, as described
above. The installer stops a running server first with `AriCtl QUIT`.
That is refused while programs are playing through ARI, so quit them
first; otherwise the old server runs on until it is quit, and the new
one starts the next time a program needs it. `ari.library` in memory
stays the old one until it is flushed (every program using it closed,
then `Avail FLUSH`) or the Amiga restarts; so does `ahi.device`.

## Installing by hand

Copy the files from the archive's drawers to the same places:

| From the `ARI` drawer | To |
| --- | --- |
| `C/ARI`, `C/AriCtl`, `C/AriPlay` | `C:` |
| `Libs/ari.library` | `LIBS:` |
| `Tools/AriMixer` and `Tools/AriMixer.info` | `SYS:Tools/` |
| `ARI.guide` and `ARI.guide.info` | `SYS:Tools/` (or anywhere) |
| `Prefs/Settings`, `Prefs/Units` | `ENVARC:ARI/` and `ENV:ARI/` |
| `Devs/ahi.device` | `DEVS:` (if you have AHI, rename its `ahi.device` first) |
| `Devs/AHI/ari.audio` | `DEVS:AHI/` (instead of `ahi.device`, if you keep AHI) |
| `Devs/AudioModes/ARI` | `DEVS:AudioModes/` (with `ari.audio`) |

Make the `ENVARC:ARI` and `ENV:ARI` drawers first. `ENV:` is copied
from `ENVARC:` at boot, so after copying `Settings` to `ENVARC:` copy it
to `ENV:ARI/` as well, or reboot.

## Uninstalling

If you kept AHI and use `ari.audio`, open AHI prefs first and change
any unit that uses an `ARI:` mode back to a real driver's mode, and
save. A unit left on a mode that no longer exists makes its AHI programs
fail to open.

Then double-click `Deinstall-ARI`. It stops a running server, and
removes `C:ARI`, `C:AriCtl`, `C:AriPlay`, `LIBS:ari.library`,
`DEVS:AHI/ari.audio`, `DEVS:AudioModes/ARI`, and `AriMixer` and
`ARI.guide` with their icons from wherever they were installed, and
`ENVARC:ARI/Installed` and `ENV:ARI/Installed`. If it added a line to
`S:User-Startup`, it takes the line out; the Installer cannot delete a
block it made, so an empty pair of lines, `;BEGIN ARI` and `;END ARI`,
is left behind. It is harmless. If ARI's own `ahi.device` was in
`DEVS:`, it removes it and puts AHI's back (`DEVS:ahi.device.stock`
renamed to `DEVS:ahi.device`); restart the Amiga so that AHI programs
load AHI's. If there was no AHI to put back, AHI programs need AHI
installed again. At the Average and Expert levels it asks
whether to keep your settings in `ENVARC:ARI` for a later install; No
removes `ENVARC:ARI` and `ENV:ARI` entirely. At Novice they are kept.

To uninstall by hand, delete the same files, and ARI's block in
`S:User-Startup` if there is one: the whole block, from `;BEGIN ARI` to
`;END ARI`. Quit the server first (`AriCtl QUIT`) and quit `AriMixer`,
or reboot afterwards: a library in use cannot be removed from memory,
and a server still running stops when you restart.

Apart from those lines, and the settings if you kept them, nothing else
on the system was changed. AHI works as before once its own
`ahi.device` is back and its units point at real drivers again.
