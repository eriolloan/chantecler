#!/usr/bin/env python3
"""The interface's module graph, read from the objects of the device build.

A module is one apps/shell/*.c. What it exports is what its object
defines globally; it uses another module when its object leaves one of
that module's symbols undefined. Read from the objects, not the sources:
what the linker sees is what is true, macros and #ifdefs settled.

  deps.py            the table (markdown), then the counts; a module's
                     role is the first sentence of its header's comment
  deps.py check      compare with deps.base; exit 1 on any difference
  deps.py bless      adopt the graph as it is in deps.base
  deps.py why A B    the symbols of B that A uses

`check` fails on three things:
  - an export nobody uses outside its file (another module, the core, a
    host test): make it static, and let the compiler say whether it is
    dead. Not blessable.
  - a NEW export, or a NEW dependency that closes a cycle: the graph got
    worse. Undo it, or bless it and say why in the commit.
  - anything else that moved (an export or a dependency gone, a new
    dependency on no cycle): bless, so the base stays what is true and
    the next addition is seen.
Exit 2: no objects to read (make the device build first).

DEPS_BUILD names another build directory, NM another nm.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
BUILD = Path(os.environ.get("DEPS_BUILD", ROOT / "build-ipod6g"))
NM = os.environ.get("NM", "nm")
BASE = HERE / "deps.base"
SRC = ROOT / "apps" / "shell"


def nm(args, objs):
    out = subprocess.run([NM, "-P", *args, *map(str, objs)], check=True,
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        f = line.split()
        if len(f) >= 2:             # `file.o:` headers have one field
            yield f[0], f[1]


def read():
    """exports {module: {symbol: type}}, uses {module: {provider: {symbols}}},
    orphans [(module, symbol)]"""
    objs = sorted((BUILD / "apps" / "shell").glob("*.o"))
    if not objs:
        print(f"no objects under {BUILD}/apps/shell: make the device build first")
        sys.exit(2)
    exports, owner = {}, {}
    for o in objs:
        exports[o.stem] = dict(nm(["-g", "--defined-only"], [o]))
        for s in exports[o.stem]:
            owner[s] = o.stem
    uses = {m: {} for m in exports}
    used = set()
    for o in objs:
        for s, _ in nm(["-u"], [o]):
            p = owner.get(s)
            if p and p != o.stem:
                uses[o.stem].setdefault(p, set()).add(s)
                used.add(s)
    # the core's side of shell.h, and whatever else it reaches for
    core = [o for o in BUILD.rglob("*.o")
            if "apps/shell/" not in o.as_posix() and "apps/plugins/" not in o.as_posix()]
    used.update(s for s, _ in nm(["-u"], core) if s in owner)
    # a host test calls into the file it compiles
    tests = " ".join(t.read_text() for t in (HERE / "tests").glob("t_*.c"))
    used.update(set(re.findall(r"\b[A-Za-z_]\w*\b", tests)) & owner.keys())
    orphans = sorted((m, s) for s, m in owner.items() if s not in used)
    return exports, uses, orphans


def tangles(uses):
    """Tarjan: the strongly connected components, {module: component id}"""
    index, low, comp, stack, on = {}, {}, {}, [], set()
    n = [0]

    def visit(v):
        index[v] = low[v] = n[0]
        n[0] += 1
        stack.append(v)
        on.add(v)
        for w in uses[v]:
            if w not in index:
                visit(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            while True:
                w = stack.pop()
                on.discard(w)
                comp[w] = v
                if w == v:
                    break

    for v in uses:
        if v not in index:
            visit(v)
    return comp


def header(module):
    """the file that says what a module is: its header, the shared one for
    the kernel, its source when it has no header of its own"""
    h = SRC / ("shell_internal.h" if module == "shell" else f"{module}.h")
    return h if h.exists() else SRC / f"{module}.c"


def role(module):
    """The first sentence of the comment at the top of that file: after
    the licence, with only blank and preprocessor lines before it, and a
    blank or preprocessor line after it -- a comment that sits on a
    declaration is that declaration's, not the module's."""
    h = header(module)
    if not h.exists():
        return None
    text = h.read_text()
    at = 0
    for m in re.finditer(r"/\*(.*?)\*/[^\n]*\n([^\n]*)", text, re.S):
        between = text[at:m.start()].splitlines()
        at = m.end(1) + 2
        if "Copyright" in m.group(1):
            continue
        if any(l.strip() and not l.startswith("#") for l in between):
            return None
        if m.group(2).strip() and not m.group(2).startswith("#"):
            return None
        words = " ".join(m.group(1).replace("*", " ").split())
        return re.split(r"(?<=\.)\s", words)[0].rstrip(".")
    return None


def state(exports, uses):
    lines = {f"export {m} {s}" for m, syms in exports.items() for s in syms}
    lines |= {f"edge {a} {b}" for a, ps in uses.items() for b in ps}
    return lines


def table(exports, uses, orphans):
    """the modules, the most used first, then the counts: markdown lines"""
    comp = tangles(uses)
    size = {}
    for c in comp.values():
        size[c] = size.get(c, 0) + 1
    users = {m: sorted(a for a, ps in uses.items() if m in ps) for m in exports}
    out = ["| Module | Role | Lines | Exports (code + data) | Used by | Uses | In a cycle |",
           "|---|---|---|---|---|---|---|"]
    for m in sorted(exports, key=lambda m: (-len(users[m]), m)):
        src = SRC / f"{m}.c"
        code = sum(t in "Tt" for t in exports[m].values())
        out.append(f"| `{m}.c` | {role(m) or '?'} "
                   f"| {sum(1 for _ in src.open()) if src.exists() else '?'} "
                   f"| {code} + {len(exports[m]) - code} | {len(users[m])} "
                   f"| {len(uses[m])} | {'yes' if size[comp[m]] > 1 else 'no'} |")
    edges = sum(len(ps) for ps in uses.values())
    mutual = sum(1 for a, ps in uses.items() for b in ps if a < b and a in uses[b])
    out += ["",
            f"{len(exports)} modules, {sum(map(len, exports.values()))} exports, "
            f"{edges} dependencies, {mutual} mutual pairs; "
            f"largest tangle: {max(size.values())} modules; "
            f"{len(orphans)} exports with no user outside their file."]
    return out


def check(exports, uses, orphans):
    bad = False
    for m, s in orphans:
        print(f"UNUSED  {m}.c exports {s}, used nowhere else: static, or dead")
        bad = True
    if not BASE.exists():
        print(f"no {BASE.name}: deps.py bless")
        return 1
    base = {l for l in BASE.read_text().splitlines() if l and l[0] != "#"}
    now = state(exports, uses)
    comp = tangles(uses)
    for l in sorted(now - base):
        kind, a, b = l.split()
        if kind == "export":
            print(f"NEW     {a}.c exports {b}")
        elif comp[a] == comp[b]:
            print(f"CYCLE   {a}.c now uses {b}.c, which leads back to it "
                  f"({', '.join(sorted(uses[a][b]))})")
        else:
            print(f"moved   {a}.c now uses {b}.c, on no cycle: bless")
        bad = True
    for l in sorted(base - now):
        kind, a, b = l.split()
        what = f"no longer exports {b}" if kind == "export" else f"no longer uses {b}.c"
        print(f"moved   {a}.c {what}: bless")
        bad = True
    if not bad:
        print(f"deps ok: {len(now)} lines match {BASE.name}")
    return 1 if bad else 0


def bless(exports, uses, orphans):
    if orphans:
        for m, s in orphans:
            print(f"UNUSED  {m}.c exports {s}, used nowhere else: static, or dead")
        print("not blessed: an export nobody uses is not a state to keep")
        return 1
    head = ("# The interface's module graph as last blessed: `deps.py check`\n"
            "# compares, `deps.py bless` rewrites. Not written by hand.\n")
    BASE.write_text(head + "\n".join(sorted(state(exports, uses))) + "\n")
    print(f"{BASE.name}: blessed")
    return 0


def why(uses, a, b):
    for s in sorted(uses.get(a, {}).get(b, ())):
        print(s)
    return 0


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "table"
    if cmd not in ("table", "check", "bless", "why") or (cmd == "why" and len(sys.argv) != 4):
        sys.exit(__doc__)
    exports, uses, orphans = read()
    if cmd == "table":
        print("\n".join(table(exports, uses, orphans)))
        return 0
    if cmd == "why":
        return why(uses, sys.argv[2], sys.argv[3])
    return (check if cmd == "check" else bless)(exports, uses, orphans)


if __name__ == "__main__":
    sys.exit(main())
