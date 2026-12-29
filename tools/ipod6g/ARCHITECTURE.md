# Chantecler architecture

How the interface lives inside Rockbox, what runs when, and how to
build, measure and test it. No line number is written here: a place is
named by its function, and [MODULES.md](MODULES.md) says which file
and line that is today. That file is generated, and `check.sh` writes
it again each time it runs (section 5). Decisions that still constrain
the code are in [DECISIONS.md](DECISIONS.md); interface rules are in
[DESIGN.md](DESIGN.md) (French).

- [1. Overview](#1-overview)
- [2. The core contract](#2-the-core-contract)
- [3. Execution model](#3-execution-model)
- [4. One pass of the loop](#4-one-pass-of-the-loop)
- [5. Map of the modules](#5-map-of-the-modules)
- [6. State](#6-state)
- [7. Measurement](#7-measurement)
- [8. Building](#8-building)
- [9. Simulator and scenarios](#9-simulator-and-scenarios)
- [10. The trunk](#10-the-trunk)

## 1. Overview

The interface is the modules of `apps/shell/` (section 5), compiled
into the core (`apps/SOURCES`) under `HAVE_SHELL`, which only
`firmware/export/config/ipod6g.h` defines. It replaces the root menu,
the System screen and the WPS (`apps/root_menu.c`), turns the core's
splashes into toasts (`apps/gui/splash.c`), and redraws the USB screen
(`apps/gui/usb_screen.c`), the shutdown and the restart prompt
(`apps/misc.c`). `root_menu()` is one call: it picks home or Now
Playing and enters `shell_screen()`, which does not return. The
original WPS, the file, database and plugin browsers, the menus and
the skin engine are still compiled, but nothing reaches them and the
linker leaves them out of the firmware (one section per function; see
AGENTS.md « What a cut would drop »). No skin is loaded and the core's
theme is never on: what the core still draws takes the whole screen
(`apps/gui/viewport.c`). No plugin is built: nothing could launch one
(`plugins="no"` for the 6G in `tools/configure`).

The fork leaves Rockbox where the interface is, and nowhere else
(DECISIONS.md, 3): `apps/` is the fork's to reshape, `firmware/` and
the codecs stay mergeable with upstream, and core code the interface
made unreachable leaves the firmware, not the tree.

The interface calls the core by name, as any core file does. It was
born a plugin and called through the plugin table (`rb`) until 28/12;
the table is no longer read, and `apps/plugin.h` and `plugin.c` are
upstream's again. A legacy remains: the modules still include
`plugin.h` for the core headers it gathers, and add the ones it does
not. The host tests define the core functions a module calls
(`fake.c`), so the linker says which ones a test must answer.

## 2. The core contract

Everything the core sees of the interface is `apps/shell/shell.h`:

| Entry | Called by | Role |
|---|---|---|
| `shell_screen(now_playing)` | `root_menu.c` | the whole interface; it does not return |
| `shell_usb_begin/show/stopped/tick/end` | `usb_screen.c` | the USB screen, readied before the fonts close |
| `shell_splash`, `shell_splash_progress` | `splash.c` | the core's messages as toasts; `false` until the interface is up |
| `shell_shutdown` | `misc.c` | keep the screen as it is, backlight out |
| `shell_flush` | `misc.c` | the core saving what it holds (power off, a host on the cable): the database writes the interface still owes, ahead of the database's own flush |
| `shell_boot` | `main.c` | the boot screen once settings are read |
| `shell_ask_restart` | `misc.c` | a new firmware on disk: restart into it? |

Thirteen core files test `HAVE_SHELL`: `apps/main.c`, `root_menu.c`,
`misc.c`, `playback.c`, `tagcache.c`, `settings.h`, `settings_list.c`,
`gui/list.c|.h`, `gui/splash.c`, `gui/usb_screen.c`,
`menus/exported_menus.h`, `firmware/export/config/ipod6g.h`. Anything
else the fork changed is a trunk change (section 10), not part of this
contract.

## 3. Execution model

Rockbox threads are cooperative: a thread runs until it yields, and a
priority is only looked at when somebody yields. The interface owns
two of them:

- **The main loop** (`run()`), on the core's main thread,
  `PRIORITY_USER_INTERFACE` (16). Everything that reads the button
  queue, everything that mutates interface state.
- **The covers thread** (`art_thread()`, in `art.c`),
  `PRIORITY_BACKGROUND` (20), lifted to 16 by `art_urgent()` while a
  cover the user is looking at is missing. It decodes covers, wakes
  the disk, and runs the launch's heavy half (`launch_job()`) so the
  loop never blocks on the disk; what is left of its time goes to
  the disk work of home's grid and panels (DECISIONS.md, 44).

Rules, each learned the hard way:

- **Only the main loop's thread reads the button queue.** A second
  reader eats the wheel's events: the core's wait for a commit was
  one (CHANGES.md, « Lancer pendant un commit de la base : plus qu'un
  lecteur de boutons »). The screens drawn for the core (the restart
  prompt, the charge, Rebuild Library) have a loop of their own, on
  that thread, while `run()` is out or inside `handle()`.
- **That thread is watched through the queue it reads**
  (`stall_keys()`, in `button_get_w_tmo()`): fifteen seconds away
  from it, outside a wait for a key, and where every thread stands
  is noted for `panic.txt` (`stall_tick()`; DECISIONS.md, 56). A loop
  on that thread reads the queue, as those screens do, or it writes
  a record.
- **The covers thread never writes interface state**; it fills its
  own slots and posts arrivals (`art_arrival`), the loop picks them
  up. What runs there, and in what order: DECISIONS.md, 44.
- **Nothing on the loop may wait on the disk while the database works.**
  `db_blocked()` says the database owns the disk (RAM copy leaving,
  indexer committing); a library column is then left `stale` and
  `db_watch()` reloads it when the copy returns.
- **`recent_sync()` runs only from the loop**, and only when no launch
  is waiting: it rereads a column mid-flight otherwise.
- **The first sound gates the decodes**: `snd_start()` holds cover
  decoding back (`ui.art_hold`, read by `art_can`) until the track is
  heard, so the launch never loses the disk to a cover.
- **Budgeted steps**: long walks run in slices from the loop
  (`plf_step(8000)`, `queue_step(5000)` and the storage view's
  `stor_pass()`, 8000, in µs),
  never to completion. A step that may read the drive reads one thing
  past its budget at most, and nothing while the drive is down:
  `disk_up()` asks the covers thread to wake it, and the read waits
  for a later pass.
- **A search held between two passes is closed before the core
  blocks**: the panels' walk and a playlist's naming keep a database
  search open across passes (`sw_stop()`, `plf_stop()` close them).
  The core's handlers for the power going and for a host wait until
  no search is open, on the loop's own thread: `shell_shutdown()` and
  `handle_event()` close them first.

## 4. One pass of the loop

`run()`, in `shell.c`, does in order:

1. **Decide `anim`** — any movement source: a transition
   (`ui.tk_on`), columns easing (`col_moving()`), the volume overlay,
   the view up moving (`view_moving()`) or one at work (`VS_BUSY`
   from the pass before: the storage walk),
   toasts, fades, the home grid's drift (`hg_step()`). Boost the CPU
   while it holds (`boost()`), close the measurement session
   (`session_end()`) when it does not.
2. **Pick the wait.** Animating: poll (`button_get(false)`). Idle:
   `button_get_w_tmo` with the smallest pending deadline — art loader
   ½ s, Now Playing's elapsed ¼ s, keyboard thumb, playlist naming
   and Up next's rows still to read 1 tick, grid drift and panel walk
   25 Hz, a toast's fade-out, the
   scrolling text's next step. Fonts missing after a boot-time commit
   (it borrows all free memory): `load_fonts()` again every 5 s.
3. **Drain buttons.** A real press first asks for the disk
   (`disk_for_user()`). Then, for each button: one that is not the
   wheel settles the launch (`launch_run()`, then `launch_cancel()`
   if it ran), and `handle()` takes it.
4. **Budgeted work**: playlist
   naming (`plf_step()`), Up next's rows (`queue_step()`: the frame
   that draws them reads nothing, a row not read yet shows empty),
   the played marks' writes (`ep_marks_step()`: as many as the
   database's command queue takes without a wait, the mark itself
   set with the button),
   makeup (`makeup_step()`), low latency while
   effects show, the seek wheel, brightness
   (`light_step()`), then every view's pass (`views_step()`): the
   storage walk (`stor_pass()`), the keyboard's wheel and held keys
   (`kb_pass()`). What a pass returns (`VS_*`) is a frame owed now,
   and the next pass's wait.
5. **Watchers, only when idle** (no `anim`, no transition), each
   timed by `wd_watch()`: `home_watch()`, `db_gen_watch()`,
   `pod_watch()`, `book_watch()`, the live rows every 10 s,
   `batt_watch()`, `db_watch()` (deferred column reloads),
   `charge_watch()`, and `sw_step()` (the panels' walk).
6. **Launch bookkeeping**: notice a launch the covers thread ran,
   close Now Playing on one that failed (`launch_fail()`), run
   `recent_sync()` if a reload was owed, hand Now Playing to the
   core's track (`pend_watch()`), measure the press-to-sound time
   (`snd_heard()`) and release the hero cover's decode
   (`art_poke()`).
7. **Update** (`update()`: every tween and column advances to this
   frame's clock), then recompute `anim` with what that revealed (a
   cover that just arrived starts a fade the top of the loop did not
   know about) and boost again if needed.
8. **Draw**, when `anim` or something changed: `draw_frame()`,
   `toast_frame()`, `lcd_update`, the frame's statistics
   (`session_frame()`), then a yield — threads are cooperative, and
   this is where playback runs.
9. **What was kept out of the press**: a launch handed back to the
   loop (`LP_ASKED`) runs once the transition is over, and so does
   the resume's disk read (`resume_find()`).
10. A pass over 100 ms is a freeze: `wd_note()` writes its line.

The launch is one struct (`launch`, private to `launch.c`) whose
`phase` says where it is: the loop owns `LP_IDLE` and `LP_ASKED`, the
covers thread owns `LP_SENT` → `LP_BUSY` → `LP_RAN` or `LP_FAILED`,
and hands back to `LP_ASKED` when a database commit is under way.
The panels' walk (`sw`) has its phase too. Both are the model for a
piece of work that spans passes or threads: one variable, one owner
per transition, single-word writes.

## 5. Map of the modules

[MODULES.md](MODULES.md) is the map: every file of `apps/shell/` with
its role, its size, what it exports, who uses whom, and the file and
line of every function the documents name. It is **generated**:
`docsync.py` writes it whole from the device build's objects and the
sources, `check.sh` runs it, and nobody edits it. A module's role
there is the first sentence of the comment at the top of its header:
that comment is where a module says what it is, what it owns and what
it must not do, and it is the one place to change when that changes.

The same run checks this document against the code, so a name between
backticks here is a claim the gate holds: written with its
parentheses, it is a function or a macro the sources define; after
the word struct, a struct; with an underscore, a word of the sources;
with a source file's extension, a file. A function that moves to
another file, or down its file, is carried into MODULES.md by itself;
one that is renamed or deleted fails the gate with the line that
still names it.

The modules by what they are for:

| | Modules | Holds |
|---|---|---|
| Kernel | `shell.c` | `run()`, `setup()`, `show()` and `hide()`; the columns and their arenas, `load_column()`, their headers (`header_for()`); Music's Recent and the queue kept for it; the watchers; the core's entries of `shell.h` |
| Playing | `launch.c`, `drive.c` | a press that plays (`launch_ask()`, `launch_job()`), its track until the core has it, the resume's (`resume_find()`); the drive's power for a background read (`disk_up()`) |
| Settings | `prefs.c` | the panels' rows and the setting each is bound to (`panel_open()`, `prow_setting()`) |
| Input | `input.c` | `handle()`: one button, offered down the precedence written above `struct shell_ui`; the context menus, Add Tracks, Up next's menu, home's entries |
| Frame | `scene.c`, `layout.c` | the scene graph and its transitions (`go()`, `scene_capture()`, `draw_frame()`); where each level sits (`slot()`) |
| Drawing | `widgets.c`, `chrome.c`, `rows.c`, `npdraw.c`, `home.c`, `grid.c` | the kit (`fill()`, `text()`, tweens); status bar, titles, toasts; rows and their column (`draw_column()`); Now Playing, Up next, the quick screen; home's menu and panels, their state and the walks that fill them (`sw_step()`); its grid of covers |
| Data | `loaders.c`, `playlists.c`, `genres.c`, `shows.c`, `marks.c`, `queue.c`, `addtracks.c`, `art.c` | a column's rows from the database (`load_tags()`), the podcasts' and books' walks; the playlists and making them; merged genres; played marks; Up next's rows and its menu's state; Add Tracks' store; the covers and their thread |
| Views | `views.c`; `clock.c`, `diskuse.c`, `eq.c`, `trackinfo.c`, `legal.c`, `keyboard.c` | a screen of its own in place of the browser, `ui.view` its `V_*`. Each exports its entry and one `struct view`; the table asks them (`view_handle()`, `view_draw()`, `view_moving()`, `views_step()`) |
| Other screens | `langs.c`, `usbscreen.c` | the languages, a level of the browser; the full-screen states drawn for the core (USB, restart, charging) |
| Measurement | `stats.c` | sessions, late frames, freezes, `write_log()`; the counters the logic writes (`snd_arm()`, `load_note()`) |

What the graph says, and what follows from it:

- **Splitting the file did not split the dependencies.** All but one
  module are on one cycle. `shell.c` is used by nearly all the others
  and uses most of them back: it is the kernel and, at once, the base
  everybody links against (`ui`, `cols`, `depth`, the arenas).
  `input.c` and `scene.c` name nearly every screen. Only `widgets.c`
  is an API: it uses none of the other files.
- **Taking a piece out of `shell.c` shows its edges, it does not
  remove them.** The seven pieces moved on 28/12 halved what
  `shell.c` exports (148 to 69) and what `input.c` takes from it (86
  to 40), and freed `stats.c` of it; the graph as a whole counts more
  edges for it (169 to 220), each one a dependency that was already
  there, inside one file.
- **The graph only loosens** (DECISIONS.md, 29). A function is
  `static` until a second file needs it; `deps.py check` refuses an
  export nobody uses, a new export, and a new dependency that closes
  a cycle. `deps.py why A B` names what A uses of B.
- **A view is one line of a table** (`views.c`): its `V_*` in
  `shell_internal.h`, its file exporting a `struct view` (`handle`,
  `draw`, `moving`, `step`, and what it keeps the buttons over), and
  that line. `input.c`, `scene.c` and `run()` ask the table, and name
  a view only to open it. The table moved the dependencies, it did
  not remove any (220 before and after); what it removed is the nine
  pairs of files that used each other through the views. A base
  module for the data model is the API left to extract (BACKLOG.md
  « Après le découpage »).

## 6. State

- **The screen** is one variable, `ui` (`struct shell_ui`, in
  `shell_internal.h`), written by the main loop only. What is on
  screen is still a combination of its fields — `home_on`, `view`,
  `np_open`, `q_open`, `qs_open`, `qm_open`, `editing`, `seek_on`,
  `np_quick`, `rate_edit` — and of three kept with their own state:
  Add Tracks (`addt.on`), the rows checked (`psel.on`), a lifted row
  (`lift`). The precedence between them is written above the struct,
  and `handle()` applies it once per button (DECISIONS.md, 40). Still
  the riskiest state machine of the interface: when adding a screen,
  read that comment and search every field you bypass.
- **A transition** is `ui.tk_on`, `ui.tkind` and `ui.tk_t0`. A screen
  calls `scene_capture()` before it changes anything, then `go()`.
- **Columns**: `cols[0..depth]` is the navigation path, each level's
  rows in its arena (`arenas`); a `column` owns its items, selection
  and easing, and can be `stale` (left empty while the database owned
  the disk). Four more stand beside the path: home's menu (`hcol`),
  Up next (`qcol`) and its menu (`qmcol`), the chapters of the book
  being listed (`bcol`).
- **The launch** and the panels' walk: section 4.
- **Shared scratch buffers** (`tcs_buf`, `fn_buf`, `sub_buf`, in
  `loaders.c`) belong to the main loop's thread, one reader at a
  time: a function that fills one and calls another loader has lost
  it.
- **Across the two threads** nothing is locked: the covers thread
  writes its own slots, counts arrivals in `art_arrival`, and moves
  `launch.phase`; each of those is a single-word write with one
  owner. The covers' index, a request and the grid's pool are more
  than a word or have two writers, and hold because nothing yields
  in the middle (DECISIONS.md, 46).
- **Settings** live in the core's `global_settings` (9 `shell_*`
  entries in `settings_list.c`); interface-only state (played marks,
  playlist order) is files under `.rockbox/`.

## 7. Measurement

The interface measures itself permanently; the counters are written
from the logic they time (loaders, decode, drawing), so moving code
moves counters with it (AUDIT.md §4.4).

- **`frames.txt`** is written at USB plug (`write_log`), `O_TRUNC`,
  header `frame log v1`. Sessions table (fixed columns), then prose
  blocks with keyed lines: freezes, late frames, covers, database.
- **`budget v2:`** one keyed line per log: `freezes`,
  `freeze_worst_ms`, `gap_max_ms`, `sound_starts`,
  `sound_silence_max_ms`, `sound_over_max_ms`,
  `launch_silence_max_ms`, `launch_over_max_ms`, `cover_wait_max_ms`,
  `cover_late`, `ready_drops`, `deferred`, `drive_resets`,
  `scan_last_ms`. A start over a playing track and one from silence
  are kept apart: the core drops its 49 MB buffer before it refills,
  so they are not the same measurement and a single ceiling over both
  hides a protocol change as a regression.
- **`budgets.conf`** holds the ceilings; `verdict.sh <frames.txt>
  [budgets.conf]` exits 0 (holds), 1 (exceeded), 2 (unreadable).
  Budgets judge **device** logs only: simulator timings depend on the
  host's load.
- On the device the log is `/run/media/$USER/IPOD/.rockbox/frames.txt`;
  in the simulator, the `u` key (USB plug) writes
  `simdisk/.rockbox/frames.txt`.
- **`panic.txt`**, beside it, is what `frames.txt` cannot be: what a
  session that ended badly left. An entry is a panic's or an
  exception's screen, found at the next start, or a stall's note:
  one line a thread, its state, the object it waits on and the return
  addresses on its stack (`firmware/kernel/stall.c` says how to read
  a line). `tools/ipod6g/stalls.py` names the addresses from the
  symbols `install.sh` keeps of every build it installs.

## 8. Building

Two build directories at the repository root, both produced by
`tools/configure`:

    # ARM toolchain, once: arm-elf-eabi (gcc 9.5) into ~/rbdev
    ./tools/rockboxdev.sh --target=a --prefix=$HOME/rbdev

    mkdir build-sim && cd build-sim
    ../tools/configure --target=ipod6g --type=s      # simulator
    make -j8 && make install                         # install -> simdisk/

    mkdir build-ipod6g && cd build-ipod6g
    export PATH=$HOME/rbdev/bin:$PATH
    ../tools/configure --target=ipod6g --type=n      # device
    make -j8 && make zip                             # -> rockbox.zip

A build is clean only with no ` error` and no `warning:` in its
output. `tools/ipod6g/install.sh` installs the zip on the iPod,
verifies the copy and ejects (AGENTS.md « Installing on the iPod »).

Neither build makes plugins, and the device build compiles with
`-ffunction-sections -fdata-sections`. A build directory configured
before 28/12 has neither: re-configure it, or set `ENABLEDPLUGINS=no`
and add the two flags to `GCCOPTS` in its `Makefile`, delete its
objects and its `apps/plugins/`, whose `.rock` files `make zip` would
otherwise still pack. After a change to a `SOURCES` file, delete
`rockbox.elf` (or `rockboxui`): the link is not redone for a file
that left. The zip
keeps a `rocks/` of scripts and levels that `tools/buildzip.pl`,
left as upstream's, copies from the tree; `install.sh` leaves it off
the device.

Generated sources regenerate from the repository: `boot_art.py`
(Inkscape), `toast_art.py` (ImageMagick), `theme_fonts.py` (Archivo
and Fredoka, from downloaded fonts). The Plat theme's nine
`RedHatDisplay-*.fnt` under `tools/ipod6g/fonts/` have no generator:
the `.fnt` files are the source.

## 9. Simulator and scenarios

The simulator runs headless (SDL `offscreen`), driven through a
control fifo (`--ctrl`, `firmware/target/hosted/sdl/ctrl-sdl.c`).
Fifo commands: `key|down|up NAME [ms]`, `delay MS`, `quit`,
`batt PCT [charge]|auto`, `clock HH:MM|auto` (the last two pin the
simulated battery and clock for reproducible captures), `stall MS`
(the loop kept from the button queue that long: the stall record's
scenario). `sim.sh`
wraps it; `scenarios.sh` plays pixel-compared scenarios on an
invented library (AGENTS.md « Scenarios »). A scenario runs on a
fresh install's settings unless it carries its own; a fresh install
keeps a copy of the database in RAM, as the device does, and
`queue-disk` is the one scenario that runs without it.

What the simulator cannot show (AUDIT.md §6.2): priorities
(`art_urgent` compiles empty), disk wake, DMA waits; a read under 512
bytes never yields there. Anything involving timing or the disk is
proven on the device, with `frames.txt` and the budgets.

Below the simulator, `tools/ipod6g/tests/run.sh` runs the pure logic
on the computer: a shell file compiled from its real source with the
simulator's flags, a `rb` table of host calls under it, real files in
a folder the test owns (AGENTS.md « Host tests »). It answers what a
value should be — a resolved path, a track count, the bytes a
rewritten playlist holds — not what the screen shows. Its queue, its
database, its drive and its clock are what a test says they are: what
the code does when a read is slow, the drive down or the database's
copy out is proven there, the simulator showing none of it and the
device not on demand.

## 10. The trunk

The fork also changes the core (inventory: AUDIT.md §5.1): tagcache
(paths and index in RAM, non-destructive commit, incremental scan),
the PNG loader, LCD double buffering, DSP yielding, and a series of
genuine upstream fixes. Sixteen separable groups are candidates for
upstreaming (AUDIT.md §5.2, list kept in BACKLOG.md « Correctifs à
proposer en amont »).

Costs to keep in mind:

- **Shared files**: `apps/keymaps/keymap-ipod.c` serves 12 iPods;
  `settings_list.c` defaults changed for every target. The fork openly
  targets only the 6G, but keep diffs in shared files as narrow as
  possible.
- **Upstream merges** will conflict in `tagcache.c`, `root_menu.c`,
  `quickscreen.c`, `onplay.c`, `menu.c`, `settings_list.c`,
  `english.lang`.
- **Measurement is woven into the trunk fixes** (`tc_stat.*`,
  `lcd_timing`, `ata_command_stats`, the USB ring) and must be split
  out before proposing anything upstream.
