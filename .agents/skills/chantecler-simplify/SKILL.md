---
name: chantecler-simplify
description: >
  The two counterfactual probes against accidental complexity in the Chantecler fork:
  the deletion review (probe A) and the blind re-derivation (probe B). Apply this skill
  when asked to simplify a module, audit the interface for over-complexity, run a
  deletion or dead-code pass, re-derive a design from its requirements, find what to
  remove, or read `tools/ipod6g/hotspots.py`. Triggers: "simplifier", "revue de
  simplification", "re-dérivation", "complexité accidentelle", "code mort", "hotspots",
  /simplify, /rederive. Also due unprompted: after a closed wave of BACKLOG items, one
  probe on the top module hotspots.py shows unprobed or staled by churn.
---

# The simplification probes

Every gate in this tree is **behavioral or structural**: the two builds, the host
tests, the scenarios' pixels, `deps.py`, `docsync.py`, the device's budgets. Each
judges the code against itself. "This could be simpler" compares the code to one
that does not exist, so no gate can ever turn red on it. These two probes make that
comparison observable. Both are read-first; neither changes code during the pass.

**Cadence.** After a closed wave (AUDIT2 §7, or a batch of BACKLOG items), run one
probe on the top module not probed recently. Record it: the `PROBED` line in
`hotspots.py`, the rows in `FINDINGS.md`, and the account of the day in CHANGES.md
or BACKLOG.md. "Probed `playlists` at `<sha>`, nothing found" is a result, not a
failure — it is how a module earns the right to be called load-bearing.

## Choosing the target

    tools/ipod6g/hotspots.py                  # modules, worst first
    tools/ipod6g/hotspots.py coupled          # the most entangled first
    tools/ipod6g/hotspots.py since 2026-12-28 # fair to the modules cut out of shell.c
    tools/ipod6g/hotspots.py files            # file by file
    tools/ipod6g/hotspots.py tools/ipod6g     # another perimeter, file by path

Read `commits` before `score`, and read both windows: a module extracted from
`shell.c` by copy carries no history before its extraction, so the full window
flatters it and `shell` itself eats the top row.

**Churn is a weak witness here, and will be for a while.** The tree was eight
days old on 29/12 and its biggest modules two: `since 2026-12-28` orders the top
of the table much as size does. Read `uses`, `used`, `mutual` and `exports`
beside it — the graph `deps.py` blessed, which describes the shape as it stands
whatever its age. A module that is high on **both** orderings is the target; one
that is only big is settled until its churn says otherwise; one that is only
entangled (`npdraw`, `launch` on 29/12) is a question for probe B, whose pack
states what the module is for and so what it has no reason to know. `mutual`
counts cycles of two: each is a pair that cannot be read, tested or cut apart.

Prefer a module whose recorded
rationale is thin against its size — no DECISIONS entry, no scenario, a one-line
role in its header — because thin record on a fat, churning module is where path
debris hides. `probe` is the sha that recorded the last probe, `stale` the lines
moved since, as a percentage of the module's size: **a probe expires by churn, not
by date.** A module that has moved its own size since its probe was never probed as
it stands now.

AUDIT.md (27/12) and AUDIT2.md (28/12) are not probes: each read the whole tree for
one question (what the interface made unreachable, what is left in `shell.c`), and
neither re-derived a module from its requirements. AUDIT2 §7's five waves closed on
28/12, so they exclude nothing any more. What does exclude a module is a BACKLOG
item that already schedules its reshaping: probe what is unknown, not what is
planned — and never a module a freeze is being instructed in that day: the probe
would describe code already replaced.

**One module a probe, never the tree.** The two audits were the passes over the
whole; a blind designer needs a pack that fits a page, which is a module. The one
exception is a sweep of probe A's classes 1 and 2 alone (dead data, write-only
state): those species are found by `grep` across the tree, and the counters of
`stats.c` are their natural habitat.

**The instrument's blind spot.** The default perimeter is `apps/shell`. The
tooling is ranked only when asked for (`hotspots.py tools/ipod6g`: the scripts,
the host tests, the scenarios' `steps`), file by path and without coupling, since
no graph is kept for it. Never ranked at all: the fork's edits to the core under
`HAVE_SHELL`, which sit in the upstream's files, and the data shipped beside the
firmware (themes, fonts, the `.lng`). Probing one of those is a deliberate choice,
never a suggestion of the table.

## Probe A — the deletion review

**Charter: the only permitted outputs are deletions, merges and de-generalizations,
each backed by evidence.** No additions, no rewrite in place, no "while we are
here". What this tree already gates, and what it leaves for the probe:

- An export nobody uses outside its file is `deps.py check`'s job, and the compiler
  names an unused `static`. **Class-1 dead code at the module level is gated: do
  not look for it.** What no gate sees is dead *data* and dead *reachable* code —
  a struct field, a setting, an array, a branch of a state machine nothing can
  select, a core function only the interface still names.
- `reach.py why SYM` gives the chain of references that keeps a symbol in the
  firmware, `reach.py without SYM...` what a cut would drop, by file, in bytes.
  **Quote its figures**: a deletion in this fork is measured in what leaves the
  firmware, not in lines removed.
- `deps.py why A B` names the symbols of B that A uses — the instrument for
  single-caller indirection and for a dependency that exists for one symbol.
- `grep` stays necessary beside both: a name reached through a table of callbacks,
  a settings entry, or a string is invisible to the linker's view of a `static`.

Candidates, in rising order of judgment:

1. **Dead data and unreachable branches** — a field written and never read to
   decide anything; a mode of an enum no path sets; a setting the interface never
   consults. Say how you verified, and name both instruments you used.
2. **Write-only state** — a counter kept and only ever displayed, a cached value
   recomputed anyway at the point of use.
3. **Single-caller indirection** — a function, or a whole dependency, whose only
   caller would be clearer inlined. `deps.py why` says it in one line.
4. **Speculative generality** — a parameter, a flag or a geometry field never
   varied in the tree: every call site passes the same literal.
5. **Defensive code against a state that cannot occur** — before calling a state
   impossible, search CHANGES.md for the crash that put the guard there. On this
   target, resolve "can this happen" from the **device**, never from the simulator:
   the simulator has no disk wait, no priorities, no spin-up, and `fake.c` answers
   what a test says. A guard against a slow or absent drive defends a routine
   state.
6. **Half-conventions** — two ways to do one thing (the drivers that name a track
   row from the database, of which one alone looks whether the copy is in RAM;
   two ways to build a column's rows; a constant defined in a header and again in
   its own `.c`). Propose the survivor and the cost of the migration. The
   redites of AUDIT2 §5 are known: name their anchors and sizes, do not rediscover
   them.

**A defect met on the way is recorded, never fixed and never dropped.** Class 5
read backwards — a guard a written rule demands, missing on one path — is not a
deletion, and the charter gives the review no standing to patch it. It takes a
FINDINGS row of class « défaut », with the path that reaches the state and what
it costs the user; its fix is somebody's commit, with its own proof.

**Reachability is not correctness.** Proving a fallback unreachable says nothing
about whether the live terms beside it are right. When the review opens a chain of
fallbacks, hand its live terms to probe B instead of closing the expression there:
the requirement pack can state a property the deletion review has no standing to
state, and a stated property is falsifiable against the code as it stands.

**A name with no caller is a question, not a verdict.** In this tree the species is
an export that only the host tests use: `fake.c` and the `uses:` line make a symbol
look alive. When every caller you find is a test, you have found no caller — and
the answer may still be "unwired affordance", not "debris". Ask what the module's
role sentence and DESIGN.md say it is for before proposing the cut.

**A guarantee held by an accident dies in the next refactor.** When a comment or a
document claims a safety property ("the walk never blocks here", "this screen is
never drawn before the list is ready"), find the mechanism that enforces it today.
If the mechanism is incidental, that is a finding, and it belongs in DECISIONS.md.

## Probe B — the blind re-derivation

0. **Expect a thin pack, and say so.** This tree has no document per module: a
   module's contract is one sentence in its header, three modules of thirty-one
   have a host test, and fifteen scenarios cover the screens. A designer handed that
   will assume much, and on a module nobody wrote about the first yield of probe B
   is DECISIONS entries and header sentences, not deletions. That is the probe
   working. It is also why step 4 comes before step 3.
1. **Assemble the requirement pack, without the implementation.** What the module
   must do, never how it does it: the first sentence of its header (its contract),
   the DESIGN.md rules that bear on it, the DECISIONS.md entries that constrain it,
   the claims of its scenarios (`tools/ipod6g/scenarios/*/steps`), the user-visible
   behavior its CHANGES.md entries promise, and the device's constraints
   (`ARCHITECTURE.md`: the loop, the budgets, the memory, the disk). Add what was
   already refuted, so the designer does not re-propose it.
2. **Spawn a fresh agent with the pack alone** (pass it as a `local://` file).
   Forbid it to read `apps/shell`, `MODULES.md` and the audits. Ask for: what it
   had to assume, the module's state, its public surface, the data flow, where the
   work is cut against the frame, and **the properties worth stating** — each one
   falsifiable against any implementation, the current one included. 100 lines at
   most, no code. The properties are what the integrator checks the code against
   first: a property the code breaks is a defect, one it holds by accident is a
   DECISIONS entry.
3. **Diff the two designs yourself**, you are the only one who has seen both.
   Classify every delta:
   - **The fresh design is naive** — the existing complexity is load-bearing. Name
     the evidence: a DECISIONS entry, a CHANGES measurement, a device log. **If no
     record exists, that is the finding** — the rationale lives in nobody's head.
     Write the DECISIONS entry now. This branch is where decisions come from.
   - **The existing shape is debris** — a real simplification. A FINDINGS row,
     then a BACKLOG item if it takes more than one commit.
4. **Read the designer's assumptions before its design.** What it had to assume is
   an index of what nobody wrote down: on this target, the assumptions are about
   the loop (what may block, what runs per frame), the database (in RAM or on the
   disk), and the drive (spun down, absent). An assumption that is false is a
   finding against the documents, not against the designer.
5. **The yield is the delta and its routed records, never a rewrite.** A rewrite,
   if it is warranted, becomes a BACKLOG item with the delta as its evidence.

## From a finding to a cut

A probe proves a cut is *possible*; it proves nothing about its safety. The cut is
its own commit, later, under AGENTS.md's rules, and its net is named before the
first line moves:

- **The module has a host test** (`test` column: `marks`, `playlists`, `queue` on
  29/12): the test that would catch the cut going wrong exists or is written
  first, and seen failing on a deliberate fault.
- **A scenario crosses the code**: it runs before and after, pixels identical. A
  screen without a scenario (home, Now Playing, the making of a playlist on 29/12)
  gets one before the cut, not after.
- **Drawing code with neither**: a throwaway probe in the simulator that draws
  with the old code and the new and compares the buffers, seen failing on a
  deliberate fault, then removed. That is how `hg_tile_cover()` and
  `hg_flip_cover()` were replaced on 29/12.
- **Anything that waits on the disk, the database or a priority**: the device, and
  its log. The simulator cannot answer.
- **Always**: `reach.py without` before, for the bytes; `check.sh` after.

A finding whose cut has no net yet is still a finding. Its row says so under
« Risque », and the BACKLOG item that carries it begins with the net.

## Routing

- A finding goes in `tools/ipod6g/FINDINGS.md`, anchored by `symbol()` — never
  `file.c:123`, which `docsync.py` refuses and which is stale tomorrow.
- An actionable removal of more than one commit: a BACKLOG.md item (French) that
  names its row.
- A rule the probe had to discover: a DECISIONS.md entry, in the same commit.
- Nothing else. No scratch report, no second ledger.

## Gates before yielding

- Zero code change from the probe itself. Take `git status --short` **before** the
  pass and compare after: another session may be editing the same tree, and a
  reviewer agent that sees a file move under it must be able to say it was not
  its own doing.
- `tools/ipod6g/check.sh docs diff` — FINDINGS.md is a living document, so every
  name a row writes is checked against the sources.
- The `PROBED` line in `hotspots.py` and the account of the day in CHANGES.md or
  BACKLOG.md: an unrecorded probe is run again for nothing.

## The trial pass on `playlists` (29/12)

Three agents: probe A split by class (1, 2, 5 — 3, 4, 6), and one blind designer;
the integration came a session later, from the reports alone. Seventeen rows in
FINDINGS.md, the account in BACKLOG.md. What it taught about the protocol, which
is why it is kept here:

- **The best finds of the deletion review were not deletions.** Four of its
  eleven class-1-2-5 findings were reported as defects: a search adopted while
  already open, a failed read taken for a newline, a file's close never tested
  before « saved », a field left uninitialized and saved by an ordering. Hence
  the rule above.
- **The integrator verifies, and the verification moves things.** The finding
  rated worst (P1) kept its fact and lost its consequence: read against the
  code, it harmed nothing. Checking it found the defect next to it, which no
  agent had reported. A confidence under 0.8 is a request to read the code.
- **The worst defect came from a property, not from a review.** « After an
  interruption the file is the old one or the new one » took minutes to check
  and was false: the old file is removed before the new one takes its name.
  Neither half of probe A, reading the same lines, had seen it.
- **Reports must outlive the session that asked for them.** `agent://` stopped
  answering once the spawning session moved on; the reports were read from its
  directory on disk. Have each agent's report written to a `local://` file.
- **About twenty candidates were refuted with their evidence**, and a refutation
  is a result: write it, or the next probe pays for it again.
- **Two reviewers split by class find the same thing twice** (three constants
  defined in the header and again in the `.c`). The integrator merges; the split
  is still worth it, each half read the file for a different question.
- **Findings interact.** One cut deleted a dependency that another kept alive
  under another name. A row names the rows it depends on.
- **A parameter only a test varies is an untested affordance, not generality** —
  the sibling of « a name with no caller is a question ».
- **The designer's properties are the part to check the code against**: of
  fifteen, three were broken, two broken by choice, one held in part. Its
  design was not taken up; its twenty-three assumptions are the index of what
  the pack did not say.

## The three probes B on `input`, `art`, `shell` (29/12)

Nine agents, three per module — one writes the pack, one designs from it,
one confronts the design with the code — and the integrator. Twenty rows in
FINDINGS.md, twelve DECISIONS entries, the account in BACKLOG.md. What it
added to the protocol:

- **The pack can be written by an agent that never opens the code**, from
  the documents and the sentences of the module's header quoted in its task.
  Ask it for a second file: where each line comes from, what it believes and
  found no document for, and where two documents disagree. That file is
  yield: four false sentences left the living documents that day.
- **A third role, the confrontation.** A reviewer reads design, pack and code
  and answers every assumption and every property — holds and by what
  mechanism, holds by accident, broken by choice with its record, broken and
  unrecorded — anchored on symbols, with a confidence. Hand it the questions
  the integrator already has. « Holds by accident » is where the DECISIONS
  entries came from.
- **A defect read is a hypothesis; the simulator makes it a fact without
  touching the code.** Four were replayed through the fifo on the scenarios'
  disk before their row was written, and the keys pressed are the first
  draft of the scenario that will guard the fix. A row says « vu au
  simulateur » or « lu ».
- **The integrator's reading still moves things.** Of the claims rated under
  0.8, three were refuted (their reason is in the account); one rated 0.9
  was the worst defect of the pass.
- **The designer's assumptions found what its properties did not**: « every
  button acts on release » led to the latch that leaks, « a tail no screen
  owns » to the two buttons dead outside Now Playing.
- **Two designers who never met and place the same thing elsewhere** (the
  previous queue, by the kernel's and by the press handler's) are a stronger
  witness than one.
- **A kernel is probed for what it must not hold.** Its loop cannot be
  re-derived blind without the pack giving the loop away: state the
  obligations of a pass without their order, and read the answer's « NOT
  held » list first.

## Probe A on `art` (30/12)

Two agents split by class (1, 2, 5 — 3, 4, 6), then the integrator, who
read the module whole while they worked. Four defects and nine removals in
FINDINGS.md, two DECISIONS entries and one made precise, the account in
BACKLOG.md. What it added:

- **Read the module yourself while the agents run.** The integrator had the
  defect of the second opening (`art_open()` after USB) before either
  report came in, and could tell a report's reading from its own.
- **The defect its author rated highest was false**, and one read refuted
  it: a ceiling quoted from the core that this target does not compile.
  A claim that rests on a constant of the core is checked against the
  build's own configuration before it is written.
- **The device's last logs, kept on the host, rate a defect's distance.**
  « At the index's ceiling » and « while the filling is unfinished » each
  had their figure in a `frames.txt` already read for something else.
- **A defect replayed needs its state made first.** The fixture had no
  album without a cover: the probe's steps stopped the simulator, removed
  the image and the cache, and started it again. Those lines go in the
  row; they are the scenario's draft.
- **Ask the guards' half for class 5 read backwards by name**: a guard
  written on one path and missing on its neighbour is what it found most.
- **No removal dropped a whole symbol.** `reach.py without` then has a
  figure only for what changes object; say so rather than quote a size.

## Anti-patterns

- Handing the designer the code, the module list or the audits: the counterfactual
  collapses to the status quo.
- Letting the deletion review propose a feature, a rename or a redesign.
- Rewriting during the probe because the diff looks small.
- Choosing the target by `score` alone, or on the full history window, or without
  reading the coupling columns while the history is this short.
- Cutting on a finding without naming its net first.
- Fixing a defect inside the pass because it is one line.
- Calling code dead without `grep` beside the linker's view, or without asking
  whether the only callers are tests.
- A probe that lists deletions and writes no missing DECISIONS entry did half
  its work.
