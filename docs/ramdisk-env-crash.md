# RAM disk crash when an `ENV:` drawer is deleted (OS 3.2.2, 3.2.3; fixed in 3.3)

Found on 20 December 2026 while moving ARI's test machines to the A1200
Kickstart 47.111. It is a fault in the ROM's RAM disk, not in ARI: it
reproduces on a machine with nothing of ARI installed. ARI's uninstaller and
`scripts/envtest` used to trigger it; both now avoid it (below).

## What happens

Software Failure `8100 0005` (`AN_MemCorrupt`, a dead-end alert), raised by
exec's `Deallocate` in the RAM disk's task while it handles a delete.

## How to reproduce

No ARI needed. `ENVARC:Test` must exist **at boot**, so two boots:

Boot 1:

```
MakeDir ENVARC:Test
Echo >ENVARC:Test/one "1"
Echo >ENVARC:Test/two "2"
```

Restart, then:

```
Type ENV:Test/one
Type ENV:Test/two
Delete ENV:Test ALL
```

The guru comes while `Delete` removes the drawer `ENV:Test`, after it has
printed the two files as deleted.

The smallest trigger is: a drawer in `ENV:` that the RAM disk took from
`ENVARC:` at boot, **one** file deleted in it by `Delete`/`DeleteFile()`
(a file made in `ENV:` this session counts as well as one that came from
`ENVARC:`), then the drawer itself deleted. With one deleted file the first
free is silent and the alert comes at the second; with two or more it comes
inside the loop described below.

What does not trigger it:

- a drawer made in `ENV:` this session (`MakeDir ENV:Test`), even if
  `ENVARC:Test` is made afterwards;
- deleting the drawer before anything in it has been read or deleted
  (`Delete ENV:Test ENVARC:Test ALL` straight after boot);
- overwriting a file in place (`Echo >ENV:Test/one`);
- renaming every file out of the drawer (to `RAM:`), deleting them there,
  then deleting the drawer, as long as no file was ever deleted inside it.

Deleting `ENVARC:Test` first is not a way round it: the RAM disk holds a
lock on it for `ENV:Test`, and the delete is refused with "object is in use".

## Versions

| Kickstart | OS | exec | ram-handler | Result |
|---|---|---|---|---|
| 47.96 | 3.2 | 47.7 | 47.7 | passes |
| 47.102 (A1200) | 3.2.1 | 47.8 | 47.8 | passes |
| 47.111 (A1200) | 3.2.2 | 47.10 | 47.45 | **guru** |
| 47.115 (A1200) | 3.2.3 | 47.13 | 47.57 | **guru** |
| 48.43 | 3.3 | 48.16 | | passes (Simon, 20 December 2026: the two-file reproduction above, then `Avail FLUSH`) |

The 47.x rows under Copperline, Workbench 3.2.2 on the disk in each case,
68030, the RAM disk being the ROM's own; the 3.3 row is Simon's own run. Not yet seen on real hardware; nothing about it
depends on the emulator (it is a logic fault in ROM code), but a run on a
real machine would settle it.

## Cause, as far as the ROM shows

Read from the A1200 47.111 ROM with a debugger; addresses are that ROM's.

A directory node of the RAM disk has two lists: its entries at +$30, and at
+$3C the nodes of files that were deleted from a drawer that has an
`ENVARC:` counterpart (+$48 holds the lock on it); presumably kept so the
deleted names are not fetched from `ENVARC:` again.

When the drawer is deleted, the routine at `$FCC736` is meant to free that
second list:

```
$FCC736  MOVEM.L A5/A3/A2,-(A7)
$FCC73A  MOVEA.L A0,A5          ; the drawer's node
$FCC73C  MOVEA.L ($3C,A5),A3    ; first node of the list
$FCC740  BRA.B   $FCC748
$FCC742  MOVEA.L A5,A0          ; <-- the drawer's node, not A3
$FCC744  BSR.B   $FCC718        ; frees the node at A0 and its name
$FCC746  MOVEA.L A2,A3
$FCC748  MOVEA.L (A3),A2
$FCC74A  MOVE.L  A2,D0
$FCC74C  BNE.B   $FCC742
```

It walks the list but frees the drawer's own node (A5) once for every
member, where A3, the member, would be expected. The members are never
freed; the drawer's node and its name are freed once per deleted file, and
then used again by the caller (`$FCC91E` on: linked into the parent's list
of deleted names, or freed once more). The second `FreePooled` of the same
block is what `Deallocate` reports.

Seen at the alert, for `ENV:ARI` with `Settings` and `Streams` deleted: the
name block at `$080903E8` (8 bytes, "ARI") and the node at `$08090728` ($80
bytes) each freed, then the name freed again about 350 instructions later.

## To test on another OS version

Run the two-boot reproduction above. If it survives, also run
`Avail FLUSH` and list `ENV:` afterwards: with a single deleted file the
fault may corrupt memory without an alert at once.

ARI's check is on exec's version: `dist/Install-ARI` takes the careful path
from exec 47.10 to below 48.0, and `scripts/installtest` accepts the left
drawers under the same test. A 3.2.x release after 3.2.3 falls inside that
range and gets the careful path whether or not it is fixed.

## What ARI does about it

- `Deinstall-ARI` (in `dist/Install-ARI`), when the settings are not kept,
  on exec 47.10 to below 48: deletes the files in `ENVARC:ARI` and `ENV:ARI`, tries to
  delete `ENVARC:ARI`, and deletes `ENV:ARI` only if that worked (which
  shows the RAM disk held no lock, so the drawer is not one of the affected
  kind). Otherwise both drawers stay, and the closing message says to
  delete `ENV:ARI` and then `ENVARC:ARI` after a restart (safe then, as no
  file in `ENV:ARI` has been deleted in that session). Older systems keep the plain
  `Delete ENV:ARI ENVARC:ARI ALL`.
- `scripts/envtest` removes the settings with the same commands after
  `AriCtl SAVE` and `USE`, and its third boot deletes the drawers before
  anything has read them, so the machine disk keeps no `ENVARC:ARI`.
- `AriCtl SAVE`/`USE` and AriMixer's Save (`tools/keep.c`) still delete and
  rename a file in `ENV:ARI`. That alone is harmless; it only makes a later
  delete of the drawer fatal, which a user's own `Delete ENV:ARI ALL` would
  be in any case.
- The test suites' `Delete ENV:ARI ENVARC:ARI ALL` lines are safe as long as
  the machine disk has no `ENVARC:ARI` at boot, which is how every suite
  leaves it.
