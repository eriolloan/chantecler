# AGENTS.md

Chantecler: a Rockbox fork for the iPod 6G (Classic), whose disk is an SD
card. Working branch: `fork-main`; remote `origin` is
`github.com/eriolloan/chantecler` (upstream Rockbox is `upstream`).
The interface is a custom shell, the modules under `apps/shell/`.

## Project documents
- `tools/ipod6g/ARCHITECTURE.md`: how the interface lives in Rockbox,
  the execution model, the loop, the map of the modules, the state,
  builds, measurement. Read it before touching `apps/shell/`.
- `tools/ipod6g/MODULES.md`: generated, never edited. Each module's
  role, size and exports, who uses whom, and the file and line of
  every function the documents name.
- `tools/ipod6g/DECISIONS.md`: the rules that still constrain the
  code, one entry each. Changing one means changing the code with it.
- `tools/ipod6g/BACKLOG.md`: what is left to do.
- `tools/ipod6g/FINDINGS.md`: what a simplification probe found and
  nobody has cut yet, one entry each. A corrected entry leaves the
  file with the commit that corrects it.
- `tools/ipod6g/CHANGES.md`: the change log, one entry per change.
- `tools/ipod6g/DESIGN.md`, `tools/ipod6g/NOTES.md`: interface decisions
  and measurements.
- `tools/ipod6g/AUDIT.md`: the 27/12 audit, before `shell.c` was split.
- `tools/ipod6g/AUDIT2.md`: the 28/12 audit, after it: what the
  interface made unreachable in the core, `rb->` or direct calls, what
  is left to extract from `shell.c`; its §7 is the work order.

## Language
- UI labels, commit subjects and code comments are in English.
- BACKLOG.md and CHANGES.md are written in French; keep them that way.
- The user's reports from the device are ground truth. Keep apart what was
  measured, what is inferred, and what was not checked.

## Builds
Everything builds on the host; no container is involved. SDL comes from
Homebrew (`sdl2-config`), the ARM toolchain from `~/rbdev`.

Simulator:

    cd build-sim && make -j8 2>&1 | grep -E "error|warning:" | head
    make install >/dev/null 2>&1; echo SIM=$?

iPod:

    cd build-ipod6g && export PATH=$HOME/rbdev/bin:$PATH
    make -j8 2>&1 | grep -E "error|warning:" | head
    make install >/dev/null 2>&1; make zip >/dev/null 2>&1; echo IPOD=$?

The two build directories were configured when `ccache` and `SDL2-devel`
were still installed, and their `Makefile`s were fixed by hand: no
`ccache`, Homebrew's SDL2 headers and libraries. A fresh
`tools/configure` gets both right on its own (it looks `ccache` up in the
PATH and asks `sdl2-config`), so re-configuring is the simpler cure if a
build directory ever goes stale.

A clean build prints neither `error` nor `warning:`. Run `git diff --check`
afterwards.

## The gate
`tools/ipod6g/check.sh` runs everything this computer can judge and
gives one verdict: `CHECK OK`, or the steps that failed, each with its
log under `/tmp/check/`. Run it before every commit.

    tools/ipod6g/check.sh                # every step
    tools/ipod6g/check.sh sim device tests deps docs diff   # no scenarios

- `sim`, `device`: both builds, no error, no warning.
- `tests`: the host tests. `scenarios`: every scenario, pixel for pixel
  (minutes; leave it out only when no screen can have changed).
- `deps`: the module graph against `deps.base` (below).
- `docs`: `MODULES.md` written again from the code, then every name
  the documents point at checked against it (`docsync.py`, below).
- `diff`: `git diff --check`, and no `/* DIAG */` probe left.

It does not judge timing or the disk: those stay the device's.

### The module graph
`tools/ipod6g/deps.py` prints, from the device's objects, what each
module under `apps/shell/` exports and which modules it uses;
`deps.py why A B` lists the symbols of B that A uses. `deps.py check`
fails when:

- an export has no user outside its file: make it `static` (if the
  compiler then calls it unused, delete it). A function starts `static`
  and is exported when a second file, or a host test, needs it.
- there is a new export, or a new dependency that closes a cycle: undo
  it, or `deps.py bless` and say why in the commit.
- anything else moved (an export or a dependency gone, a new dependency
  on no cycle): `deps.py bless`, in the same commit.

### What a cut would drop
The device build has one section per function, and the linker drops
what nothing reaches: core code leaves the firmware when its last
reference is cut, not when its file is. `tools/ipod6g/reach.py` redoes
that collection on the device build's objects and says what a cut
would drop, before it is made.

- `reach.py`: the firmware as linked.
- `reach.py why SYM`: the chain of references that keeps a symbol in.
  Cut the reference under `HAVE_SHELL`; the linker does the rest.
- `reach.py without SYM...`: what would leave, by source file, once
  nothing named these symbols. Run it before cutting and quote its
  figures in the commit.
- `reach.py dead`: the files the linker keeps nothing of. One leaves
  `SOURCES` only if the simulator still links without it: that build
  drops nothing, so a dead file another dead function names stays.
- Its graph must reach exactly the sections the linker kept; it says
  so on every run, or says how far off it is. A figure from a run that
  does not say so is not one.

### The documents follow the code
`tools/ipod6g/docsync.py` does it, and `check.sh docs` runs it.

- **What moves by itself**: `MODULES.md`. A function that changed
  line or file, a module's size, exports or users: rewritten at the
  next run, which says how many lines changed. Commit it with the
  code that moved it; never edit it, never resolve a conflict in it
  by hand (run `docsync.py` again).
- **A module's role** in that table is the first sentence of the
  comment at the top of its header (of its `.c` when it has none).
  That comment is the module's contract: change it there.
- **What fails**, with the document's line, in the documents that
  describe the code as it is (this one, ARCHITECTURE, DECISIONS,
  DESIGN, NOTES). Between backticks: a name written with parentheses
  that is no function or macro of the sources; a struct they do not
  define; an identifier with an underscore that is no word of theirs;
  a file that is not in the repository; and a line number written by
  hand. So: name a function with its parentheses and it is tracked;
  rename or delete one and the gate names every line to fix.
- The journals (CHANGES, BACKLOG, AUDIT) say things as they were on
  their day: only their links are held.
- `docsync.py check` writes nothing and fails on a stale `MODULES.md`.

## Headless simulator
`tools/ipod6g/sim.sh` runs the simulator on SDL's `offscreen` driver and
drives it through its control fifo (`--ctrl`, see
`firmware/target/hosted/sdl/ctrl-sdl.c`). There is no X server, no window,
and nothing ever shows on the desktop.

    . tools/ipod6g/sim.sh
    simr                    # (re)start, ~8 s
    k Down Down Return      # key presses
    hold Return 1.2         # long press (context menu)
    shot name               # /tmp/shots/name.png
    burst name 10 0.3       # 10 frames in one strip, for a transition
    simq                    # always quit when done

- Keys: `Escape` = MENU, `Return` = SELECT, `space` = PLAY,
  `Up`/`Down` = wheel, `Left`/`Right` = previous/next.
- The simulator may resume playback at boot and land on Now Playing: take
  a shot before sending a blind key sequence.
- Wait ~1 s after navigating before `shot`; transitions last a few hundred
  ms.
- To assemble shots: `magick a.png b.png +append row.png`, then `-append`
  to stack rows.
- Commands reach the simulator in the order they are written, `delay`
  included, so a dump never races the keys before it. A key name is SDL's
  own, an underscore standing for a space (`Keypad_0` dumps the screen).
- The simulator's log is `/tmp/sim.log`; each command carried out is
  echoed there as `ctrl: <line>`.
- Raw dumps (`simdisk/dump*.bmp`) are named to the second and have spaces
  in their names: take one out before asking for the next (`burst` does),
  and use a glob or `find -print0`.
- Before a test that changes the database or the playlists, back up
  `build-sim/simdisk/.rockbox/` and restore it afterwards.

## Host tests
`tools/ipod6g/tests/run.sh` builds the shell's pure logic natively and
runs it on the computer, in seconds, with no simulator window and no
device. A file under test is compiled from its real source, against the
real headers, with the simulator's own flags (read from `build-sim`, so
they are never written down twice); `fake.c` defines under it the core
functions it calls, answered by the host or by what the test says, and
stands in for the shell symbols the test does not exercise. A core
function a file calls and `fake.c` does not define fails the link:
add it there, even when no case runs that path.

- Files are real files in a folder the test owns, because the code
  seeks, rewrites and renames them — that is where a bug loses a
  playlist, so it is not pretended.
- `t_NAME.c` declares what it compiles in a `uses:` line of its header
  comment; `run.sh NAME` runs one.
- Three levels of saying so: `CHECK`, `CHECK_INT`, `CHECK_STR`, each
  under a `CASE("what is claimed")`. Exit 0 all passed, 1 a failure,
  2 the harness could not build.
- What belongs here is logic whose result is a value: paths, names,
  counts, file bytes, comparisons. Anything that needs the screen
  belongs in a scenario; a duration, on the device.
- The queue the core holds, its database, the drive and the clock are
  what a test says they are (`fake.h`): tracks whose names are in RAM
  or cost a read, files the database knows, a copy of it in RAM or
  not, a drive up or down, a tick that only such a read moves. What the
  code does when the drive is slow or down, or the database's copy is
  out, is tested here: the simulator shows none of it, the device not
  on demand (`t_queue.c`).
- A new test must be shown to fail: break the line it covers, see the
  case go red, put it back. A test nobody has seen fail proves nothing.

## Scenarios
`tools/ipod6g/scenarios.sh run` plays every scenario under
`tools/ipod6g/scenarios/` on a pristine disk — an invented library
(`fixture.py`), a fresh install, the clock and battery pinned through the
fifo (`clock 10:08`, `batt 80`) — and compares each capture with its
blessed reference, pixel for pixel. Run it after any change that can
touch the screens; after a *wanted* change of look, re-bless
(`scenarios.sh bless NAME`) and say so in the commit.

- A scenario is one user-visible claim, its `steps` driven only through
  the fifo; growth is demand-driven: a new behavior or an escaped bug
  earns a scenario, nothing else does.
- The simulator does not see performance (no priorities, no disk waits):
  scenarios judge pixels; budgets (`verdict.sh`) judge device logs only.
- A scenario runs on a fresh install's settings. A `config.cfg` in its
  directory replaces them: `queue-disk` turns off the database's copy
  in RAM, which a fresh install keeps, as the device does. A `disk/`
  directory is laid over the fixture before the boot: `plgroup` brings
  its six-track playlist that way. `steps` may also judge what the
  interface wrote on that disk (a playlist's file), never a duration.
- `journal PREFIX PATTERN`, as a scenario's last step, plugs the host
  in and requires the frame log's line starting with PREFIX to match:
  for which path the code took where two paths draw the same screen.
  A count, never a duration.
- Never capture the home's cover mosaic (it keeps turning), a scrolling
  label, or host-dependent data (the Storage row): frame the shot
  (`shot name WxH+X+Y`) or capture at rest.

### Watching a transition in slow motion
The three transition clock computations are found with
`grep -n "tk_t0) / 1000" apps/shell/*.c`. Append `/ 12` (or `/ 36`)
right after `/ 1000` on each, tagged `/* DIAG */`, rebuild, then `burst`.
Remove every `/* DIAG */` probe before the iPod build and the commit
(`check.sh diff` refuses one left behind).

## Installing on the iPod
`tools/ipod6g/install.sh` waits for the iPod to be mounted, copies the zip
and the fonts, verifies the copy, then unmounts and ejects. Expected
output: `INSTALL_OK` then `EJECTED`. `--cold` also clears the cover cache.

Do not ask the user to plug in the iPod or to wait: chain the build and
the install, and let the script wait for the mount in the background with
a long timeout (an hour):

    ... iPod build ... && git diff --check && tools/ipod6g/install.sh 2>&1 | tail -3

The user plugs the iPod in whenever they like; the install starts on its
own and the iPod comes out ejected, ready to test. While it is mounted,
the device log is `/run/media/$USER/IPOD/.rockbox/frames.txt`.

## A panic or a freeze on the device
`/.rockbox/panic.txt` on the iPod holds what a session that ended
badly left: a panic's screen, or, when the interface answered nothing
for fifteen seconds, where every thread stood (`*STALL*`), written at
the next start, after MENU+SELECT too. Read it with the build's
symbols, which `install.sh` keeps:

    tools/ipod6g/stalls.py              # the last entry, addresses named
    tools/ipod6g/stalls.py -n 2         # the one before

A build is named by its commit and day: two builds of the same
uncommitted tree share a name, and the symbols kept are the last
one's. Before installing a second build of the day over one under
test, copy `build-ipod6g/rockbox.elf` aside and give it with `--elf`.

## Change cycle
1. New interface: Penpot mockup first (below).
2. Code, simulator, shots, then `tools/ipod6g/check.sh`.
3. iPod build, armed install.
4. Entry at the top of `## Corrections de plantages et de défauts du cœur`
   in CHANGES.md: `### Title`, then **Portée** / **Constat** / **Cause** /
   **Correction** / **Résultat** (and **Suite** for a follow-up). One
   blank line between entries. Résultat ends with
   « Appareil : à confirmer ».
5. Wait for the user to confirm on the device, then replace it with
   « Confirmé sur l'appareil le DD/MM : … ».
6. Commit only then. English subject in the form `shell: …`, bullet
   points in the body. Commit only your own files.

BACKLOG.md: strike the item through (`~~…~~` + « Corrigé le … »), then
« Confirmé sur l'appareil le … ».

## Simplification probes
No gate can say "this could be simpler": every one of them judges the
code against itself. `.agents/skills/chantecler-simplify/SKILL.md` is
the protocol that makes the comparison observable — the deletion
review, and the re-derivation of a module from its requirements by an
agent forbidden to read the code. Both are read-only passes: they
leave FINDINGS.md rows, BACKLOG items and DECISIONS entries, never a
change to the code.

`tools/ipod6g/hotspots.py` ranks the modules by churn × size, shows
beside it how entangled each one is (from `deps.base`), and carries the
ledger of what was probed and how stale that probe is. It is an
instrument, not a gate: `check.sh` does not run it.

    tools/ipod6g/hotspots.py                  # modules, worst first
    tools/ipod6g/hotspots.py coupled          # the most entangled first
    tools/ipod6g/hotspots.py since 2026-12-28 # fair to what came out of shell.c
    tools/ipod6g/hotspots.py tools/ipod6g     # the tooling, file by path

A probe finds; it does not cut. A cut made on a finding is its own
commit, with its net named first (the skill, « From a finding to a
cut »).

## Contributing (agents)
The hard rules; ARCHITECTURE.md explains each one.

- **Concurrency**: only the main loop reads the button queue. The
  covers thread decodes, wakes the disk, runs the launch body and
  the jobs DECISIONS.md, 44 lists — nothing else, and it never writes
  interface state. Nothing on the loop waits on the disk while
  `db_blocked()`; long walks run in budgeted slices (`stor_step`,
  `plf_step`), never to completion.
- **Core calls** are direct, by the function's name. `plugin.h`
  gathers most core headers; a file includes the one it lacks. Never
  through the plugin table: `apps/plugin.h` and `plugin.c` are
  upstream's, untouched. Fonts are set with `screen_helper_setfont()`,
  which resolves `FONT_UI`; the LCD driver's own setter does not.
- **Shared trunk files** (`keymap-ipod.c`, `settings_list.c`,
  `tagcache.c`…) serve other targets: keep diffs narrow,
  and list genuine core fixes under « Correctifs à proposer en
  amont » in BACKLOG.md rather than burying them.
- **Measurement**: counters are written from the logic they time;
  when moving code, move its counters with it, and never put a
  behavior gate inside measurement code.
- **Proof**: timing and disk behavior are proven on the device with
  `frames.txt` and `verdict.sh`; screens are proven with
  `scenarios.sh run`. The simulator shows neither priorities nor the
  disk.
- A decision worth keeping goes to DECISIONS.md in the same commit;
  a measurement or a lead goes to NOTES.md or BACKLOG.md.

## Interface preferences
- The screens' exit fade is intended: never remove it.
- Modal views (Add Tracks) enter and leave from the right, with the rows'
  staircase and the header's offset.
- Short English labels, cut with an ellipsis rather than overlapping.

## Penpot
Local instance: http://localhost:9001 (docker containers
`penpot-penpot-*`), mockup file, page "Page 1". Playlist boards are named
`PLn · …`.

- Its built-in MCP server is mounted with the user's token:
  `o2ctl mcp mount penpot --replace --url 'http://localhost:9001/mcp/stream?userToken=…'`.
- "No Penpot sessions are connected": the user must click MCP → Connect in
  the open file, with the tab in front. Check with
  `docker logs --tail 15 penpot-penpot-mcp-1`. Do not start a separate MCP
  server; it never gets a connection.
- `export_shape` returns the image inline in the terminal output; decode
  it (`\e_G…` or `\e]1337;File=` sequences) to get a PNG.
- The Java backend grows over time (several GB); restarting it with
  `docker restart penpot-penpot-backend-1` brings it back down, at the cost
  of reconnecting MCP.
