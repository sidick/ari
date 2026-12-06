# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Write DEVS:AudioModes/ARI, the mode file for ari.audio.

An IFF FORM AHIM: AUDN names the driver ("ari", so DEVS:AHI/ari.audio),
and each AUDM is one mode's tag list. Tags with bit 15 set hold the
offset of a string within their own chunk.

    python3 mkmodefile.py OUT
"""

import struct
import sys

TAG_DONE = 0
AHI_TAGBASE = 0x80000000
AHI_TAGBASE_R = AHI_TAGBASE | 0x8000
AHIDB_AUDIOID = AHI_TAGBASE + 100
AHIDB_VOLUME = AHI_TAGBASE + 103
AHIDB_PANNING = AHI_TAGBASE + 104
AHIDB_STEREO = AHI_TAGBASE + 105
AHIDB_HIFI = AHI_TAGBASE + 106
AHIDB_MULTTABLE = AHI_TAGBASE + 108
AHIDB_NAME = AHI_TAGBASE_R + 109

# Hardware ID 0x48 is free in AHI's and AROS's registries (docs/phase4.md).
# The 16-bit modes come first: they are the ones for a 68020 or 68030.
MODES = [
    (0x00480001, 'ARI:16 bit stereo++', True, False),
    (0x00480002, 'ARI:16 bit mono', False, False),
    (0x00480003, 'ARI:HiFi 16 bit stereo++', True, True),
    (0x00480004, 'ARI:HiFi 16 bit mono', False, True),
]


def chunk(cid, body):
    pad = b'\0' if len(body) & 1 else b''
    return cid + struct.pack('>I', len(body)) + body + pad


def audm(mode_id, name, stereo, hifi):
    tags = [(AHIDB_AUDIOID, mode_id), (AHIDB_VOLUME, 1), (AHIDB_PANNING, 1),
            (AHIDB_STEREO, int(stereo)), (AHIDB_HIFI, int(hifi)),
            (AHIDB_MULTTABLE, 0), (AHIDB_NAME, None), (TAG_DONE, 0)]
    strings = len(tags) * 8
    return b''.join(struct.pack('>II', t, strings if d is None else d)
                    for t, d in tags) + name.encode('latin-1') + b'\0'


def main():
    body = b'AHIM' + chunk(b'AUDN', b'ari\0')
    body += b''.join(chunk(b'AUDM', audm(*m)) for m in MODES)
    with open(sys.argv[1], 'wb') as f:
        f.write(chunk(b'FORM', body))


if __name__ == '__main__':
    main()
