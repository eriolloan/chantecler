# The interface's modules

<!-- Written whole by tools/ipod6g/docsync.py, from the device build's
     objects and the sources. Never edited by hand, and a conflict in it
     is never resolved by hand: run docsync.py again. -->

What each file under `apps/shell/` is, who uses whom, and where the
functions the documents name are today. `check.sh` rewrites this file;
[ARCHITECTURE.md](ARCHITECTURE.md#5-map-of-the-modules) says how to
read it.

## Modules

A role is the first sentence of the module's header. Exports are what
other files link against, code + data; a module is used by, and uses,
so many others.

| Module | Role | Lines | Exports (code + data) | Used by | Uses | In a cycle |
|---|---|---|---|---|---|---|
| `shell.c` | The kernel, and what the interface's files share | 2011 | 45 + 24 | 24 | 24 | yes |
| `widgets.c` | The interface's drawing kit, shared by its screens | 1451 | 56 + 21 | 19 | 0 | no |
| `loaders.c` | Where a column's rows come from, and the walks the panels share | 1077 | 34 + 8 | 14 | 5 | yes |
| `scene.c` | The scene graph and the frame | 1311 | 8 + 6 | 14 | 19 | yes |
| `art.c` | The covers and the thread that loads them | 2189 | 21 + 32 | 13 | 9 | yes |
| `npdraw.c` | Now Playing, Up next over it, and the quick screen | 516 | 15 + 0 | 13 | 11 | yes |
| `input.c` | What a button does | 2001 | 11 + 0 | 11 | 25 | yes |
| `stats.c` | The interface's measurement | 709 | 21 + 20 | 11 | 4 | yes |
| `chrome.c` | The status bar, the title and header, the database's bar in it, and the toasts | 268 | 18 + 0 | 10 | 7 | yes |
| `playlists.c` | The playlists: the catalog, a playlist's tracks, and making them | 1578 | 44 + 5 | 9 | 8 | yes |
| `rows.c` | Rows and the column that stacks them | 917 | 8 + 2 | 9 | 15 | yes |
| `home.c` | The home screen: its menu and the panel beside it | 590 | 8 + 8 | 8 | 15 | yes |
| `layout.c` | The scene's geometry: what each level shows and where it sits | 435 | 21 + 2 | 7 | 6 | yes |
| `queue.c` | Up next, over Now Playing | 305 | 5 + 13 | 7 | 9 | yes |
| `addtracks.c` | Add Tracks' store: the tracks checked for a playlist | 183 | 11 + 1 | 6 | 3 | yes |
| `launch.c` | A press that plays | 426 | 16 + 11 | 6 | 10 | yes |
| `eq.c` | The Equalizer | 478 | 6 + 0 | 5 | 5 | yes |
| `prefs.c` | The settings panels | 426 | 9 + 8 | 5 | 3 | yes |
| `drive.c` | The drive's power, as the interface asks for it | 124 | 4 + 0 | 4 | 2 | yes |
| `keyboard.c` | The keyboard | 583 | 7 + 0 | 4 | 4 | yes |
| `clock.c` | Time & Date, the clock screen | 394 | 4 + 0 | 3 | 3 | yes |
| `diskuse.c` | The Storage screen | 294 | 6 + 0 | 3 | 4 | yes |
| `genres.c` | Genres, which the tags spell many ways | 183 | 2 + 0 | 3 | 1 | yes |
| `shows.c` | The shows' and books' state | 329 | 10 + 0 | 3 | 7 | yes |
| `grid.c` | Home's Music panel: the grid of covers | 489 | 4 + 0 | 2 | 2 | yes |
| `legal.c` | Legal Notices | 300 | 3 + 0 | 2 | 4 | yes |
| `trackinfo.c` | Track Info and Album Info | 301 | 3 + 0 | 2 | 8 | yes |
| `usbscreen.c` | The full-screen states the interface draws with the browser out of the way | 756 | 10 + 0 | 2 | 4 | yes |
| `langs.c` | The language screen | 129 | 2 + 0 | 1 | 3 | yes |

29 modules, 573 exports, 220 dependencies, 60 mutual pairs; largest tangle: 28 modules; 0 exports with no user outside their file.

## Who uses whom

In brackets, how many of the other module's symbols it uses;
`deps.py why A B` names them.

| Module | Uses |
|---|---|
| `addtracks.c` | `playlists.c` (7), `loaders.c` (1), `shell.c` (1) |
| `art.c` | `widgets.c` (9), `shell.c` (8), `loaders.c` (5), `stats.c` (5), `home.c` (3), `drive.c` (1), `launch.c` (1), `npdraw.c` (1), `playlists.c` (1) |
| `chrome.c` | `widgets.c` (14), `shell.c` (5), `layout.c` (3), `art.c` (2), `addtracks.c` (1), `home.c` (1), `rows.c` (1) |
| `clock.c` | `widgets.c` (14), `scene.c` (2), `shell.c` (2) |
| `diskuse.c` | `widgets.c` (6), `scene.c` (2), `shell.c` (2), `rows.c` (1) |
| `drive.c` | `art.c` (4), `stats.c` (1) |
| `eq.c` | `widgets.c` (13), `shell.c` (3), `scene.c` (2), `input.c` (1), `stats.c` (1) |
| `genres.c` | `shell.c` (2) |
| `grid.c` | `art.c` (17), `widgets.c` (3) |
| `home.c` | `loaders.c` (17), `widgets.c` (11), `art.c` (7), `shell.c` (7), `stats.c` (5), `layout.c` (3), `queue.c` (3), `drive.c` (2), `shows.c` (2), `chrome.c` (1), `grid.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `rows.c` (1) |
| `input.c` | `shell.c` (40), `playlists.c` (26), `loaders.c` (17), `queue.c` (16), `prefs.c` (11), `scene.c` (11), `addtracks.c` (8), `launch.c` (8), `home.c` (7), `npdraw.c` (6), `shows.c` (6), `art.c` (5), `stats.c` (4), `widgets.c` (4), `chrome.c` (3), `eq.c` (3), `keyboard.c` (3), `clock.c` (2), `diskuse.c` (2), `langs.c` (2), `layout.c` (2), `legal.c` (2), `trackinfo.c` (2), `rows.c` (1), `usbscreen.c` (1) |
| `keyboard.c` | `widgets.c` (13), `scene.c` (2), `input.c` (1), `shell.c` (1) |
| `langs.c` | `shell.c` (9), `prefs.c` (2), `chrome.c` (1) |
| `launch.c` | `loaders.c` (6), `shell.c` (6), `art.c` (5), `scene.c` (5), `stats.c` (5), `chrome.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `queue.c` (1) |
| `layout.c` | `widgets.c` (6), `shell.c` (5), `addtracks.c` (1), `chrome.c` (1), `home.c` (1), `loaders.c` (1) |
| `legal.c` | `widgets.c` (9), `shell.c` (3), `scene.c` (2), `input.c` (1) |
| `loaders.c` | `shell.c` (6), `art.c` (3), `genres.c` (2), `stats.c` (2), `npdraw.c` (1) |
| `npdraw.c` | `widgets.c` (13), `queue.c` (6), `launch.c` (5), `loaders.c` (5), `prefs.c` (3), `input.c` (2), `shell.c` (2), `eq.c` (1), `layout.c` (1), `rows.c` (1), `scene.c` (1) |
| `playlists.c` | `shell.c` (17), `loaders.c` (6), `art.c` (2), `scene.c` (2), `chrome.c` (1), `input.c` (1), `keyboard.c` (1), `queue.c` (1) |
| `prefs.c` | `rows.c` (2), `npdraw.c` (1), `shell.c` (1) |
| `queue.c` | `playlists.c` (8), `loaders.c` (5), `shell.c` (5), `scene.c` (3), `drive.c` (2), `launch.c` (1), `npdraw.c` (1), `stats.c` (1), `widgets.c` (1) |
| `rows.c` | `widgets.c` (31), `shell.c` (17), `addtracks.c` (5), `loaders.c` (4), `prefs.c` (4), `layout.c` (3), `playlists.c` (3), `art.c` (2), `queue.c` (2), `eq.c` (1), `genres.c` (1), `home.c` (1), `npdraw.c` (1), `scene.c` (1), `stats.c` (1) |
| `scene.c` | `widgets.c` (21), `layout.c` (15), `shell.c` (13), `chrome.c` (8), `launch.c` (8), `npdraw.c` (7), `home.c` (6), `art.c` (5), `stats.c` (5), `loaders.c` (4), `rows.c` (4), `addtracks.c` (1), `clock.c` (1), `diskuse.c` (1), `eq.c` (1), `keyboard.c` (1), `legal.c` (1), `playlists.c` (1), `trackinfo.c` (1) |
| `shell.c` | `widgets.c` (36), `stats.c` (24), `art.c` (20), `launch.c` (16), `loaders.c` (16), `playlists.c` (11), `chrome.c` (10), `home.c` (8), `input.c` (8), `queue.c` (8), `layout.c` (7), `scene.c` (7), `prefs.c` (6), `npdraw.c` (4), `shows.c` (4), `diskuse.c` (3), `grid.c` (3), `keyboard.c` (3), `usbscreen.c` (3), `drive.c` (2), `addtracks.c` (1), `clock.c` (1), `eq.c` (1), `rows.c` (1) |
| `shows.c` | `loaders.c` (19), `shell.c` (7), `home.c` (3), `art.c` (2), `chrome.c` (1), `input.c` (1), `npdraw.c` (1) |
| `stats.c` | `art.c` (3), `widgets.c` (3), `npdraw.c` (1), `scene.c` (1) |
| `trackinfo.c` | `widgets.c` (13), `loaders.c` (5), `shell.c` (4), `scene.c` (2), `genres.c` (1), `input.c` (1), `npdraw.c` (1), `rows.c` (1) |
| `usbscreen.c` | `widgets.c` (22), `chrome.c` (2), `shell.c` (2), `input.c` (1) |
| `widgets.c` |  |

## Where the documents' names are

Every function, macro and struct a document names between backticks,
and where the sources define it.

| Name | Defined at | Named in |
|---|---|---|
| `art_poke()` | `apps/shell/art.c:1821` | ARCHITECTURE |
| `art_thread()` | `apps/shell/art.c:1793` | ARCHITECTURE |
| `art_urgent()` | `apps/shell/art.c:161` | ARCHITECTURE |
| `batt_watch()` | `apps/shell/shell.c:1322` | ARCHITECTURE |
| `battery_trap()` | `bootloader/ipod-s5l87xx.c:318` | NOTES |
| `book_watch()` | `apps/shell/shows.c:223` | ARCHITECTURE |
| `boost()` | `apps/shell/shell.c:112` | ARCHITECTURE |
| `button_get()` | `firmware/drivers/button_queue.c:216` | ARCHITECTURE |
| `CASE()` | `tools/ipod6g/tests/fake.h:71` | AGENTS |
| `charge_watch()` | `apps/shell/shell.c:1424` | ARCHITECTURE |
| `clk_moving()` | `apps/shell/clock.c:70` | ARCHITECTURE |
| `col_moving()` | `apps/shell/shell.c:1095` | ARCHITECTURE |
| `db_blocked()` | `apps/shell/shell.c:551` | AGENTS, ARCHITECTURE |
| `db_gen_watch()` | `apps/shell/shell.c:1174` | ARCHITECTURE |
| `db_watch()` | `apps/shell/shell.c:1371` | ARCHITECTURE |
| `disk_for_user()` | `apps/shell/drive.c:73` | ARCHITECTURE |
| `disk_up()` | `apps/shell/drive.c:61` | ARCHITECTURE |
| `draw_column()` | `apps/shell/rows.c:740` | ARCHITECTURE |
| `draw_frame()` | `apps/shell/scene.c:1236` | ARCHITECTURE |
| `eq_moving()` | `apps/shell/eq.c:176` | ARCHITECTURE |
| `fill()` | `apps/shell/widgets.c:280` | ARCHITECTURE |
| `go()` | `apps/shell/scene.c:105` | ARCHITECTURE |
| `handle()` | `apps/shell/input.c:1702` | ARCHITECTURE, DECISIONS |
| `header_for()` | `apps/shell/shell.c:720` | ARCHITECTURE |
| `hg_step()` | `apps/shell/grid.c:143` | ARCHITECTURE |
| `hide()` | `apps/shell/shell.c:1311` | ARCHITECTURE |
| `home_watch()` | `apps/shell/home.c:453` | ARCHITECTURE |
| `kb_step()` | `apps/shell/keyboard.c:493` | ARCHITECTURE |
| `launch_ask()` | `apps/shell/launch.c:271` | ARCHITECTURE |
| `launch_cancel()` | `apps/shell/launch.c:112` | ARCHITECTURE |
| `launch_fail()` | `apps/shell/launch.c:177` | ARCHITECTURE |
| `launch_job()` | `apps/shell/launch.c:135` | ARCHITECTURE |
| `launch_run()` | `apps/shell/launch.c:192` | ARCHITECTURE |
| `light_step()` | `apps/shell/npdraw.c:101` | ARCHITECTURE |
| `load_column()` | `apps/shell/shell.c:557` | ARCHITECTURE |
| `load_fonts()` | `apps/shell/widgets.c:151` | ARCHITECTURE |
| `load_note()` | `apps/shell/stats.c:147` | ARCHITECTURE |
| `load_tags()` | `apps/shell/loaders.c:81` | ARCHITECTURE |
| `makeup_step()` | `apps/shell/shell.c:1009` | ARCHITECTURE |
| `panel_open()` | `apps/shell/prefs.c:389` | ARCHITECTURE |
| `pend_watch()` | `apps/shell/launch.c:207` | ARCHITECTURE |
| `plf_step()` | `apps/shell/playlists.c:613` | ARCHITECTURE |
| `pod_watch()` | `apps/shell/shows.c:139` | ARCHITECTURE |
| `prow_setting()` | `apps/shell/prefs.c:300` | ARCHITECTURE |
| `queue_step()` | `apps/shell/queue.c:140` | ARCHITECTURE |
| `recent_sync()` | `apps/shell/shell.c:278` | ARCHITECTURE, DECISIONS |
| `resume_find()` | `apps/shell/launch.c:390` | ARCHITECTURE |
| `root_menu()` | `apps/root_menu.c:966` | ARCHITECTURE |
| `run()` | `apps/shell/shell.c:1439` | ARCHITECTURE |
| `scene_capture()` | `apps/shell/scene.c:823` | ARCHITECTURE |
| `screen_helper_setfont()` | `apps/screen_access.c:58` | AGENTS |
| `session_end()` | `apps/shell/stats.c:533` | ARCHITECTURE |
| `session_frame()` | `apps/shell/stats.c:430` | ARCHITECTURE |
| `setup()` | `apps/shell/shell.c:1222` | ARCHITECTURE |
| `shell_screen()` | `apps/shell/shell.c:1972` | ARCHITECTURE |
| `show()` | `apps/shell/shell.c:1283` | ARCHITECTURE |
| `slot()` | `apps/shell/layout.c:289` | ARCHITECTURE |
| `snd_arm()` | `apps/shell/stats.c:94` | ARCHITECTURE |
| `snd_heard()` | `apps/shell/stats.c:115` | ARCHITECTURE |
| `snd_start()` | `apps/shell/launch.c:41` | ARCHITECTURE |
| `stor_busy()` | `apps/shell/diskuse.c:128` | ARCHITECTURE |
| `stor_walk()` | `apps/shell/diskuse.c:281` | ARCHITECTURE |
| `struct shell_ui` | `apps/shell/shell_internal.h:350` | ARCHITECTURE |
| `sw_step()` | `apps/shell/home.c:517` | ARCHITECTURE |
| `text()` | `apps/shell/widgets.c:318` | ARCHITECTURE |
| `toast_frame()` | `apps/shell/chrome.c:159` | ARCHITECTURE |
| `update()` | `apps/shell/shell.c:1119` | ARCHITECTURE |
| `wd_note()` | `apps/shell/stats.c:498` | ARCHITECTURE |
| `wd_watch()` | `apps/shell/stats.c:249` | ARCHITECTURE |
| `wheel_status()` | `firmware/target/arm/ipod/button-clickwheel.c:336` | NOTES |
| `write_log()` | `apps/shell/stats.c:581` | ARCHITECTURE |
