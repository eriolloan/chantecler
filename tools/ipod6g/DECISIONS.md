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
- [Playlists](#playlists)
- [Presses and screens](#presses-and-screens)
- [Covers and their thread](#covers-and-their-thread)
- [The kernel](#the-kernel)
- [Keys](#keys)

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

## Presses and screens

39. **A long press is a button's first repeat, and a latch voids the
    release that follows it.** `handle()` is given the core's raw
    presses, repeats and releases; nothing times a press. MENU, PLAY,
    PREV and NEXT act on release. SELECT acts on release where a held
    SELECT means something (the lists of `menu_on()`, Now Playing) and
    on the press everywhere else (home, a panel's row, a menu's row),
    where there is no long press to wait out. `menu_long`,
    `play_long`, `sel_long` and `ep_press` are what make the release
    after a long press, or after a press another screen took, do
    nothing. So a handler that acts on the press and changes the
    screen leaves a release with nobody to clear its latch: clear it
    there.
40. **A press is offered button by button; no value names the screen
    on top.** The order is written above `struct shell_ui` and applied
    by `handle()` once for the wheel and once for each button. One
    « screen on top » value was planned twice and never made
    (CHANGES.md, vague G6): a screen declines some buttons and keeps
    others — a view lets a held MENU through to the quick screen,
    Track Info keeps PLAY only over Now Playing. Up next's menu
    (`ui.qm_open`) and its rating (`ui.rate_edit`) sit in those chains
    between a lifted row of Up next and its rows. The cost is that the
    chains are kept in step by hand: a screen added is added to each.
41. **Rows move one a detent; values take the wheel's acceleration.**
    `move_sel()` ignores what `wheel_notches()` says and the quick
    screens, the chips, a slider and the lookup use it: a selection
    must land on the row meant, a value has a range to cross.
42. **Only a queue of music is kept as the previous queue.**
    `pq_capture()` refuses a podcast's or a book's: where they stood is
    already in the database, and taking the previous queue back over
    one of them drops it.
43. **After a host or the charging screen the interface opens at home,
    not where it was** (`open_home()`): the library may have changed
    under every level's rows. It is the one exception to DESIGN.md's
    « closing a view returns to the screen before it », and it obliges
    `open_home()` to put away everything that was over or under home.

## Covers and their thread

44. **What the covers thread runs, in this order, each job to its
    end** (`art_job()`): the drive's wake, a launch's body, the grid's
    file at start, home's full-size cover read back, the covers on
    screen, that full-size cover decoded, the thumbnails on screen,
    the grid (its album walk, a tile), the grid's and the panels'
    files written back, the covers' sources checked, the playing
    track's cover, an artist's covers and the thumbnails ahead, then
    the full-size covers filled while nothing is pressed. All of it is
    disk or database work that must not sit on the loop, which is why
    it is there and not only the decodes. A job is never interrupted:
    `art_exit()` waits for the one in hand, and so does a cover the
    screen wants (BACKLOG.md, « un décodage qui cède la main »). It
    never writes `struct shell_ui` nor a column.
45. **Three holds on a decode, and not every path under each.** The
    screen still for `T_ART_HOLD` (`art_can()`, `art_check()`,
    `hero_load()`); `HX_IDLE` since the last press (the source checks,
    the filling, the playing track's cover); the pressed track heard
    (`ui.art_hold`: `art_can()`, the playing track's cover, home's
    full-size decode, the filling). A cover already in the cache is
    read through all three. A database commit holds back what has to
    ask it: a search it refuses is no answer (`db_refused`), and the
    job is left for another pass.
46. **Between the two threads, what is larger than a word is safe
    only because nothing yields in the middle.** The index
    (`idx_set()` moves it while `art_get()` searches it), a request
    (`struct artwant`, copied by a job before its first read), a
    decoded cover copied into a slot ahead of `art_publish()`, the
    panels' snapshot. Several words have two writers besides (the
    slots' last use, the grid's pool and bag, the requests' flags).
    What holds all of it: `draw_frame()` never yields, a memory copy
    never yields, and a job copies what it was asked before it touches
    the disk. A yield put inside one of those shows one album's cover
    under another's key. The first holds by the fonts: `font_load()`
    asks for the room of 256 glyphs, a theme's files hold 224 and so
    load whole; a font with more glyphs than that room takes would
    read the disk for a glyph in the middle of a frame.
47. **The covers' cache is repaired at start, not written in one
    piece.** `art_store()` syncs a cover's pixels before `idx_put()`
    names them, and `art_open()` drops every entry whose place a later
    one took: a reset leaves pixels nobody names, never a key on
    another's pixels. The grid's and the panels' files are rewritten
    in place, outside decision 35: each is only a saving, and its
    reader refuses a short file.
58. **A key has one way of being looked for, and nothing holds it
    there.** The cache keeps one cover a key; where its source is
    (`AH_ALBUM`, `AH_SHOW`, `AH_EPISODE`) is not kept with the key:
    each asker derives it again (`node_how()`, `hero_prefetch()`,
    `cover_get()` for the show under an episode, the lists' rows,
    home's panels, `hx_fill_job()`). Two askers that disagreed would
    have the source found changed at every check (`art_check()`), a
    decode a session. Whoever makes a key fixes how it is looked for,
    and a new asker takes that rule, not one of its own.
59. **The covers' caches have a ceiling and let nothing go.**
    `IDX_MAX` keys (4096) for the 140 and 32 px covers: every album,
    show, episode and folder ever shown, the « no cover » answers of
    shows and episodes included. `HERO_SLOTS` (2048) full-size
    covers: the filling stops at the ceiling, and home's cover then
    takes a slot at random (`hx_store()`). In RAM, `slot_victim()`
    lets go the cover drawn longest ago, never one drawn at the last
    frame, one a request names, nor the playing track's. Past the
    first ceiling a cover is decoded at every visit, once: the last
    sixteen keys found without a cover are held in RAM (`full_none`),
    the grid takes its tile from the decode, and the filling leaves
    the 140 px covers alone. On device, 30/12: 546 keys, 500
    full-size covers for 503 albums.
60. **A full-size decode that failed is not tried again in the
    session, whoever asked.** One memory of eight keys (`hx_bad`,
    `hx_failed()`) for home's cover and for the filling; the 140 px
    cover serves meanwhile, scaled up. It is emptied when the disk
    comes back from a host (`hx_open()`), and a key leaves it when
    its source is seen changed (`art_forget()`). Chosen by the user
    on 31/12 over two memories that did not read each other, one key
    for home and eight for the filling, neither emptied after USB.
    Past eight failures the oldest is tried again.
61. **A decode leaves `art_path` on the file it was asked with.** The
    core's search for an image file (`search_albumart_files()`) goes
    by that file's own name and album, not by its folder alone: a
    second decode started from another file of the folder may find
    another cover. `art_check()` decodes twice, once for the source
    and once for the pixels, and both must find the same one: the
    file whose embedded picture stands for a show goes in `art_img`
    (`art_first_embedded()`), never over `art_path`. Scenario
    `showart` holds it, with an image named after the folder's first
    file as the trap.
62. **A load that waited ends on what it began with, or not at all.**
    The UI changes what it asks while the loader waits for the disk.
    A slot of covers in RAM is handed out empty (`slot_victim()`) and
    named only by `art_publish()`. A grid tile lands only in a slot
    still waiting for the album its load began with (`hgp_waits()`):
    a slot let go may already be asked for another. Home's full-size
    cover is asked again before each use (`hero_due()`). The bag's
    walk has three states (`HGB_*`): one asked during a walk stays
    asked.
63. **A show's image file is looked for by its folder's names alone.**
    `cover.jpeg`, `cover.jpg`, `cover.bmp`, `folder.jpg` in the
    folder, `cover.*` in the one above, then `cover.png` and
    `folder.png` (`art_folder_file()`): the core's order, without
    what the core looks for by the asking file's name, album or
    artist. The cache holds one cover a show (decision 58), and any
    episode may ask for it. An album keeps the core's search; so
    does a file loose in `/Podcasts` or `/Audiobooks`, which is its
    own show. Scenario `showart` holds it, with an image named after
    each of two episodes.

## The kernel

48. **Podcasts', books' and playlists' levels are not held back while
    the database works** (`load_column()`). A playlist's rows are its
    file's lines; the shows, episodes, books and chapters come from a
    walk kept in RAM once made (`fw_begin()`), free while the database
    keeps its size. Cold, the walk reads the card in the press (about
    a second at boot, accepted: BACKLOG.md, « La reprise au démarrage
    pendant l'indexation »), and `section_waits()` spares it only at
    home's entry.
49. **Work that spans passes is named in `run()`, in four places**:
    what makes the pass poll, what shortens its wait, the step itself,
    and what closes it before the core blocks (`plf_stop()`,
    `sw_stop()`, at three sites). Only the views go through a table.
    Each step has its own budget and they add up in one pass
    (playlist names, Up next's rows, the storage walk, the panels'
    walk).
50. **A level has its own memory, cut once at start** (`setup()`), and
    the borrowings are by rule: a group's tracks are loaded in the
    next level's (`at_group()`) or in the menu's own
    (`menu_enqueue()`), Up next's Add to Playlist lists in the last
    level's, Add Tracks takes its store off the end of level 1's. A
    list that does not fit is cut and its header counts what fit.
64. **The core's state accessors return a static, never NULL.**
    `tagcache_get_stat()` returns `&tc_stat` and `get_time()` returns
    `&tm`, unconditionally, device and simulator alike. Callers test
    the fields, never the pointer: a NULL arm decides nothing and
    suggests a contract that does not exist — half the shell guarded,
    half dereferenced bare, and the bare half (`loaders.c`,
    `usbscreen.c`, `clock.c`) had proved the contract for weeks.
    Found by the 31/12 deletion review; the guards' removal is its
    FINDINGS row (`db_blocked()`).

## Keys

51. **PREV and NEXT are the playback's on every screen**, as PLAY is
    (DESIGN.md, « Les touches »). A tap of NEXT is the next track; a
    tap of PREV the track from its start, and the one before it within
    its first `SKIP_THRESH`, a chapter of a book the same
    (`chapter_skip()`); held, they wind and jump on release. The
    interface had kept them to Now Playing when it replaced the core's
    screens, which had them everywhere. A screen that gives them a
    meaning of its own keeps them — the quick screen and the chips
    (their focus), Time & Date, the Equalizer, the keyboard, a lifted
    row — and Up next's menu holds them off: its rows are about the
    track playing and its place.
52. **PLAY held opens Now Playing at the first repeat, and turns the
    player off at six seconds** (`POWEROFF_COUNT`, the core's count of
    repeats in the iPod 6G's `button-target.h`). Now Playing shows
    while the button is still down: it is what tells the hand it may
    let go. Opening it on the release instead, so that the press that
    turns off would not show it, was tried in words and dropped for
    that reason. The power-off stays the core's: it also covers the
    USB and charging screens, and its forced cut if the loop hangs.
53. **PLAY with nothing loaded plays the selected row**
    (`play_selected()`), and does nothing on a row that is not one to
    play. A track, an episode, a chapter: what SELECT does. A book: on
    where it was left. An artist, an album, a genre, a playlist: from
    its first track, its tracks loaded in the next level's memory, the
    level not opened. A show, or In Progress: the episode under way
    heard last, from where it was left; a show with none under way, its
    newest not heard; nothing once all were heard (`ep_pick()`). The
    list plays on from that episode, as SELECT on it would have it.
    The resume is no longer any press's: it is
    home's Resume row, by SELECT or PLAY, and PLAY in Now Playing
    opened empty. Not while rows are being checked (Add Tracks, a
    playlist's selection, a pick).
54. **SELECT in Now Playing does not turn the wheel through
    sub-modes.** The keys guide asked for progress, rating, shuffle
    in turn, back to the volume after a delay. Dropped for good by the
    user: the lookup on SELECT, the chips on SELECT held and the
    rating in Up next's menu do the job as they are.
55. **PREV or NEXT held where the bar does not show brings Now Playing
    up for as long as the key is down** (`peek_open()`,
    `peek_close()`): the wind was blind there. Over a list, home or a
    view, Now Playing opens at the first repeat and closes on the
    release, the jump made. Under Up next it is there already: Up next
    steps aside and comes back on the row it was on. Nothing lingers
    after the release: a screen that stayed a moment would take the
    next press for itself.
56. **A stall is noted, never ended.** The interface's thread kept
    from the button queue for fifteen seconds, outside a wait for a
    key, answers nothing: where every thread stands goes to the record
    a panic's screen is kept in (`stall_tick()`, `panic_record_note()`),
    for `panic.txt` at the next start or when the loop comes back
    (`stall_save()`). No panic and no reset: a long job that ends must
    not cost the session, and a record costs nothing. What it asks of
    the code: every loop on that thread reads the button queue
    (`button_get_w_tmo()`) at least that often or waits in it, and a
    second reader of the queue would hide a stall as well as eat the
    wheel. The watch starts in `shell_screen()`: the boot's waits are
    not stalls.
57. **PREV and NEXT stay a screen's only where they move its focus**
    and nothing else would: the quick screen and the chips (the
    cell), the Equalizer's Custom curve (the band), the keyboard (the
    cursor); a row lifted in a playlist keeps every button while it
    moves. Asked on 30/12 with what would replace them on each, and
    kept. 51's other exceptions are gone: Time & Date (SELECT walks
    its fields), Up next's menu, its lifted row and the Track Info
    opened from it, the restart prompt (the wheel picks). Held under
    those three of Up next, Now Playing shows as anywhere (asked on
    30/12): stepping Up next aside would drop the menu or the row,
    so they are left out of the scene, untouched, while the key is
    down (`PEEK_UNDER`, `peek_open()`).
