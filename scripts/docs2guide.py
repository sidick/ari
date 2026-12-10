#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Build ARI.guide from the user docs in userdocs/.

    docs2guide.py MKDOCS.YML OUT.guide [--version VER] [--date DD.MM.YYYY]

userdocs/ is the one source of the user documentation: mkdocs.yml makes
it the web site, and this makes it one AmigaGuide database for reading
on the Amiga. The pages and their order are mkdocs.yml's nav; each page
is a node, and the main node (index.md) ends with a contents menu in the
nav's sections.

The Markdown the pages use: one `#` title per page, `##` and `###`
headings, paragraphs, `-` and `1.` lists, `>` quotes, fenced code, pipe
tables, **bold**, *emphasis*, `code`, links. A link to another page
(Page.md, Page.md#anchor) becomes a node link; one within the page shows
as bold text; one elsewhere as its text and URL. Text is wrapped here at
76 columns, so the database needs no @wordwrap and reads the same in
every AmigaGuide and MultiView. Anything else is an error, not a guess.
"""

import argparse
import os
import re
import sys

WIDTH = 76

# Typography the Amiga's Latin-1 fonts lack.
ASCII = {"—": "-", "–": "-", "‘": "'", "’": "'", "“": '"',
         "”": '"', "…": "...", "→": "->", "←": "<-",
         "≤": "<=", "≥": ">=", "−": "-", "≈": "~", " ": " "}


class Error(Exception):
    pass


def escape(s):
    return s.replace("\\", "\\\\").replace("@", "\\@")


def plain(s):
    """Text without its markup: for headings, table cells and link labels."""
    s = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", s)
    return re.sub(r"\*\*|`|(?<![\w*])\*(?=\S)|(?<=\S)\*(?![\w*])", "", s)


def read_nav(mkdocs):
    """mkdocs.yml's nav, without needing a YAML parser: a list of
    (section or None, title, file)."""
    nav, section, inside = [], None, False
    with open(mkdocs, encoding="utf-8") as f:
        for line in f:
            if re.match(r"nav:\s*$", line):
                inside = True
                continue
            if not inside or not line.strip() or line.lstrip().startswith("#"):
                continue
            if not line.startswith(" "):
                break
            m = re.match(r"(\s*)- ([^:]+):\s*(\S*)\s*$", line)
            if not m:
                raise Error(f"mkdocs.yml: a nav line I cannot read: {line.rstrip()}")
            indent, title, file = len(m.group(1)), m.group(2).strip(), m.group(3)
            if not file:
                section = title
            else:
                nav.append((section if indent > 2 else None, title, file))
    if not nav or nav[0][2] != "index.md":
        raise Error("mkdocs.yml: the nav must start with index.md")
    return nav


class Words:
    """A paragraph's words, each as written to the guide and as shown."""

    INLINE = re.compile(r"`([^`]*)`|\*\*(.+?)\*\*|(?<![\w*])\*(?=\S)(.+?)(?<=\S)\*(?![\w*])"
                        r"|\[([^\]]+)\]\(([^)]+)\)")

    def __init__(self, text, page):
        self.words = []         # (raw, shown length)
        self.space = True       # the text so far ends in a blank
        pos = 0
        for m in self.INLINE.finditer(text):
            self.text(text[pos:m.start()])
            if m.group(1) is not None:
                self.text(m.group(1))
            elif m.group(2) is not None or m.group(3) is not None:
                self.text(plain(m.group(2) or m.group(3)), "@{b}", "@{ub}")
            else:
                self.link(plain(m.group(4)), m.group(5), page)
            pos = m.end()
        self.text(text[pos:])
        if "`" in self.raw():
            raise Error(f"{page.name}: unbalanced backquote in: {text}")

    def raw(self):
        return " ".join(r for r, _ in self.words)

    def link(self, label, target, page):
        m = re.fullmatch(r"([\w-]+)\.md(#[\w-]*)?", target)
        if m:
            node = page.nodes.get(m.group(1) + ".md")
            if not node:
                raise Error(f"{page.name}: link to {target}, which is not in the nav")
            self.word(f'@{{"{escape(label).replace(chr(34), chr(39))}" link {node}}}',
                      len(label) + 2)
        elif target.startswith("#"):
            self.text(label, "@{b}", "@{ub}")
        elif re.match(r"https?://", target):
            self.text(f"{label} ({target})")
        else:
            raise Error(f"{page.name}: link to {target}, not a page or a URL")

    def word(self, raw, shown):
        """Add a word; one that starts mid-word joins the word before."""
        if not self.space and self.words:
            r, n = self.words[-1]
            self.words[-1] = (r + raw, n + shown)
        else:
            self.words.append((raw, shown))
        self.space = False

    def text(self, text, pre="", post=""):
        if not text:
            return
        parts = text.split()
        if text[0].isspace():
            self.space = True
        for i, w in enumerate(parts):
            if i:
                self.space = True
            self.word((pre if i == 0 else "") + escape(w) +
                      (post if i == len(parts) - 1 else ""), len(w))
        self.space = text[-1].isspace()

    def wrap(self, first, rest):
        lines, line, n, start = [], first, len(first), True
        for raw, shown in self.words:
            if not start and n + 1 + shown > WIDTH:
                lines.append(line)
                line, n, start = rest, len(rest), True
            if not start:
                line += " "
                n += 1
            line += raw
            n += shown
            start = False
        lines.append(line)
        return lines


def table(rows, page):
    cells = [[plain(c.strip()) for c in r.strip().strip("|").split("|")] for r in rows]
    if len(cells) < 2 or not all(re.fullmatch(r":?-+:?", c) for c in cells[1]):
        raise Error(f"{page.name}: a table needs a header row and a --- row")
    del cells[1]
    cols = max(len(r) for r in cells)
    cells = [r + [""] * (cols - len(r)) for r in cells]
    widths = [max(len(r[i]) for r in cells) for i in range(cols)]
    # The last column takes what room is left, wrapped onto more lines.
    room = WIDTH - 2 - sum(widths[:-1]) - 2 * (cols - 1)
    if room < 20:
        raise Error(f"{page.name}: a table too wide for the guide: {rows[0].strip()}")
    widths[-1] = min(widths[-1], room)
    out = []
    for k, r in enumerate(cells):
        last, parts = [], ""
        for w in r[-1].split():
            if parts and len(parts) + 1 + len(w) > widths[-1]:
                last.append(parts)
                parts = w
            else:
                parts = f"{parts} {w}" if parts else w
        last.append(parts)
        for n, piece in enumerate(last):
            lead = r[:-1] if n == 0 else [""] * (cols - 1)
            line = "  " + "  ".join(c.ljust(widths[i]) for i, c in enumerate(lead + [piece]))
            out.append(escape(line.rstrip()))
        if k == 0:
            out.append("  " + "  ".join("-" * w for w in widths))
    return out


class Page:
    def __init__(self, name, title, text, nodes):
        self.name, self.title, self.nodes = name, title, nodes
        self.lines = text.splitlines()

    def render(self):
        """The page's body as guide lines (its # title is the node's)."""
        out, i, lines = [], 0, self.lines
        block = re.compile(r"(- |\d+\. |> ?|```|\||#+ )")
        while i < len(lines):
            line = lines[i]
            if not line.strip():
                i += 1
                continue
            if line.startswith("```"):
                i += 1
                out.append("")
                while i < len(lines) and not lines[i].startswith("```"):
                    out.append("    " + escape(lines[i]))
                    i += 1
                if i == len(lines):
                    raise Error(f"{self.name}: an unclosed code block")
                i += 1
                out.append("")
                continue
            m = re.match(r"(#+) (.+)", line)
            if m:
                i += 1
                if len(m.group(1)) == 1:
                    continue            # the title, shown by the node
                head = plain(m.group(2))
                under = "=" if len(m.group(1)) == 2 else "-"
                out += ["", escape(head), under * len(head), ""]
                continue
            if line.startswith("|"):
                rows = []
                while i < len(lines) and lines[i].startswith("|"):
                    rows.append(lines[i])
                    i += 1
                out += [""] + table(rows, self) + [""]
                continue
            if line.startswith(">"):
                text = []
                while i < len(lines) and lines[i].startswith(">"):
                    text.append(lines[i].lstrip(">").strip())
                    i += 1
                out += [""] + Words(" ".join(text), self).wrap("  | ", "  | ") + [""]
                continue
            m = re.match(r"(- |\d+\. )(.*)", line)
            if m:
                text = m.group(2)
                i += 1
                while i < len(lines) and lines[i].startswith("  ") and lines[i].strip() \
                        and not lines[i].lstrip().startswith("```"):
                    text += " " + lines[i].strip()
                    i += 1
                marker = "  * " if m.group(1) == "- " else "  " + m.group(1)
                out += Words(text, self).wrap(marker, " " * len(marker))
                continue
            text = line.strip()
            i += 1
            while i < len(lines) and lines[i].strip() and not block.match(lines[i]):
                text += " " + lines[i].strip()
                i += 1
            out += [""] + Words(text, self).wrap("", "") + [""]
        # One blank line between blocks, none at either end.
        clean = []
        for l in out:
            if l == "" and (not clean or clean[-1] == ""):
                continue
            clean.append(l)
        while clean and clean[-1] == "":
            clean.pop()
        return clean


def node_name(file):
    return "main" if file == "index.md" else file[:-3]


def convert(mkdocs, version, date):
    root = os.path.join(os.path.dirname(os.path.abspath(mkdocs)), "userdocs")
    nav = read_nav(mkdocs)
    nodes = {file: node_name(file) for _, _, file in nav}
    out = ["@database ARI.guide",
           f"@$VER: ARI.guide {version} ({date})",
           "@author Simon Dick",
           "@(c) Mozilla Public License 2.0",
           ""]
    for k, (_, title, file) in enumerate(nav):
        with open(os.path.join(root, file), encoding="utf-8") as f:
            text = f.read()
        for a, b in ASCII.items():
            text = text.replace(a, b)
        m = re.match(r"# (.+)", text)
        if not m:
            raise Error(f"{file}: does not start with a # title")
        page = Page(file, plain(m.group(1)), text, nodes)
        out.append(f'@node {nodes[file]} "{escape(page.title)}"')
        if k:
            out.append("@toc main")
        out += ["", escape(page.title), "#" * len(page.title), ""]
        out += page.render()
        if k == 0:
            section = None
            for sec, t, f in nav[1:]:
                if sec != section:
                    out += ["", escape(sec or "")]
                    section = sec
                out.append(f'  @{{"{escape(t)}" link {nodes[f]}}}')
        out += ["@endnode", ""]
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("mkdocs")
    ap.add_argument("out")
    ap.add_argument("--version", default="0.0")
    ap.add_argument("--date", default="01.01.2026")
    a = ap.parse_args()
    try:
        guide = convert(a.mkdocs, a.version, a.date)
        data = guide.encode("latin-1")
    except Error as e:
        sys.exit(f"docs2guide: {e}")
    except UnicodeEncodeError as e:
        sys.exit(f"docs2guide: a character the Amiga cannot show: {e.object[e.start]!r}")
    with open(a.out, "wb") as f:
        f.write(data + b"\n")


if __name__ == "__main__":
    main()
