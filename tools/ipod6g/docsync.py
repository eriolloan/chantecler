#!/usr/bin/env python3
"""The documents follow the code.

  docsync.py          write MODULES.md again, then check the documents
  docsync.py check    write nothing: a MODULES.md that would change fails

What moves by itself. MODULES.md is written whole, from the device
build's objects and the sources, and never by hand:
  - the table of the interface's modules: role (the first sentence of
    the module's header), lines, exports, users;
  - who uses whom;
  - where every function, macro and struct the documents name is
    defined, file:line. A function that moved, or whose line changed,
    is carried here the next time this runs.

What cannot move by itself fails, with the document's line. In every
project document: a link's target, and its #anchor among that file's
headings. In the documents that describe the code as it is now
(LIVING), between `backticks`:
  - `file.c`, `dir/file.h`: a file of the repository;
  - `name()`, `name(args)`: a function or a function-like macro the
    sources define; `struct name`: a struct they define;
  - `some_name`, `a.some_field`: an identifier with an underscore is a
    word of the sources;
  - `file.c:123`: refused. A line written by hand is stale tomorrow;
    name the function, MODULES.md carries its line.
The journals (CHANGES, BACKLOG, AUDIT) name things as they were on
their day and are only held to their links.

Exit 0 all holds, 1 a reference is broken (or, under `check`, MODULES.md
is stale), 2 no objects to read the modules from.
"""
import re
import subprocess
import sys
from pathlib import Path

import deps

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
MODULES = HERE / "MODULES.md"
DOCS = [ROOT / "AGENTS.md",
        *sorted(p for p in HERE.glob("*.md") if p != MODULES)]
LIVING = {"AGENTS.md", "ARCHITECTURE.md", "DECISIONS.md", "DESIGN.md", "NOTES.md",
          "FINDINGS.md"}
# where a function is looked for, past the interface's own files
CODE = ["apps", "firmware", "lib", "bootloader", "tools/ipod6g"]
NOT_OURS = {"export_shape"}                     # another program's names
FILE = re.compile(r"^[\w./-]+\.(c|h|sh|py|md|conf|lang|S)$")
LINE = re.compile(r"^[\w./-]+\.(c|h|sh|py|S):\d+")
CALL = re.compile(r"^([A-Za-z_]\w*)\(.*\)$")
TYPE = re.compile(r"^(struct|enum|union) ([A-Za-z_]\w*)$")
PATH = re.compile(r"^[A-Za-z_]\w*(?:(?:\.|->)[A-Za-z_]\w*)*$")     # a, a.b, a->b

# definitions, as this tree writes them: at column 0
D_MACRO = re.compile(r"^#\s*define\s+([A-Za-z_]\w*)\(")
D_TYPE = re.compile(r"^(?:(?:static|typedef|const)\s+)*(struct|enum|union)\s+([A-Za-z_]\w*)\s*(\{.*)?$")
D_FUNC = re.compile(r"^(?:[A-Za-z_][^=;(]*?[\s*])?([A-Za-z_]\w*)\s*\(")
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "defined"}


def git(*args):
    return subprocess.run(["git", "-C", str(ROOT), *args], check=False,
                          capture_output=True, text=True).stdout


def definitions(path):
    """{name: line} of the functions and function-like macros a C file
    defines, {"struct name": line} of its types. A function is a column-0
    line whose statement reaches `{` before `;`."""
    out = {}
    lines = path.read_text(errors="replace").split("\n")
    for i, l in enumerate(lines):
        m = D_MACRO.match(l)
        if m:
            out.setdefault(m.group(1), i + 1)
            continue
        m = D_TYPE.match(l)
        if m:
            if m.group(3) or (i + 1 < len(lines) and lines[i + 1].strip() == "{"):
                out.setdefault(f"{m.group(1)} {m.group(2)}", i + 1)
            continue
        m = D_FUNC.match(l)
        if not m or m.group(1) in KEYWORDS:
            continue
        depth = 0
        for l2 in lines[i:i + 16]:
            end = None
            for ch in re.sub(r"/\*.*?\*/|\"[^\"]*\"", "", l2):
                if ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                elif depth == 0 and ch in "{;":
                    end = ch
                    break
            if end:
                if end == "{":
                    out.setdefault(m.group(1), i + 1)
                break
    return out


class Sources:
    """where a name is defined: the interface first, then the core"""

    def __init__(self):
        self.shell = {}
        for f in [*sorted(deps.SRC.glob("*.c")), *sorted(deps.SRC.glob("*.h"))]:
            for name, line in definitions(f).items():
                self.shell.setdefault(name, (f.relative_to(ROOT).as_posix(), line))
        self.core = {}

    def find(self, name):
        return self.shell.get(name) or self.core.get(name)

    def search(self, names):
        """the core's definitions of names, in one pass over its files"""
        want = {n.split()[-1]: n for n in names if n not in self.shell}
        if not want:
            return
        # column-0 lines that carry one of the words; a file not committed
        # yet is a source too
        hits = git("grep", "--untracked", "-nwE",
                   "^[A-Za-z_#].*(" + "|".join(want) + ")", "--",
                   *(f"{d}/*.{e}" for e in "ch" for d in CODE))
        files = {}
        for hit in hits.splitlines():
            f, _, text = hit.split(":", 2)
            files.setdefault(f, set()).update(
                w for w in re.findall(r"[A-Za-z_]\w*", text) if w in want)
        # the fork's tools before the core, a source before a header
        order = sorted(files, key=lambda f: (not f.startswith("tools/"), f.endswith(".h"), f))
        for f, words in ((f, files[f]) for f in order):
            if all(want[w] in self.core for w in words):
                continue
            defs = definitions(ROOT / f)
            for w in words:
                if want[w] in defs:
                    self.core.setdefault(want[w], (f, defs[want[w]]))


def slug(heading):
    s = re.sub(r"[`*_]", "", heading.strip().lower())
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


def anchors(path, seen={}):
    if path not in seen:
        seen[path] = {slug(m.group(1)) for m in
                      re.finditer(r"^#{1,6} +(.+?)\s*$", path.read_text(), re.M)}
    return seen[path]


def prose(doc):
    """(line number, line) of a document's prose: no code block"""
    fenced = False
    for n, line in enumerate(doc.read_text().splitlines(), 1):
        if line.lstrip().startswith("```"):
            fenced = not fenced
        elif not fenced and not line.startswith("    "):
            yield n, line


def check(src):
    """the broken references, and {name: (place, {documents})} of what the
    living documents name"""
    tracked = git("ls-files", "--cached", "--others", "--exclude-standard").split("\n")
    names = {t.rsplit("/", 1)[-1] for t in tracked}
    tails = set()               # every path suffix: `gui/splash.c`, `shell/shell.h`
    for t in tracked:
        parts = t.split("/")
        tails.update("/".join(parts[i:]) for i in range(len(parts)))
    bad, named, words, cited = [], {}, {}, []
    for doc in DOCS:
        for n, line in prose(doc):
            for target in re.findall(r"\]\(([^)\s]+)\)", line):
                if re.match(r"[a-z]+://", target):
                    continue
                file, _, frag = target.partition("#")
                dest = (doc.parent / file) if file else doc
                if dest == MODULES and not dest.exists():
                    continue        # about to be written, or reported stale
                if not dest.exists():
                    bad.append(f"{doc.name}:{n}: link to {file}, which is not there")
                elif frag and dest.suffix == ".md" and frag not in anchors(dest):
                    bad.append(f"{doc.name}:{n}: no heading for #{frag} in {dest.name}")
            if doc.name not in LIVING:
                continue
            for span in re.findall(r"`([^`]+)`", line):
                call, kind = CALL.match(span), TYPE.match(span)
                if LINE.match(span):
                    bad.append(f"{doc.name}:{n}: `{span}` is a line written by hand: "
                               f"name the function, MODULES.md carries its line")
                elif FILE.match(span):
                    # three capitals in a row: a placeholder, `t_NAME.c`
                    if (not re.search(r"[A-Z]{3}", span)
                            and span not in (tails if "/" in span else names)):
                        bad.append(f"{doc.name}:{n}: `{span}` is no file of the repository")
                elif call or kind:
                    cited.append((doc, n, span, call.group(1) if call else span))
                elif PATH.match(span):
                    for w in re.findall(r"[A-Za-z_]\w*", span):
                        if "_" in w and w not in NOT_OURS:
                            words.setdefault(w, f"{doc.name}:{n}")
    src.search({name for _, _, _, name in cited})
    for doc, n, span, name in cited:
        place = src.find(name)
        if place:
            named.setdefault(name, (place, set()))[1].add(doc.stem)
        else:
            what = "function or macro" if "(" in span else name.split()[0]
            bad.append(f"{doc.name}:{n}: `{span}`: the sources define no "
                       f"{what} {name.split()[-1]}")
    if words:
        pats = "\n".join(words)
        # a file not committed yet is a source too
        found = set(subprocess.run(
            ["git", "-C", str(ROOT), "grep", "--untracked", "-owhIF", "-f", "-", "--",
             *CODE, "tools", ":!*.md"],
            input=pats, capture_output=True, text=True).stdout.split())
        for w in sorted(words.keys() - found):
            bad.append(f"{words[w]}: `{w}` is no word of the sources")
    return bad, named


def modules_md(named):
    exports, uses, orphans = deps.read()
    silent = [m for m in sorted(exports) if not deps.role(m)]
    out = ["# The interface's modules",
           "",
           "<!-- Written whole by tools/ipod6g/docsync.py, from the device build's",
           "     objects and the sources. Never edited by hand, and a conflict in it",
           "     is never resolved by hand: run docsync.py again. -->",
           "",
           "What each file under `apps/shell/` is, who uses whom, and where the",
           "functions the documents name are today. `check.sh` rewrites this file;",
           "[ARCHITECTURE.md](ARCHITECTURE.md#5-map-of-the-modules) says how to",
           "read it.",
           "",
           "## Modules",
           "",
           "A role is the first sentence of the module's header. Exports are what",
           "other files link against, code + data; a module is used by, and uses,",
           "so many others.",
           "",
           *deps.table(exports, uses, orphans),
           "",
           "## Who uses whom",
           "",
           "In brackets, how many of the other module's symbols it uses;",
           "`deps.py why A B` names them.",
           "",
           "| Module | Uses |",
           "|---|---|"]
    for m in sorted(exports):
        ps = sorted(uses[m].items(), key=lambda p: (-len(p[1]), p[0]))
        out.append(f"| `{m}.c` | " + ", ".join(f"`{p}.c` ({len(s)})" for p, s in ps) + " |")
    out += ["",
            "## Where the documents' names are",
            "",
            "Every function, macro and struct a document names between backticks,",
            "and where the sources define it.",
            "",
            "| Name | Defined at | Named in |",
            "|---|---|---|"]
    for name in sorted(named, key=str.lower):
        (f, line), docs = named[name]
        shown = name if " " in name else name + "()"
        out.append(f"| `{shown}` | `{f}:{line}` | {', '.join(sorted(docs))} |")
    return "\n".join(out) + "\n", silent


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "write"
    if mode not in ("write", "check") or len(sys.argv) > 2:
        sys.exit(__doc__)
    bad, named = check(Sources())
    new, silent = modules_md(named)
    for m in silent:
        bad.append(f"{deps.header(m).name}: no comment at its top says what the module is")
    old = MODULES.read_text() if MODULES.exists() else ""
    if new != old:
        moved = len(set(new.split("\n")) - set(old.split("\n")))
        if mode == "check":
            bad.append(f"{MODULES.name} is stale ({moved} lines): docsync.py")
        else:
            MODULES.write_text(new)
            print(f"{MODULES.name}: {moved} lines rewritten")
    for b in bad:
        print(b)
    if not bad:
        print(f"docs ok: {len(DOCS)} documents, {len(named)} names placed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
