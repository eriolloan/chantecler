#!/usr/bin/env python3
"""What the documents point at still exists.

  doccheck.py        exit 1 when a reference is broken

In every project document: a link's target file, and its #anchor among
that file's headings (GitHub's slugs). In the documents that describe
the code as it is now (LIVING): a path or a file name in `backticks`
must be a file of the repository. The journals (CHANGES, BACKLOG, AUDIT)
name files as they were on their day and are not held to that.

A name is only judged when it looks like one: a known source extension,
no placeholder in capitals, no glob. A file the build or the device
makes (frames.txt, rockbox.zip) has none of those extensions.
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
DOCS = [ROOT / "AGENTS.md", *sorted(HERE.glob("*.md"))]
LIVING = {"AGENTS.md", "ARCHITECTURE.md", "DECISIONS.md", "DESIGN.md", "NOTES.md"}
NAME = re.compile(r"^[\w./-]+\.(c|h|sh|py|md|conf|lang|S)$")
NOT_FILES = {"lift.c"}      # a struct's field: the column of the lifted row


def slug(heading):
    s = re.sub(r"[`*_]", "", heading.strip().lower())
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


def anchors(path, seen={}):
    if path not in seen:
        seen[path] = {slug(m.group(1)) for m in
                      re.finditer(r"^#{1,6} +(.+?)\s*$", path.read_text(), re.M)}
    return seen[path]


def main():
    # tracked, or new and not ignored: a file a commit is about to add counts
    tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--cached",
                              "--others", "--exclude-standard"], check=True,
                             capture_output=True, text=True).stdout.split("\n")
    names = {t.rsplit("/", 1)[-1] for t in tracked}
    tails = set()               # every path suffix: `gui/splash.c`, `shell/shell.h`
    for t in tracked:
        parts = t.split("/")
        tails.update("/".join(parts[i:]) for i in range(len(parts)))
    bad = 0
    for doc in DOCS:
        fenced = False
        for n, line in enumerate(doc.read_text().splitlines(), 1):
            if line.lstrip().startswith("```"):
                fenced = not fenced
            if fenced or line.startswith("    "):     # a code block is not prose
                continue
            for target in re.findall(r"\]\(([^)\s]+)\)", line):
                if re.match(r"[a-z]+://", target):
                    continue
                file, _, frag = target.partition("#")
                dest = (doc.parent / file) if file else doc
                if not dest.exists():
                    print(f"{doc.name}:{n}: link to {file}, which is not there")
                    bad += 1
                elif frag and dest.suffix == ".md" and frag not in anchors(dest):
                    print(f"{doc.name}:{n}: no heading for #{frag} in {dest.name}")
                    bad += 1
            if doc.name not in LIVING:
                continue
            for span in re.findall(r"`([^`]+)`", line):
                if (not NAME.match(span) or span in NOT_FILES
                        or re.search(r"[A-Z]{3}", span)):
                    continue
                if span not in (tails if "/" in span else names):
                    print(f"{doc.name}:{n}: `{span}` is no file of the repository")
                    bad += 1
    if not bad:
        print(f"docs ok: {len(DOCS)} documents")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
