# Decisions

The choices that still constrain the code, one entry each: the rule,
then why. History and measurements live in CHANGES.md (French);
interface rules in DESIGN.md. Changing a rule here means changing the
code that relies on it — say so in the commit.

- [Place in Rockbox](#place-in-rockbox)
- [Input](#input)
- [Rendering and performance](#rendering-and-performance)
- [Audio](#audio)
- [Database and files](#database-and-files)
- [Measurement and tooling](#measurement-and-tooling)
- [Defaults changed](#defaults-changed)

## Place in Rockbox

1. **The interface lives in the core under `HAVE_SHELL`** and replaces
   the root menu, the System screen and the WPS. A plugin cannot own
   the whole lifecycle (boot, USB, shutdown); the core can. It calls
   the core by name, as any core file does: the plugin table is a
   loader's artefact, not its interface, and with direct calls the
   linker sees what the interface uses.
2. **Legal text stays off the firmware.** Licences are read from
   `.rockbox/docs/` at run time; the GPL attribution to Rockbox must
   never be removed by the fork's renaming.
3. **The fork leaves Rockbox where the interface is, and nowhere
   else.** Other targets are left behind: no `HAVE_SHELL` guard
   campaign. Under `apps/` the code is the fork's to reshape — the
   interface no longer bends to stay close to upstream. `firmware/`
   and the codecs (`lib/rbcodec`) stay mergeable: upstream keeps
   fixing drivers and decoders, and those fixes must still apply.
   Core code the interface has made unreachable **leaves the
   firmware, not the tree**: a deleted file conflicts at every
   upstream merge. The reference that held it is cut under
   `HAVE_SHELL`, and the linker drops what nothing reaches any more
   (one section per function); a file leaves `SOURCES` once neither
   build needs it. No plugin is built (`tools/configure`): nothing can
   launch one.

## Input

4. **The wheel posts the real detent count.** Collapsing turns into
   one event made fast scrolling feel dead; every detent reaches
   `handle()`.
5. **Unplugging the headphones always pauses.** The setting is gone;
   resuming by accident in a pocket is worse than pressing play again.
6. **« Pause After » replaces single mode**, and it does not persist:
   a sleep-timer-like intent, not a mode to forget on.

## Rendering and performance

7. **The CPU sleeps while a frame is sent**; the LCD DMA finishes
   without it.
8. **Double buffer: the next frame is prepared during the send.**
9. **The CPU is boosted during animations** and only then; an idle
   interface must not hold the boost.
10. **Covers are decoded only while the screen is still**, on the
    covers thread; a decode under a transition steals its frames.
11. **The launch's heavy half runs on the covers thread**, so the
    loop keeps drawing while the disk wakes.
12. **The playback scroller is cadenced by the display**, not by a
    timer of its own.
13. **The interface runs below the codec's priority** and the DSP
    yields every 3 ms; sound over smoothness.
14. **Low-latency mode must not starve the interface**; it is enabled
    only while the effects panel shows.

## Audio

15. **Audio decoding never blocks the interface**; buffering happens
    on the codec's side of the fence.
16. **The CS42L55's mute is a real mute** (trunk fix), and the volume
    range reaches −80 dB.

## Database and files

17. **Covers are stored by album and artist**, not by file: one
    cover per album, found without reading tags.
18. **No database commit when there is nothing to add**; a boot must
    not pay for an empty scan.
19. **A database file the core cannot read is not « absent »**: only
    a missing file triggers a rebuild, a short read never does.
20. **The boot-time commit replays without a dialog** under
    `HAVE_SHELL`; the device must come up by itself.
21. **An interrupted RAM load of the database is not a failure**; it
    resumes when the disk returns.
22. **While the database owns the disk, library columns defer**
    (`db_blocked()`/`db_watch()`): a column loads empty and `stale`,
    and reloads when the copy returns, instead of freezing the loop.
23. **`recent_sync()` runs only from the main loop**, never while a
    launch is waiting.
24. **Auto-resume is the default for audiobooks and podcasts**; a
    book that forgets its place is broken.

## Measurement and tooling

25. **`frames.txt`, written at USB plug, is the reference
    instrument** (`frame log v1` + `budget v2:`); a performance claim
    without a log line is an impression.
26. **Budgets judge device logs only** (`budgets.conf`,
    `verdict.sh`); simulator timings depend on the host.
27. **The simulator is driven through a fifo, not a container**; the
    host builds both the simulator and the device firmware.
28. **Scenario captures are compared pixel-for-pixel on an invented
    library**, with the clock and battery pinned; growth is
    demand-driven — an escaped bug or a new behavior earns a
    scenario, nothing else does.
29. **The module graph only loosens.** `deps.py` reads it from the
    device's objects and `deps.base` holds it: an export nobody uses
    outside its file fails, and so does a new export or a new
    dependency that closes a cycle, unless blessed with its reason in
    the commit. A function is `static` until a second file needs it —
    then the compiler, not a reader, says what is dead.
30. **The documents name functions, never lines.** `MODULES.md` is
    generated (`docsync.py`): it carries each named function's file
    and line, and each module's role from the comment at the top of
    its header. A name the sources no longer hold fails the gate; a
    line number written by hand in a living document is refused.

## Defaults changed

31. **Core defaults flipped to on** for every target
    (`settings_list.c`): automatic resume, runtime database,
    timestretch, hardware keyclick, ReplayGain anti-clipping, the
    database's copy in RAM. The device must behave well out of the
    box; the cost is a wider trunk diff (AUDIT.md §5.3). The copy in
    RAM has no setting in the interface, and every budget was
    measured with it loaded: a fresh install must not read the
    database from the disk where the measured device does not.

## Playlists

32. **A rewrite copies what it does not own, and ends what it moves.**
    `pl_rewrite()` carries every line that is not a track — comments,
    the BOM, the tracks past `PL_TRACKS` — byte for byte and in place;
    a track's lines travel with it (`pl_scan()`). The one byte it adds
    is a line break after a track that had none (`pl_copy()`), since
    that track may no longer be last; it is `\n` whatever the file
    used.
33. **Two hash tables, because two passes overlap.** `pl_hs` is the
    interface thread's scratch — a catalog's covers, an append's
    duplicates, a rewrite's spans, the queue's naming — free again
    once its caller returns. The pass that names a playlist's rows a
    slice a frame (`plf_step()`) lives across frames and keeps its
    own: a track moved while it runs rewrites the file through
    `pl_hs`.
34. **What only the host test calls is its seam, not debris**:
    `pl_resolve()`, `pl_scan()`, `pl_copy()`, `pl_rewrite()`,
    `pl_name_ok()` and `pl_trim()` are exported for
    `t_playlists.c`. And `pl_trim()` never sees a blank name: the
    keyboard confirms only once `kb_has_text()`.
35. **A file is replaced by renaming over it, never removed first.**
    `pl_rewrite()` writes beside the playlist and renames onto it: the
    core gives the name to the new file before the old one loses it
    (`rbfs_rename()`), so a cut anywhere — SELECT+MENU included —
    leaves the old playlist or the new one. Removing first left a
    moment with neither, and a failed rename with nothing. The queues
    are swapped the same way (`pq_play()`, `queue_new()`), the core's
    control file included: a file renamed over while open keeps its
    data until its last handle closes, as one removed does.
36. **A playlist's count of tracks is kept, keyed by its file's size
    and date.** The list says « N tracks » under every name, which
    only the end of a file knows. `pl_rows()` keeps each count with
    the size and the date the directory gave (`struct plcount`), reads
    a file that still has both no further than its second track, and
    counts again any that has not. `playlist_counts.dat` carries the
    table over a restart and is only a saving: nothing is wrong
    without it. What the key cannot see is a file rewritten to the
    same size within the two seconds of a FAT date; the interface's
    own writes change the size or keep the count.
37. **A track added is « already there » by its path's hash, against
    the file alone.** `pl_append()` keeps no paths, only `path_hash()`
    of each line: a collision leaves a track out and says it was
    there — about one chance in a thousand for a thousand tracks into
    three thousand. And the tracks added are not compared with one
    another: a playlist that holds a track twice, poured into another,
    is poured as written. `t_playlists.c` pins both.
38. **A refused search is waited out only if a commit refused it.**
    `plf_step()` keeps its pass on while `commit_step` says a commit
    holds the database — with the copy in RAM nothing else would ask
    for the titles again — and gives up on any other refusal: a
    database that is not there never comes, and the loop must not
    wake a hundred times a second for it.
