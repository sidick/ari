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
- AHI 4 or 6, only if you want AHI programs to play through ARI or want
  ARI to play through a sound card. ARI drives a card through the card's
  own AHI driver in `DEVS:AHI`, so that driver and its support libraries
  must be installed, as for AHI.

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
  boot, and, if AHI is installed, whether to install `ari.audio`.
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
| `ENVARC:ARI/Settings` | Only if there is none yet: a commented default that plays through Paula |
| `ENV:ARI/Settings` | A copy, so the settings apply without a reboot |
| `ENVARC:ARI/Installed` | Where `AriMixer` went, for the deinstall |
| `ENV:ARI/Installed` | A copy of the same |
| `ENVARC:ARI/Boot` | Present while `S:User-Startup` starts the server; a later install reads it to keep the boot choice |
| `DEVS:AHI/ari.audio` | Only if AHI is installed |
| `DEVS:AudioModes/ARI` | Only if AHI is installed |

The installer **does not change your AHI prefs**. AHI keeps working as it
did. To send AHI programs through ARI you choose an "ARI:" mode in AHI
prefs yourself, and you can switch back the same way; see
[AHI Programs](AHI-Programs.md).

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
then `Avail FLUSH`) or the Amiga restarts.

## Installing by hand

Copy the files from the archive's drawers to the same places:

| From the `ARI` drawer | To |
| --- | --- |
| `C/ARI`, `C/AriCtl`, `C/AriPlay` | `C:` |
| `Libs/ari.library` | `LIBS:` |
| `Tools/AriMixer` and `Tools/AriMixer.info` | `SYS:Tools/` |
| `ARI.guide` and `ARI.guide.info` | `SYS:Tools/` (or anywhere) |
| `Prefs/Settings` | `ENVARC:ARI/` and `ENV:ARI/` |
| `Devs/AHI/ari.audio` | `DEVS:AHI/` (if you have AHI) |
| `Devs/AudioModes/ARI` | `DEVS:AudioModes/` (if you have AHI) |

Make the `ENVARC:ARI` and `ENV:ARI` drawers first. `ENV:` is copied
from `ENVARC:` at boot, so after copying `Settings` to `ENVARC:` copy it
to `ENV:ARI/` as well, or reboot.

## Uninstalling

Before removing anything, open AHI prefs and change any unit that uses
an `ARI:` mode back to a real driver's mode, and save. A unit left on a
mode that no longer exists makes its AHI programs fail to open.

Then double-click `Deinstall-ARI`. It stops a running server, and
removes `C:ARI`, `C:AriCtl`, `C:AriPlay`, `LIBS:ari.library`,
`DEVS:AHI/ari.audio`, `DEVS:AudioModes/ARI`, and `AriMixer` and
`ARI.guide` with their icons from wherever they were installed, and
`ENVARC:ARI/Installed` and `ENV:ARI/Installed`. If it added a line to
`S:User-Startup`, it takes the line out; the Installer cannot delete a
block it made, so an empty pair of lines, `;BEGIN ARI` and `;END ARI`,
is left behind. It is harmless. At the Average and Expert levels it asks
whether to keep your settings in `ENVARC:ARI` for a later install; No
removes `ENVARC:ARI` and `ENV:ARI` entirely. At Novice they are kept.

To uninstall by hand, delete the same files, and ARI's block in
`S:User-Startup` if there is one: the whole block, from `;BEGIN ARI` to
`;END ARI`. Quit the server first (`AriCtl QUIT`) and quit `AriMixer`,
or reboot afterwards: a library in use cannot be removed from memory,
and a server still running stops when you restart.

Apart from those lines, and the settings if you kept them, nothing else
on the system was changed. AHI works as before once its units point at
real drivers again.
