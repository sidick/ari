# Licence for the main repository: BSD-2-Clause or MPL-2.0

Desk research, 6 Dec 2026, for the Phase 0 item "Licence choice"
(`docs/proposal.md`, "Licence and repositories"). This is a comparison
for the owner to decide on. It is not legal advice.

## Facts the choice depends on

### AHI's licences

| Part of AHI | Licence | Source |
| --- | --- | --- |
| AHI 6 overall | "AHI version 6 is (L)GPL:ed. See COPYING and COPYING.LIB inside the archive for more information." | `ahidev.readme`, "DISTRIBUTABILITY", in `m68k-amigaos-ahidev.lha` (Aminet `driver/audio`, files dated 20 Nov 2005); same text in the `ahisrc` readme (`https://aminet.net/driver/audio/ahisrc.readme`) |
| `ahi.device` | GNU Library GPL v2 or later | `Device/COPYING` and the header of `Device/device.c` in `mheyer32/AHI` at `e3fe57e` |
| AHI prefs, AddAudioModes | GNU GPL v2 or later | `AHI/COPYING`, `AddAudioModes/COPYING`, header of `AHI/ahi.c` |
| Drivers | "As a special exception of the LGPL, AHI sound card drivers do not need to be GPL or LGPL compatible. Any license is acceptable, and the source code does not have to be provided." | `COPYING.DRIVERS` lines 2–4 (same file in the developer archive). Added 29 Dec 2001, commit `703425c` |
| Developer headers (`devices/ahi.h`, `libraries/ahi_sub.h`, `.i`, SFD, FD) | Each header says only "(C) Copyright 1994-2005 Martin Blom / All Rights Reserved." No licence notice in the files. The `Include/` directory has no licence file of its own | `Developer/Include/C/devices/ahi.h` lines 9–10, `libraries/ahi_sub.h` lines 10–11, `Asm/.../*.i` lines 10–11; `mheyer32/AHI` `Include/` |
| AHI 4.18 developer archive | "Copyright ©1994-1997 Martin Blom. Freely distributable in unmodified form." | `https://aminet.net/dev/misc/ahidev_4.18.readme`, lines 154–158 |

What follows from this (inferred, not legal advice):

- `ari.audio` is an AHI sound-card driver, so `COPYING.DRIVERS` lets it
  carry any licence. This confirms the proposal's statement.
- The server, the adapter and `ari.library` use the headers for constants
  and structure layouts only. The headers carry no licence text, but they
  ship in an archive declared (L)GPL and describe the LGPL `ahi.device`.
  Under LGPL v2, section 5: "If such an object file uses only numerical
  parameters, data structure layouts and accessors, and small macros and
  small inline functions (ten lines or less in length), then the use of
  the object file is unrestricted" (`COPYING.LIB` lines 252–256). That
  covers ARI's use whichever licence ARI picks.
- Do not copy AHI's header files into the ARI repository. The "All Rights
  Reserved" line and the v4 archive's "unmodified form" terms make a
  vendored copy the one awkward case. The AmigaPorts toolchain already
  installs them from `m68k-amigaos-ahidev.lha`
  (`/Users/simond/src/amiga-gcc/sdk/ahi.sdk`), so the build can use them
  from there. If ARI needs its own declarations (for example for the v4
  raw timer pointers), write them from the documented layout.
- The choice between BSD-2-Clause and MPL-2.0 is therefore not
  constrained by AHI. Both work.

### How ARI is distributed

- Aminet LHA archives with binaries, mirrored and copied as they are.
- Copyleft decoder plugins in a separate repository and archive, as
  shared libraries opened at run time through their own jump tables.
- Third-party AHI drivers are never redistributed.
- Contributors may come from the Amiga community, often one-off and
  without paperwork.

## The two licences side by side

Texts used: MPL-2.0 from `https://www.mozilla.org/media/MPL/2.0/index.txt`;
BSD-2-Clause from SPDX
(`https://raw.githubusercontent.com/spdx/license-list-data/main/text/BSD-2-Clause.txt`).

| Question | BSD-2-Clause | MPL-2.0 |
| --- | --- | --- |
| Binary-only redistribution (an Aminet archive with no source) | Allowed. Condition 2: "Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution." In practice, a licence file in the archive | Allowed, if the source is available and the recipient is told where. §3.2(a): the Covered Software "must also be made available in Source Code Form … and You must inform recipients of the Executable Form how they can obtain a copy of such Source Code Form by reasonable means in a timely manner, at a charge no more than the cost of distribution". In practice, a line in the readme pointing at the repository and tag. Binaries may be sublicensed under other terms that do not restrict the source rights (§3.2(b)) |
| Source notices | Keep the copyright notice and licence text (condition 1) | Keep existing notices (§3.4). Exhibit A notice in each file, or "in a location (such as a LICENSE file in a relevant directory) where a recipient would be likely to look" |
| Patents | No express patent grant | Express grant from each contributor for their contributions (§2.1(b)). Rights end for anyone who sues claiming a Contributor Version infringes a patent (§5.2) |
| Copyleft scope | None | Per file. "Modifications" are changed files and new files that contain Covered Software (§1.10). New files added beside them are not covered; a combination is a "Larger Work" under any terms (§1.7, §3.3) |
| Effect on forks | A fork may close its source, including changes to ARI's own files | A fork that ships binaries must publish its changed ARI files under MPL-2.0. It may add new closed files, and may build ARI into a closed product (an OS release) as a Larger Work |
| Combination with GPL plugins | Compatible. FSF: "a lax, permissive non-copyleft free software license, compatible with the GNU GPL" | Compatible unless the "Incompatible With Secondary Licenses" notice (Exhibit B) is added. FSF: "Section 3.3 provides indirect compatibility between this license and the GNU GPL version 2.0, the GNU LGPL version 2.1, the GNU AGPL version 3, and all later versions of those licenses." §1.12 lists GPL 2.0 itself, so GPL-2.0-only plugins are included |
| Changing the licence later | Anyone may redistribute under MPL, GPL or other terms by keeping the notice | Moving away from MPL needs every contributor's consent; adding GPL terms for a combination is allowed (§3.3) |
| Familiar in the Amiga community | Yes (BSD/MIT family is common) | Less common, but used by Emu68, and the AROS Public License is based on MPL 1.1 |

FSF texts quoted from `https://www.gnu.org/licenses/license-list.html`
(entries `#FreeBSD` and `#MPL-2.0`), fetched 6 Dec 2026.

### GPL plugins: what the host licence changes

The FSF's view of run-time plugins (`https://www.gnu.org/licenses/gpl-faq.html#GPLPlugins`):
"If the main program dynamically links plug-ins, and they make function
calls to each other and share data structures, we believe they form a
single combined program". ARI plugins are libraries called through jump
tables and sharing buffers, so under the FSF's view an ARI binary
distributed for use with a GPL decoder plugin forms a combined program,
and (`#NFUseGPLPlugins`) "the main program must be released under the GPL
or a GPL-compatible free software license, and the terms of the GPL must
be followed when the main program is distributed for use with these
plug-ins."

Both candidate licences are GPL-compatible, and ARI's source is public
anyway, so either one meets this. The separate plugin repository and
archive remain useful: they keep GPL source obligations with the plugin
archive and keep the core archive free of them. Inferred: the user, not a
distributor, combines a GPL plugin and a closed hosted AHI driver in one
running server; the GPL regulates distribution, so this is not expected
to be a problem, but no ARI archive should bundle both.

### What similar projects use

| Project | Licence | Source |
| --- | --- | --- |
| AHI | GPL-2.0+ / LGPL-2.0+, drivers any licence | `COPYING*` in `mheyer32/AHI` |
| AROS | AROS Public License 1.1, "based on the MPL"; also carries GPL and LGPL parts | `LICENSE`, `LICENSE.GPL`, `LICENSE.LGPL` in `aros-development-team/AROS` |
| Emu68 | MPL-2.0 | GitHub `michalsc/Emu68` licence metadata |
| PiStorm | MIT | GitHub `captain-amygdala/pistorm` |
| AAR (BlitterStudio) | MIT | `/Users/simond/src/external/aar/LICENSE` |
| BoingCast (AHI driver, Dec 2026) | Apache-2.0 | Aminet `mus/misc/BoingCast.readme`; GitHub `akustikrausch/boingcast` |
| AmiSSL | Apache-2.0 | GitHub `jens-maus/amissl` |
| YAM | GPL-2.0 | GitHub `jens-maus/yam` |
| libSDL2 for AmigaOS 3 | zlib | GitHub `bdgscotland/libSDL2-amigaos3` |
| CA0106 AHI driver | GPL-2.0 | GitHub `mirq/ca0106-ahi` |
| AmigaPorts m68k-amigaos-gcc | GPL-2.0 | GitHub `AmigaPorts/m68k-amigaos-gcc` |

Current projects are split between permissive (MIT, Apache-2.0, zlib) and
copyleft (GPL), with MPL-2.0 used by Emu68 and an MPL-derived licence by
AROS. Neither candidate would be unusual.

## Points specific to ARI

- **AHI's history argues for file-level copyleft.** The proposal notes
  that OS4, MorphOS and AROS ship AHI 6 "with patches". Only AROS's
  patches were found as source during this research (`prior-art.md`).
  AHI's (L)GPL should have required the others' patches to `ahi.device`
  to be published; whether they were was not checked. Under BSD-2, a
  vendor's changes to ARI could legally stay private. Under MPL-2.0,
  changes to ARI's files must be published; new closed files may sit
  beside them.
- **Closed drivers and plugins stay possible under both.** Under MPL-2.0
  a closed native driver or plugin is a separate file in a Larger Work;
  under BSD-2 nothing restricts it.
- **Aminet.** BSD-2 needs a licence file in the archive. MPL-2.0 needs the
  same plus a readme line naming where the source is (repository URL and
  release tag). Both are one-time edits to the release template.
- **Contributors.** MPL-2.0 gives every contributor's patent licence to
  all users, which BSD-2 does not do expressly. MPL-2.0 needs a header
  in each source file (or the LICENSE-file fallback in Exhibit A). Under
  both, contributions come in under the repository's licence
  ("inbound = outbound"); a sign-off line (DCO) is enough, and no CLA is
  needed.
- **One-way door.** A BSD-2 project can later move to MPL-2.0 for new
  work; an MPL-2.0 project cannot move to BSD-2 without every
  contributor's agreement.
- **AROS port.** The AROS tree already holds code under several licences
  (APL, GPL, LGPL). Either candidate could be kept in-tree as it is.
  Not confirmed with the AROS team.

## Recommendation (for Simon to decide; not legal advice)

**MPL-2.0, without the Exhibit B notice**, for the main repository.

Reasons, in order:

1. It keeps changes to ARI's own files public when someone ships them,
   which is the failure seen with AHI's platform forks, without making
   closed drivers, closed plugins or inclusion in a closed OS release
   impossible.
2. It contains an express patent licence and a patent-retaliation clause;
   BSD-2 contains neither.
3. It is compatible with GPL and LGPL plugins through §3.3, and leaving
   out Exhibit B keeps that path open. The separate plugin archive works
   the same as under BSD-2.
4. Its Aminet cost is one readme line pointing at the source, plus file
   headers in the repository.
5. It already has precedent nearby: Emu68 uses it, and AROS's licence is
   derived from MPL 1.1.

Choose **BSD-2-Clause** instead if the priority is the least friction for
contributors and downstream users, including letting OS vendors ship
modified ARI files without publishing them. It is the simpler licence and
can still be moved to MPL-2.0 later; the reverse move is hard.

Either way: do not vendor AHI's headers; put the licence text in every
Aminet archive; for MPL-2.0, add the Exhibit A header to each source file
and the source URL and tag to each readme.

## Verified and inferred

Verified: the licence texts and file locations in the tables above; the
AHI readme, `COPYING.DRIVERS` and header wording; the FSF quotations; the
licences of the listed projects (GitHub licence metadata or their licence
files).

Inferred or opinion: how LGPL §5 and `COPYING.DRIVERS` apply to ARI's
use of the headers; the FSF's plugin view (the FSF's position, not law);
whether OS4 or MorphOS published their AHI changes (not checked); the
recommendation itself.
