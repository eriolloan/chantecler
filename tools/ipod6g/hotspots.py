#!/usr/bin/env python3
"""Churn × size, and coupling — the queue for the simplification probes.

  hotspots.py             the modules, worst first (apps/shell/*.c + its header)
  hotspots.py coupled     the same, the most entangled first
  hotspots.py files       file by file (the deletion-review shortlist)
  hotspots.py since DATE  count only the commits after DATE
  hotspots.py ROOT...     another perimeter: tools/ipod6g, a single script

Where change frequency meets bulk is where accidental complexity gathers: a
big module nobody touches is settled, a small one touched every day is alive,
a big one touched every day is where a run of locally-reasonable diffs has
most likely compounded into a shape nobody chose. This ranks that. It is an
instrument, not a gate: it reads the repository, writes nothing, always
exits 0. check.sh does not run it.

Read `commits` before `score`. Nothing here is vendored — every file under
apps/shell was written by the fork — but a module extracted from shell.c on
28/12 carries only the history git saw as a rename: a module cut out by copy
starts its history at its extraction commit, so its churn is the debt it
took on since, not the debt it inherited. `lines` is the whole truth for
those; `since 2026-12-28` is how to compare them fairly with the rest.

Churn needs a history, and this tree's is days long: on 29/12 it was eight
days old, the big modules cut out of shell.c (input, art, scene, rows,
loaders) had two of them, and `since 2026-12-28` ranked the top of the table
much as their sizes do. Until the history says more, read the coupling
columns beside it: they describe the shape as it stands, whatever its age.
They come from deps.base, the graph as last blessed (`deps.py`), so they
need no build:
  uses     the modules this one takes a symbol from
  used     the modules that take one from it
  mutual   those that are both — each one a cycle of two
  exports  the symbols it offers
`coupled` sorts by mutual, then by uses + used, then by lines. `test` says
whether tools/ipod6g/tests holds a t_MODULE.c: a cut in a module without
one is proved on the device or by a scenario, not on the host.

The ranking feeds the skill `.agents/skills/chantecler-simplify` (probe A,
the deletion review; probe B, the blind re-derivation). PROBED below is the
coverage ledger: the commit that recorded a module's probe, `-` when it was
never probed. Writing that line is part of the probe, like the FINDINGS rows
it leaves; an unrecorded probe is run again for nothing. `stale` is what the
sha is worth — the lines moved since it, as a percentage of the module's
current size. A probe expires by churn, not by date: a module that has moved
its own size since its probe was never probed as it stands now.

AUDIT.md (27/12) and AUDIT2.md (28/12) are not probes in this sense: they
read the whole tree for one question each, and neither re-derived a module
from its requirements. They seed nothing here.

What this cannot see, and what it costs: the perimeter is apps/shell unless
roots are given. The fork's own tooling (tools/ipod6g: Python, shell, the
host tests, the scenarios' steps) is ranked only when asked for —
`hotspots.py tools/ipod6g` — and then file by path, without coupling: no
graph is kept for it. The fork's edits to the core under HAVE_SHELL are
never ranked at all: they sit in the upstream's files, whose size and
history are not the fork's. Probing one of those is a deliberate choice,
never a suggestion.
"""
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
ROOTS = ["apps/shell"]
KEEP = {".c", ".h", ".py", ".sh"}
BASE = HERE / "deps.base"
TESTS = HERE / "tests"

# module -> the commit that recorded its probe (`git show` it for the report;
# the account of the day is that probe's CHANGES.md or BACKLOG.md entry).
PROBED = {"playlists": "8fcdd040", "input": "527e36c3", "art": "5f65d2d6",
          "shell": "527e36c3"}


def git(*args):
    return subprocess.run(["git", "-C", str(ROOT), *args], check=True,
                          capture_output=True, text=True).stdout


def churn(path, since):
    """{commit that touched `path`: lines it added and removed there}, renames
    followed. Per commit, not summed: the window of a probe is then a subset
    of these keys, and staleness costs no second walk of the history."""
    args = ["log", "--follow", "--numstat", "--format=@%H"]
    if since:
        args.append(f"--since={since}")
    out, sha = {}, ""
    for line in git(*args, "--", path).splitlines():
        if line.startswith("@"):
            sha = line[1:]
        elif line.strip():
            added, removed, _ = line.split("\t", 2)
            if added != "-":
                out[sha] = out.get(sha, 0) + int(added) + int(removed)
            else:
                out.setdefault(sha, 0)
    return out


def module(path):
    """art.c and art.h are one module; shell_internal.h belongs to shell.
    Outside the interface a file is itself, by its path: two scripts of one
    name in two folders are not one module."""
    p = Path(path)
    if p.parent.as_posix() == ROOTS[0]:
        return re.sub(r"_internal$", "", p.stem)
    return p.with_suffix("").as_posix()


def source(path):
    """a file the fork wrote as code: by its suffix, or a text file without
    one (a scenario's `steps`)"""
    p = ROOT / path
    if not p.is_file():
        return False
    return p.suffix in KEEP or (not p.suffix and b"\0" not in p.read_bytes())


def lines(path):
    blob = (ROOT / path).read_bytes()
    return blob.count(b"\n") + (0 if blob.endswith(b"\n") else 1)


def coupling():
    """{module: (uses, used, mutual, exports)} from deps.base"""
    uses, used, exports = {}, {}, {}
    for line in BASE.read_text().splitlines():
        f = line.split()
        if f[:1] == ["edge"]:
            uses.setdefault(f[1], set()).add(f[2])
            used.setdefault(f[2], set()).add(f[1])
        elif f[:1] == ["export"]:
            exports[f[1]] = exports.get(f[1], 0) + 1
    return {m: (len(uses.get(m, ())), len(used.get(m, ())),
                len(uses.get(m, set()) & used.get(m, set())), exports.get(m, 0))
            for m in set(uses) | set(used) | set(exports)}


def main():
    argv, by_file, by_coupling, since, roots = sys.argv[1:], False, False, None, []
    while argv:
        arg = argv.pop(0)
        if arg == "files":
            by_file = True
        elif arg == "coupled":
            by_coupling = True
        elif arg == "since" and argv:
            since = argv.pop(0)
        elif arg.startswith("-") or arg in ("since",):
            sys.exit(__doc__)
        else:
            roots.append(arg)
    roots = roots or ROOTS

    files = [f for f in git("ls-files", "--", *roots).splitlines() if source(f)]
    if not files:
        sys.exit(f"no source under {' '.join(roots)}")
    knots = {} if by_file else coupling()

    size, commits = {}, {}
    with ThreadPoolExecutor() as pool:       # one `git log --follow` per file
        walked = list(pool.map(lambda f: churn(f, since), files))
    for f, history in zip(files, walked):
        key = f if by_file else module(f)
        size[key] = size.get(key, 0) + lines(f)
        for sha, moved in history.items():
            commits.setdefault(key, {})
            commits[key][sha] = commits[key].get(sha, 0) + moved

    rows = []
    for key, per_sha in commits.items():
        stale = "-"
        if key in PROBED:
            window = set(git("rev-list", "HEAD", f"^{PROBED[key]}").split())
            moved = sum(d for sha, d in per_sha.items() if sha in window)
            stale = f"{round(100 * moved / size[key])}%"
        test = "yes" if (TESTS / f"t_{key}.c").is_file() else "-"
        rows.append((len(per_sha) * size[key], len(per_sha), size[key],
                     sum(per_sha.values()), knots.get(key), test,
                     PROBED.get(key, "-"), stale, key))
    if by_coupling:
        rows.sort(key=lambda r: ((r[4] or (0, 0, 0, 0))[2],
                                 sum((r[4] or (0, 0))[:2]), r[2]), reverse=True)
    else:
        rows.sort(key=lambda r: r[:3], reverse=True)

    window = f" since {since}" if since else " (every commit)"
    order = "mutual, then uses + used, then lines" if by_coupling else "score"
    print(f"hotspots{window} — score = commits × current lines; by {order}\n")
    print(f"{'score':>8}  {'commits':>7}  {'lines':>6}  {'±lines':>7}  "
          f"{'uses':>4}  {'used':>4}  {'mutual':>6}  {'exports':>7}  {'test':>4}  "
          f"{'probe':>8}  {'stale':>5}  {'file' if by_file else 'module'}")
    for score, n, size_, moved, knot, test, probe, stale, key in rows:
        uses, used, mutual, exports = knot or ("-",) * 4
        print(f"{score:>8}  {n:>7}  {size_:>6}  {moved:>7}  "
              f"{uses:>4}  {used:>4}  {mutual:>6}  {exports:>7}  {test:>4}  "
              f"{probe:>8}  {stale:>5}  {key}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
