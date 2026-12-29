#!/usr/bin/env python3
"""Names the addresses of a panic.txt entry.

The firmware writes addresses, not names: where each thread stood when
the interface stalled (firmware/kernel/stall.c), the object a thread was
blocked on, a panic's backtrace. install.sh keeps the symbols of every
build it installs; this reads an entry, finds the build in its first
line and puts under each line what its addresses are: for one in the
code, the function and how far into it (the builds carry no line
numbers); for an `@` object, the variable it is a field of.

  stalls.py [FILE]            the last entry of FILE
  stalls.py [FILE] -n N       the Nth from the end (1: the last)
  stalls.py [FILE] --elf ELF  with these symbols, not the entry's build's

FILE defaults to the iPod's /.rockbox/panic.txt, mounted.

Exit 0, or 2 when the file, the entry or the build's symbols are missing.
"""
import bisect
import getpass
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "rockbox-ipod6g-elf"


def tool(name):
    return shutil.which(name) or str(Path.home() / "rbdev/bin" / name)


def die(msg):
    print(msg, file=sys.stderr)
    sys.exit(2)


def entries(text):
    """panic.txt cut at its `--- ` lines, each with the lines under it"""
    out = []
    for line in text.splitlines():
        if line.startswith("--- ") or not out:
            out.append([])
        out[-1].append(line)
    return out


class Symbols:
    def __init__(self, elf):
        nm = subprocess.run([tool("arm-elf-eabi-nm"), "-n", "--defined-only", str(elf)],
                            capture_output=True, text=True, check=True).stdout
        self.syms = []
        for line in nm.splitlines():
            addr, kind, name = line.split(None, 2)
            if kind in "aA" or name.startswith("$"):
                continue    # absolute values, the mapping symbols of ARM code
            self.syms.append((int(addr, 16), name, kind))
        self.addrs = [s[0] for s in self.syms]
        named = {name: addr for addr, name, _ in self.syms}
        self.text = (named["_textstart"],
                     named.get("_textend") or max(a for a, _, k in self.syms if k in "tT"))

    def at(self, addr):
        """the symbol an address falls in, and how far into it"""
        i = bisect.bisect_right(self.addrs, addr) - 1
        if i < 0:
            return None
        base, name, _ = self.syms[i]
        return name if addr == base else f"{name}+{addr - base:#x}"


def main(argv):
    n, elf, path = 1, None, None
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "-n" and args:
            n = int(args.pop(0))
        elif a == "--elf" and args:
            elf = Path(args.pop(0))
        elif a in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            path = Path(a)
    path = path or Path("/run/media") / getpass.getuser() / "IPOD/.rockbox/panic.txt"
    if not path.is_file():
        die(f"{path}: no such file")
    found = entries(path.read_text(errors="replace"))
    if not 1 <= n <= len(found):
        die(f"{path}: {len(found)} entries, no entry {n} from the end")
    entry = found[-n]

    if not elf:
        build = re.search(r"\*(?:STALL|PANIC)\* \(([^)]+)\)", "\n".join(entry))
        if not build:
            die("the entry names no build; give its symbols with --elf")
        elf = CACHE / f"{build.group(1)}.elf"
    if not elf.is_file():
        die(f"{elf}: the symbols of this build were not kept")
    syms = Symbols(elf)

    for line in entry:
        print(line)
        for m in re.finditer(r"\b[0-9a-f]{8}\b", line):
            a = int(m.group(), 16)
            if syms.text[0] <= a < syms.text[1]:
                print(f"    {a:08x}  {syms.at(a)}")
            elif m.start() and line[m.start() - 1] == "@":
                print(f"    @{a:08x} {syms.at(a)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
