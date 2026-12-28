# Chantecler architecture

How the interface lives inside Rockbox, what runs when, and how to
build, measure and test it. Line numbers drift with every change: a
`shell.c` place is named by its banner (`/* ---------- name ---------- */`),
grep the banner for the current line. Decisions that still constrain
the code are in [DECISIONS.md](DECISIONS.md); interface rules are in
[DESIGN.md](DESIGN.md) (French).

- [1. Overview](#1-overview)
- [2. The core contract](#2-the-core-contract)
- [3. Execution model](#3-execution-model)
- [4. One pass of the loop](#4-one-pass-of-the-loop)
- [5. Map of shell.c](#5-map-of-shellc)
- [6. State](#6-state)
- [7. Measurement](#7-measurement)
- [8. Building](#8-building)
- [9. Simulator and scenarios](#9-simulator-and-scenarios)
- [10. The trunk](#10-the-trunk)

## 1. Overview

The interface is one program, `apps/shell/shell.c` (~18 000 lines) and
its drawing primitives `apps/shell/widgets.c`, compiled into the core
(`apps/SOURCES`) under `HAVE_SHELL`, which only
`firmware/export/config/ipod6g.h` defines. It replaces the root menu,
the System screen and the WPS (`apps/root_menu.c`), turns the core's
splashes into toasts (`apps/gui/splash.c`), and redraws the USB screen
(`apps/gui/usb_screen.c`), the shutdown and the restart prompt
(`apps/misc.c`). The original WPS, file, database and plugin browsers
stay compiled but unreachable.

A legacy of its life as a plugin: most core calls go through the
plugin table (`rb = plugin_get_api()`), but some are direct (`dsp_*`,
`playlist_delete/move/randomise`, `tagcache_update`,
`lang_core_load`…). Two conventions coexist; picking one is an open
decision (AUDIT.md §10). Until then, match the surrounding code.

## 2. The core contract

Everything the core sees of the interface is `apps/shell/shell.h`:

| Entry | Called by | Role |
|---|---|---|
| `shell_screen(now_playing)` | `root_menu.c` | the whole interface; returns the `GO_TO_*` screen it hands over to |
| `shell_usb_begin/show/stopped/tick/end` | `usb_screen.c` | the USB screen, readied before the fonts close |
| `shell_splash`, `shell_splash_progress` | `splash.c` | the core's messages as toasts; `false` until the interface is up |
| `shell_shutdown` | `misc.c` | keep the screen as it is, backlight out |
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
- **The covers thread** (`art_thread`, banner `album art`),
  `PRIORITY_BACKGROUND` (20), lifted to 16 by `art_urgent()` while a
  cover the user is looking at is missing. It decodes covers, wakes
  the disk, and runs the launch's heavy half (`launch_run` body) so
  the loop never blocks on the disk.

Rules, each learned the hard way:

- **Only the main loop reads the button queue.** A second reader eats
  the wheel's events; the 15 s freeze fixed in « browsing while the
  database works no longer freezes the loop » (CHANGES.md) came from
  exactly this.
- **The covers thread never touches interface state**; it fills its
  own slots and posts arrivals (`art_arrival`), the loop picks them
  up. What runs there: decoding, disk wake, the launch body. Nothing
  else.
- **Nothing on the loop may wait on the disk while the database works.**
  `db_blocked()` says the database owns the disk (RAM copy leaving,
  indexer committing); a library column is then left `stale` and
  `db_watch()` reloads it when the copy returns.
- **`recent_sync()` runs only from the loop**, and only when no launch
  is waiting: it rereads a column mid-flight otherwise.
- **The first sound gates the decodes**: `snd_req` holds cover
  decoding back (`art_can`) until the track started, so the launch
  never loses the disk to a cover.
- **Budgeted steps**: long walks run in slices from the loop
  (`stor_step(8000)` µs, `plf_step`), never to completion.

## 4. One pass of the loop

`run()` (banner `in and out`) does, in order:

1. **Decide `anim`** — any movement source: transitions, columns
   easing, volume, toasts, fades, the home grid's drift. Boost the
   CPU while it holds (`boost`), close the measurement session when
   it does not.
2. **Pick the wait.** Animating: poll (`button_get(false)`).
   Idle: `button_get_w_tmo` with the smallest pending deadline —
   art loader ½ s, Now Playing's elapsed ¼ s, keyboard thumb and
   playlist naming 1 tick, grid drift and panel walk 25 Hz, a toast's
   fade-out, the scrolling text's next step. Fonts missing after a
   boot-time commit (it borrows all free memory): retry every 5 s.
3. **Drain buttons.** For each: a non-wheel button first settles the
   launch (`launch_run()`, then `launch_cancel()` if it ran), then
   `handle(b)`.
4. **Budgeted work**: storage walk, playlist naming, makeup, low
   latency while effects show, seek and keyboard wheels, brightness.
5. **Watchers, only when idle** (`!anim && !tk_on`): home counts,
   database generation, podcasts, books, live rows every 10 s,
   battery, `db_watch` (deferred column reloads), charge, panel
   scans.
6. **Launch bookkeeping**: measure the press-to-sound time
   (`snd_req` → `snd_log`), release the hero cover's decode
   (`art_poke`), run `recent_sync()` if a reload was owed.
7. **Draw** (`update()`), then recompute `anim` with what drawing
   revealed (a cover that just arrived starts a fade the top of the
   loop did not know about) and boost again if needed.
8. After drawing, `resume_find()` and the frame statistics.

`launch_*` state is an enum and five flags (`kind/ran/sent/busy/
failed/one`) across seven functions; the panels' walk (`sw`) has an
explicit phase enum — the model to follow when touching either
(AUDIT.md §4.3).

## 5. Map of shell.c

Banner sections in file order; "detaches" is the carving verdict of
AUDIT.md §4.2-4.3 (step 6-7 of the work order §9).

| Banner(s) | Content | Detaches? |
|---|---|---|
| `screen`, `frame statistics` | design tokens; the frame log | counters are written from the logic: needs a counters module first |
| `data` | `item`, `column`, arenas, `cols[]`, `depth` | the base: expose through an internal header |
| `context menus`, `home` | types and tables | with their screens |
| `genres` | `genre_*`, `load_tags` | `genre_*` yes; `load_tags` with the lists |
| `podcasts`, `audiobooks` | `fwalk`, `ep_read` shared | together |
| `playlists` … `Music › Recent` | checked rows, Add Tracks, `load_column` | one block (`db_pass`, `pl_hs` shared) |
| `settings`, `rows` | panel tables | with the panels |
| `album art` … `full-size covers` | index, decode, caches, the covers thread | **yes — the largest autonomous piece (~2 300 lines)** |
| `home layout` … `layout per level` | arithmetic, no state writes | yes |
| `scene graph` | transitions, `fx_for` | not as is: reads all state |
| `the queue` | Up next | with Now Playing |
| `drawing: lists` … `scrolling text` | rows, menus, chrome, toasts | yes, wide boundary |
| `drawing: Now Playing panel`, `quick screens` | | yes |
| `drawing: home`, `Music panel's artwork grid` | `hg_*` | the grid yes (~15 private variables) |
| `Time & Date`, `Storage`, `Track Info`, `Legal Notices`, `keyboard` | own `*_enter/handle/draw`, private state | **yes — the cleanest cuts** |
| `making playlists` | naming, moving rows | yes |
| `Equalizer`, `audio effects` | | yes |
| `full frame`, `navigation` | `draw_frame` | with the scene graph |
| `played / unplayed`, `launch_*` | | after the launch state is one struct |
| `languages` | | yes |
| `context menus: building`, `Add Tracks: checking`, `Up next's menu`, `home` | `enter`, `menu_open/act`, `panel_select` | with input |
| `per-frame update`, `input`, `setup`, `in and out` | `handle()`, `run()` | the kernel, last |
| `USB screen`, `restart`, `charging screen`, `core's splashes` | `shell.h` entry points | yes |

Carving blockers to solve first (AUDIT.md §4.3): the screen state is
14 flags with no single variable; the launch state is scattered; ~30
scene-graph variables are read everywhere; four shared scratch
buffers (`tcs_buf`, `fn_buf`, `sub_buf`, `uniqbuf`) are reused by
nearly every loader.

## 6. State

- **Current screen** = the combination of 14 flags (`home_on`,
  `np_open`, `q_open`, `qs_open`, `qm_open`, `editing`, `view`,
  `section`, `addt.on`, `psel.on`, `lift.c`, `seek_on`, `np_quick`,
  `rate_edit`), untangled by `handle()`'s cascade. The riskiest state
  machine in the file: when adding a screen, search every flag you
  bypass.
- **Columns**: `cols[0..depth]` is the navigation path; each `column`
  owns its items (arena-allocated), selection, easing. A column can
  be `stale` (left empty while the database owned the disk).
- **Shared scratch buffers** are single-owner-at-a-time; a comment at
  the `rows checked` banner records the known overwrite trap.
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
simulated battery and clock for reproducible captures). `sim.sh`
wraps it; `scenarios.sh` plays pixel-compared scenarios on an
invented library (AGENTS.md « Scenarios »).

What the simulator cannot show (AUDIT.md §6.2): priorities
(`art_urgent` compiles empty), disk wake, DMA waits; a read under 512
bytes never yields there. Anything involving timing or the disk is
proven on the device, with `frames.txt` and the budgets.

Below the simulator, `tools/ipod6g/tests/run.sh` runs the pure logic
on the computer: a shell file compiled from its real source with the
simulator's flags, a `rb` table of host calls under it, real files in
a folder the test owns (AGENTS.md « Host tests »). It answers what a
value should be — a resolved path, a track count, the bytes a
rewritten playlist holds — not what the screen shows.

## 10. The trunk

The fork also changes the core (inventory: AUDIT.md §5.1): tagcache
(paths and index in RAM, non-destructive commit, incremental scan),
the PNG loader, LCD double buffering, DSP yielding, and a series of
genuine upstream fixes. Sixteen separable groups are candidates for
upstreaming (AUDIT.md §5.2, list kept in BACKLOG.md « Correctifs à
proposer en amont »).

Costs to keep in mind:

- **Shared files**: `apps/keymaps/keymap-ipod.c` serves 12 iPods;
  `settings_list.c` defaults changed for every target; the plugin API
  table was reordered. The fork openly targets only the 6G, but keep
  diffs in shared files as narrow as possible.
- **Upstream merges** will conflict in `tagcache.c`, `root_menu.c`,
  `quickscreen.c`, `onplay.c`, `menu.c`, `settings_list.c`,
  `english.lang`.
- **Measurement is woven into the trunk fixes** (`tc_stat.*`,
  `lcd_timing`, `ata_command_stats`, the USB ring) and must be split
  out before proposing anything upstream.
