#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Write the release archive's Workbench icons (.info files).

    mkicon.py OUTDIR [--png]

Writes every icon in ICONS into OUTDIR at its path there, reads each back
to check it, and with --png writes a preview beside it (NAME.info.png, not
for the archive). The icons are the classic four-colour kind, two
bitplanes in the Workbench palette, with the OS 2.x revision: every
Workbench from 2.04 shows them, and 3.2 too.

The art is drawn here as text, one character a pixel: '.' grey, '#'
black, 'w' white, 'b' blue (pens 0 to 3). The format is struct DiskObject
(workbench/workbench.h), then a drawer's DrawerData, the Image and its
planes, the default tool, the tool types and, for a drawer, the OS 2.x
DrawerData extension.
"""

import os
import struct
import sys
import zlib

PALETTE = {0: (149, 149, 149), 1: (0, 0, 0), 2: (255, 255, 255), 3: (59, 103, 162)}
CHARS = {".": 0, "#": 1, "w": 2, "b": 3}

# do_Type (workbench/workbench.h)
WBDRAWER, WBTOOL, WBPROJECT = 2, 3, 4
NO_ICON_POSITION = -0x80000000

# The drawer the archive unpacks to: a drawer with a sound wave on its front.
ART_DRAWER = """
................................
..########################......
..#wwwwwwwwwwwwwwwwwwwwww##.....
..#wwwwwwwwwwwwwwwwwwwwww#w#....
..########################w#....
..#bbbbbbbbbbbbbbbbbbbbbb#w#....
..#bbbwbbbbbbbwbbbbbbbbbb#w#....
..#bbwbwbbbbbwbwbbbbbbbbb#w#....
..#bwbbbwbbbwbbbwbbbbbbbb#w#....
..#wbbbbbwbwbbbbbwbbbbbwb#w#....
..#bbbbbbbwbbbbbbbwbbbwbb#w#....
..#bbbbbbbbbbbbbbbbwbwbbb#w#....
..#bbbbbbbbbbbbbbbbbwbbbb#w#....
..#bbbbbbbbbbbbbbbbbbbbbb#w#....
..########################w#....
...#wwwwwwwwwwwwwwwwwwwwww#.....
...########################.....
................................
"""

# AriMixer: three faders, at different levels, under a meter bar.
ART_MIXER = """
................................
...#########################....
...#wwwwwwwwwwwwwwwwwwwwwww##...
...#w#####################w##...
...#w#bbbbbbbbbbbbbbwwwww#w##...
...#w#####################w##...
...#wwwwwwwwwwwwwwwwwwwwwww##...
...#wwwww#wwww###wwww#wwwww##...
...#wwwww#wwww#b#wwww#wwwww##...
...#wwww###www###wwww#wwwww##...
...#wwww#b#wwww#wwwww#wwwww##...
...#wwww###wwww#wwww###wwww##...
...#wwwww#wwwww#wwww#b#wwww##...
...#wwwww#wwwww#wwww###wwww##...
...#wwwww#wwwww#wwwww#wwwww##...
...#wwwww#wwwww#wwwww#wwwww##...
....#########################...
................................
"""

# Install-ARI and Deinstall-ARI: a disk with an arrow into it.
ART_INSTALL = """
................................
..........######................
..........#bbbb#................
..........#bbbb#................
..........#bbbb#................
.......####bbbb####.............
........##bbbbbb##..............
.........##bbbb##...............
....#######bbbb#########........
....#wwwwwww##wwwwwwwww##.......
....#w#bbbbbbbbbbbbbbb#w#.......
....#w#bbbbbbbbbbbbbbb#w#.......
....#w#################w#.......
....#wwwwwwwwwwwwwwwwwww#.......
....#wwww###########www#........
....#wwww#bbbbb#ww##www#........
....#wwww###########www#........
....####################........
................................
"""

# ARI.guide: a page of text.
ART_GUIDE = """
................................
.........############...........
.........#wwwwwwwwww##..........
.........#wbbbbbbwww#w#.........
.........#wwwwwwwwww####........
.........#w##########ww#........
.........#wwwwwwwwwwwww#........
.........#w######w####w#........
.........#wwwwwwwwwwwww#........
.........#w##########ww#........
.........#wwwwwwwwwwwww#........
.........#w#####w#####w#........
.........#wwwwwwwwwwwww#........
.........#w#######wwwww#........
.........#wwwwwwwwwwwww#........
.........#wwwwwwwwwwwww#........
.........###############........
................................
"""

INSTALLER = dict(art=ART_INSTALL, do_type=WBPROJECT, default_tool="Installer", stack=20000,
                 tooltypes=("APPNAME=ARI", "MINUSER=NOVICE", "DEFUSER=NOVICE"))

# Paths inside the release tree's parent (build/release), as the archive has them.
ICONS = {
    "ARI.info": dict(art=ART_DRAWER, do_type=WBDRAWER),
    "ARI/Install-ARI.info": INSTALLER,
    "ARI/Deinstall-ARI.info": INSTALLER,
    "ARI/ARI.guide.info": dict(art=ART_GUIDE, do_type=WBPROJECT,
                               default_tool="SYS:Utilities/MultiView", stack=16384),
    "ARI/Tools/AriMixer.info": dict(art=ART_MIXER, do_type=WBTOOL, stack=16384,
                                    tooltypes=("CX_PRIORITY=0", "CX_POPKEY=ctrl alt m",
                                               "CX_POPUP=YES", "(RELEASEKEY=ctrl alt r)")),
}


def parse_art(art):
    rows = [r for r in art.splitlines() if r.strip()]
    w = max(len(r) for r in rows)
    for r in rows:
        bad = set(r) - set(CHARS)
        if bad:
            raise ValueError(f"art has characters that are not pens: {sorted(bad)}")
    return [[CHARS[c] for c in r.ljust(w, ".")] for r in rows], w, len(rows)


def planes(grid, w, h, depth=2):
    """The pixels as depth word-aligned bitplanes, plane 0 first."""
    bpr = (w + 15) // 16 * 2
    out = bytearray()
    for p in range(depth):
        for y in range(h):
            row = bytearray(bpr)
            for x in range(w):
                if grid[y][x] >> p & 1:
                    row[x // 8] |= 0x80 >> x % 8
            out += row
    return bytes(out)


def cstr(s):
    b = s.encode("latin-1") + b"\0"
    return struct.pack(">I", len(b)) + b


def icon(art, do_type, default_tool=None, tooltypes=(), stack=0):
    grid, w, h = parse_art(art)
    drawer = do_type == WBDRAWER
    gadget = struct.pack(">IhhhhHHHIIIIIHI",
                         0,                 # NextGadget
                         0, 0, w, h,        # LeftEdge, TopEdge, Width, Height
                         0x0004,            # Flags: GFLG_GADGIMAGE, complemented when selected
                         0x0003,            # Activation: RELVERIFY | GADGIMMEDIATE
                         0x0001,            # GadgetType: BOOLGADGET
                         1,                 # GadgetRender: an image follows
                         0, 0, 0, 0,        # SelectRender, GadgetText, MutualExclude, SpecialInfo
                         0,                 # GadgetID
                         1)                 # UserData: the OS 2.x revision
    do = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(
        ">BxIIiiIII", do_type,
        1 if default_tool else 0,           # do_DefaultTool
        1 if tooltypes else 0,              # do_ToolTypes
        NO_ICON_POSITION, NO_ICON_POSITION,
        1 if drawer else 0,                 # do_DrawerData
        0,                                  # do_ToolWindow
        stack)
    assert len(do) == 78
    body = b""
    if drawer:
        # DrawerData: the drawer window's NewWindow, then its scroll position.
        body += struct.pack(">hhhhBBIIIIIIIhhhhH", 60, 40, 400, 150, 255, 255,
                            0, 0, 0, 0, 0, 0, 0, 90, 40, 0x7FFF, 0x7FFF, 1)
        body += struct.pack(">ii", 0, 0)
    body += struct.pack(">hhhhhIBBI", 0, 0, w, h, 2, 1, 3, 0, 0) + planes(grid, w, h)
    if default_tool:
        body += cstr(default_tool)
    if tooltypes:
        body += struct.pack(">I", (len(tooltypes) + 1) * 4)
        for t in tooltypes:
            body += cstr(t)
    if drawer:
        # The OS 2.x extension: dd_Flags (show icons), dd_ViewModes (default).
        body += struct.pack(">IH", 1, 0)
    return do + body


def check(data, spec):
    """Read an icon back, as Workbench would, and compare it with its spec."""
    grid, w, h = parse_art(spec["art"])
    magic, version = struct.unpack(">HH", data[:4])
    assert (magic, version) == (0xE310, 1), "not a DiskObject"
    assert struct.unpack(">hh", data[12:16]) == (w, h), "gadget size"
    assert data[48] == spec["do_type"], "do_Type"
    has_tool, has_tt = struct.unpack(">II", data[50:58])
    assert struct.unpack(">i", data[74:78])[0] == spec.get("stack", 0), "stack"
    pos = 78 + (56 if data[48] == WBDRAWER else 0)
    assert struct.unpack(">hhhhh", data[pos:pos + 10]) == (0, 0, w, h, 2), "image header"
    pos += 20
    size = (w + 15) // 16 * 2 * h * 2
    assert data[pos:pos + size] == planes(grid, w, h), "planes"
    pos += size

    def string():
        nonlocal pos
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        s = data[pos + 4:pos + 4 + n]
        assert n and s[-1:] == b"\0", "a string"
        pos += 4 + n
        return s[:-1].decode("latin-1")

    assert bool(has_tool) == bool(spec.get("default_tool")), "default tool present"
    if has_tool:
        assert string() == spec["default_tool"], "default tool"
    tts = spec.get("tooltypes", ())
    assert bool(has_tt) == bool(tts), "tool types present"
    if has_tt:
        n = struct.unpack(">I", data[pos:pos + 4])[0] // 4 - 1
        pos += 4
        assert [string() for _ in range(n)] == list(tts), "tool types"
    if data[48] == WBDRAWER:
        pos += 6
    assert pos == len(data), "trailing bytes"


def png(path, spec, scale=6):
    grid, w, h = parse_art(spec["art"])
    raw = b""
    for row in grid:
        line = b"".join(bytes(PALETTE[c]) * scale for c in row)
        raw += (b"\0" + line) * scale

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + \
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" +
                chunk(b"IHDR", struct.pack(">IIBBBBB", w * scale, h * scale, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def main():
    args = [a for a in sys.argv[1:] if a != "--png"]
    if len(args) != 1:
        sys.exit(__doc__.split("\n\n")[1])
    for name, spec in ICONS.items():
        path = os.path.join(args[0], name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        data = icon(**spec)
        check(data, spec)
        with open(path, "wb") as f:
            f.write(data)
        if "--png" in sys.argv:
            png(path + ".png", spec)


if __name__ == "__main__":
    main()
