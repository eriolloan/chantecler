#!/usr/bin/env python3
"""What the firmware would lose if a reference were cut.

The interface replaced Rockbox's screens without removing them, and the
linker keeps whatever something still names: a setting's callback, a
menu's arm. The device build has one section per function, so the
linker already drops what nothing reaches; this tool redoes its garbage
collection to say why a symbol stays and what would leave with a
reference: the code a cut makes dead, measured before it is made.

  reach.py                the firmware as linked, by kind of section
  reach.py why SYM        a chain of references that keeps SYM
  reach.py without SYM... what leaves, by source file, once nothing
                          names these symbols
  reach.py dead           the objects the linker keeps nothing of:
                          what may leave SOURCES

It trusts nothing it cannot check: the graph it builds from the objects'
relocations must reproduce the set of sections the linker itself kept
(the map of build-ipod6g), or it says how far off it is.

Exit 0, or 2 when the device build is not there.
"""
import os
import re
import struct
import sys
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
BUILD = ROOT / "build-ipod6g"

SHF_WRITE, SHF_ALLOC, SHF_EXEC = 1, 2, 4
SHT_SYMTAB, SHT_NOBITS, SHT_REL = 2, 8, 9


# ---------- the objects ----------

def members(path):
    """(name, bytes) of an object, or of each object in an archive"""
    data = Path(path).read_bytes()
    if not data.startswith(b"!<arch>\n"):
        yield None, data
        return
    at, longnames = 8, b""
    while at + 60 <= len(data):
        name = data[at:at + 16].rstrip()
        size = int(data[at + 48:at + 58])
        body = data[at + 60:at + 60 + size]
        at += 60 + size + (size & 1)
        if name == b"//":
            longnames = body
        elif name != b"/":
            if name.startswith(b"/"):       # /123: an offset in the long names
                o = int(name[1:])
                name = longnames[o:longnames.index(b"/\n", o)]
            yield name.rstrip(b"/").decode(), body


class Obj:
    """the sections, symbols and relocations of one ELF32 object"""

    def __init__(self, name, d):
        self.name = name
        shoff, = struct.unpack_from("<I", d, 32)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 46)
        raw = [struct.unpack_from("<10I", d, shoff + i * shentsize) for i in range(shnum)]
        strs = raw[shstrndx]

        def cstr(base, off):
            return d[base + off:d.index(b"\0", base + off)].decode()

        # (name, type, flags, size)
        self.sec = [(cstr(strs[4], s[0]), s[1], s[2], s[5]) for s in raw]
        self.sym, self.rel = [], defaultdict(list)
        for s in raw:
            if s[1] == SHT_SYMTAB:
                names = raw[s[6]][4]
                for i in range(s[5] // 16):
                    n, value, size, info, _, shndx = struct.unpack_from("<IIIBBH", d, s[4] + i * 16)
                    self.sym.append((cstr(names, n), shndx, info >> 4, value, size, info & 15))
        for s in raw:
            if s[1] == SHT_REL:
                for i in range(s[5] // 8):
                    off, info = struct.unpack_from("<II", d, s[4] + i * 8)
                    self.rel[s[7]].append((off, info >> 8))


def load():
    """every object the device's link read, and the sections it dropped"""
    mapf = BUILD / "rockbox.map"
    if not mapf.exists():
        print(f"no {mapf}: make the device build first")
        sys.exit(2)
    text = mapf.read_text()
    spec = re.compile(r"(/\S+?\.(?:o|a))(?:\(([^)\s]+)\))?(?=\s|$)", re.M)
    wanted = defaultdict(set)
    for path, member in spec.findall(text):
        wanted[path].add(member or None)
    objs = []
    for path in sorted(wanted):
        for member, data in members(path):
            if member in wanted[path] and data[:4] == b"\x7fELF":
                rel = os.path.relpath(path, BUILD)
                objs.append(Obj(f"{rel}({member})" if member else rel, data))
    # the dropped sections: `name [newline] address size path`
    drop = set()
    block = text[text.index("Discarded input sections"):text.index("Memory Configuration")]
    for name, path, member in re.findall(
            r"^ (\S+)\s+0x[0-9a-f]+\s+0x[0-9a-f]+ (/\S+?\.(?:o|a))(?:\(([^)\s]+)\))?$", block, re.M):
        rel = os.path.relpath(path, BUILD)
        drop.add((f"{rel}({member})" if member else rel, name))
    entry = re.search(r"^ENTRY\((\w+)\)", "".join(
        p.read_text() for p in BUILD.glob("*.link")), re.M)
    return objs, drop, entry.group(1) if entry else "start"


# ---------- the graph ----------

class Graph:
    def __init__(self, objs, drop, entry):
        self.objs = objs
        self.size, self.kind, self.label = {}, {}, {}
        self.kept = set()
        defs = {}
        for oi, o in enumerate(objs):
            for si, (name, typ, flags, size) in enumerate(o.sec):
                if not flags & SHF_ALLOC or not size:
                    continue
                n = (oi, si)
                self.size[n] = size
                self.kind[n] = ("text" if flags & SHF_EXEC else "bss" if typ == SHT_NOBITS
                                else "data" if flags & SHF_WRITE else "rodata")
                self.label[n] = name
                if (o.name, name) not in drop:
                    self.kept.add(n)
            for name, shndx, bind, *_ in o.sym:
                if bind and 0 < shndx < 0xff00 and (bind == 1 or name not in defs):
                    defs[name] = (oi, shndx)
        self.defs = defs
        # edges[n] = [(offset in n, target)]
        self.edges = defaultdict(list)
        for oi, o in enumerate(objs):
            for si, rels in o.rel.items():
                if (oi, si) not in self.size:
                    continue
                for off, symi in rels:
                    name, shndx, bind, *_ = o.sym[symi]
                    t = (oi, shndx) if 0 < shndx < 0xff00 else defs.get(name)
                    if t in self.size and t != (oi, si):
                        self.edges[(oi, si)].append((off, t))
        # the linker's roots: what it kept that nothing it kept refers to
        # (the vectors, what its script KEEPs), and where it enters
        inc = set()
        for n in self.kept:
            for _, t in self.edges[n]:
                inc.add(t)
        self.roots = {n for n in self.kept if n not in inc}
        if entry in defs:
            self.roots.add(defs[entry])

    def node(self, sym):
        return self.defs.get(sym)

    def where(self, n):
        return f"{self.objs[n[0]].name}:{self.label[n]}"

    def reach(self, cut=lambda n, off, t: False):
        """every section a root leads to, and how it was reached"""
        via = {r: None for r in self.roots}
        todo = list(self.roots)
        while todo:
            n = todo.pop()
            for off, t in self.edges[n]:
                if t not in via and not cut(n, off, t):
                    via[t] = n
                    todo.append(t)
        return via

    def total(self, nodes):
        out = defaultdict(int)
        for n in nodes:
            out[self.kind[n]] += self.size[n]
        return out


# ---------- commands ----------

def fmt(tot):
    return (f"{tot['text']:>9,} {tot['rodata']:>9,} {tot['data']:>8,} {tot['bss']:>10,}"
            .replace(",", " "))


def source(g, n):
    """the source file an object stands for, libraries by their name"""
    name = g.objs[n[0]].name
    m = re.match(r"(.*?\.a)\(", name)
    return m.group(1) if m else re.sub(r"\.o$", ".c", name)


def report(g):
    base = g.reach()
    off = (set(base) ^ g.kept)
    print(f"{len(g.objs)} objects, {len(g.size)} sections; the linker kept {len(g.kept)}.")
    if off:
        print(f"CHECK: this graph and the linker disagree on {len(off)} sections "
              f"({sum(g.size[n] for n in off)} bytes):")
        for n in sorted(off, key=lambda n: -g.size[n])[:8]:
            print(f"    {'kept by the linker only' if n in g.kept else 'reached here only'}: "
                  f"{g.where(n)} ({g.size[n]})")
    else:
        print("check: the graph reaches exactly the sections the linker kept.")
    print()
    print(f"{'':28} {'text':>9} {'rodata':>9} {'data':>8} {'bss':>10}")
    print(f"{'as linked':28} {fmt(g.total(base))}")


def find(g, sym):
    """the section of a symbol: a global's, or a static's by its section's name"""
    n = g.node(sym)
    if n is None:
        n = next((n for n, l in g.label.items() if l.split(".", 2)[-1] == sym), None)
    if n is None:
        sys.exit(f"{sym}: no such symbol in the objects")
    return n


def without(g, syms):
    dead = {find(g, s) for s in syms}
    before = set(g.reach())
    after = set(g.reach(lambda n, off, t: t in dead))
    for s in syms:
        if find(g, s) not in before:
            print(f"{s}: unreachable already")
    print(f"{'':28} {'text':>9} {'rodata':>9} {'data':>8} {'bss':>10}")
    print(f"{'as linked':28} {fmt(g.total(before))}")
    print(f"{'without these':28} {fmt(g.total(after))}")
    print(f"{'  it drops':28} {fmt(g.total(before - after))}   ({len(before - after)} sections)")
    print()
    by_file(g, before - after, "leaves")


def dead(g):
    """the objects of apps/ no section of which the linker kept"""
    alive = {n[0] for n in g.kept}
    for i, o in enumerate(g.objs):
        if i not in alive and o.name.startswith("apps/") and "(" not in o.name:
            print(re.sub(r"\.o$", ".c", o.name))


def by_file(g, gone, title):
    by, whole = defaultdict(lambda: defaultdict(int)), defaultdict(int)
    for n in g.size:
        whole[source(g, n)] += g.size[n] if n in g.kept and g.kind[n] != "bss" else 0
    for n in gone:
        by[source(g, n)][g.kind[n]] += g.size[n]
    print(f"{title:44} {'text':>9} {'rodata':>9} {'data':>8} {'bss':>10}  of the file")
    for f in sorted(by, key=lambda f: -(by[f]['text'] + by[f]['rodata'] + by[f]['data'])):
        t = by[f]
        left = t['text'] + t['rodata'] + t['data']
        if left < 256:
            continue
        pct = 100 * left // max(whole[f], 1)
        print(f"{f:44} {fmt(t)}  {pct:3d}%")


def why(g, sym):
    n = find(g, sym)
    via = g.reach()
    if n not in via:
        print(f"{sym}: not reachable")
        return 0
    chain = []
    while n is not None:
        chain.append(n)
        n = via[n]
    for i, n in enumerate(reversed(chain)):
        print(f"{'  ' * min(i, 12)}{g.where(n)}")
    return 0


def main():
    args = sys.argv[1:]
    cmd = args[0] if args else "report"
    if cmd == "without" and len(args) > 1:
        without(Graph(*load()), args[1:])
        return 0
    if (cmd, len(args)) not in (("report", 0), ("report", 1), ("dead", 1), ("why", 2)):
        sys.exit(__doc__)
    g = Graph(*load())
    if cmd == "report":
        report(g)
        return 0
    if cmd == "dead":
        dead(g)
        return 0
    return why(g, args[1])


if __name__ == "__main__":
    sys.exit(main())
