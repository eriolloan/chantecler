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
| `shell.c` | The kernel, and what the interface's files share | 3327 | 73 + 75 | 22 | 20 | yes |
| `widgets.c` | The interface's drawing kit, shared by its screens | 1451 | 56 + 21 | 19 | 0 | no |
| `scene.c` | The scene graph and the frame | 1309 | 8 + 6 | 13 | 17 | yes |
| `art.c` | The covers and the thread that loads them | 2265 | 24 + 32 | 12 | 5 | yes |
| `loaders.c` | Where a column's rows come from, and the walks the panels share | 1077 | 34 + 8 | 12 | 5 | yes |
| `npdraw.c` | Now Playing, Up next over it, and the quick screen | 514 | 15 + 0 | 11 | 9 | yes |
| `chrome.c` | The status bar, the title and header, the database's bar in it, and the toasts | 266 | 18 + 0 | 9 | 5 | yes |
| `input.c` | What a button does | 2039 | 12 + 0 | 9 | 21 | yes |
| `rows.c` | Rows and the column that stacks them | 914 | 8 + 2 | 8 | 11 | yes |
| `layout.c` | The scene's geometry: what each level shows and where it sits | 433 | 21 + 2 | 7 | 4 | yes |
| `playlists.c` | The playlists: the catalog, a playlist's tracks, and making them | 1577 | 44 + 5 | 6 | 7 | yes |
| `stats.c` | The interface's measurement | 575 | 12 + 8 | 6 | 5 | yes |
| `eq.c` | The Equalizer | 478 | 6 + 0 | 5 | 5 | yes |
| `keyboard.c` | The keyboard | 583 | 7 + 0 | 4 | 4 | yes |
| `queue.c` | Up next, over Now Playing | 281 | 4 + 5 | 4 | 8 | yes |
| `clock.c` | Time & Date, the clock screen | 394 | 4 + 0 | 3 | 3 | yes |
| `diskuse.c` | The Storage screen | 294 | 6 + 0 | 3 | 4 | yes |
| `genres.c` | Genres, which the tags spell many ways | 183 | 2 + 0 | 3 | 1 | yes |
| `grid.c` | Home's Music panel: the grid of covers | 489 | 4 + 0 | 2 | 2 | yes |
| `home.c` | The home screen's drawing | 294 | 3 + 1 | 2 | 9 | yes |
| `legal.c` | Legal Notices | 300 | 3 + 0 | 2 | 4 | yes |
| `shows.c` | The shows' and books' state | 328 | 10 + 0 | 2 | 6 | yes |
| `trackinfo.c` | Track Info and Album Info | 301 | 3 + 0 | 2 | 8 | yes |
| `usbscreen.c` | The full-screen states the interface draws with the browser out of the way | 756 | 10 + 0 | 2 | 4 | yes |
| `langs.c` | The language screen | 128 | 2 + 0 | 1 | 2 | yes |

25 modules, 554 exports, 169 dependencies, 42 mutual pairs; largest tangle: 24 modules; 0 exports with no user outside their file.

## Who uses whom

In brackets, how many of the other module's symbols it uses;
`deps.py why A B` names them.

| Module | Uses |
|---|---|
| `art.c` | `shell.c` (19), `widgets.c` (9), `loaders.c` (5), `npdraw.c` (1), `playlists.c` (1) |
| `chrome.c` | `widgets.c` (14), `shell.c` (7), `layout.c` (3), `art.c` (2), `rows.c` (1) |
| `clock.c` | `widgets.c` (14), `scene.c` (2), `shell.c` (2) |
| `diskuse.c` | `widgets.c` (6), `scene.c` (2), `shell.c` (2), `rows.c` (1) |
| `eq.c` | `widgets.c` (13), `shell.c` (3), `scene.c` (2), `input.c` (1), `stats.c` (1) |
| `genres.c` | `shell.c` (2) |
| `grid.c` | `art.c` (17), `widgets.c` (3) |
| `home.c` | `widgets.c` (11), `shell.c` (7), `art.c` (6), `layout.c` (3), `loaders.c` (3), `chrome.c` (1), `grid.c` (1), `npdraw.c` (1), `rows.c` (1) |
| `input.c` | `shell.c` (86), `playlists.c` (26), `loaders.c` (18), `scene.c` (11), `queue.c` (7), `npdraw.c` (6), `shows.c` (6), `stats.c` (6), `art.c` (5), `widgets.c` (4), `chrome.c` (3), `eq.c` (3), `keyboard.c` (3), `clock.c` (2), `diskuse.c` (2), `langs.c` (2), `layout.c` (2), `legal.c` (2), `trackinfo.c` (2), `rows.c` (1), `usbscreen.c` (1) |
| `keyboard.c` | `widgets.c` (13), `scene.c` (2), `input.c` (1), `shell.c` (1) |
| `langs.c` | `shell.c` (11), `chrome.c` (1) |
| `layout.c` | `shell.c` (7), `widgets.c` (6), `chrome.c` (1), `loaders.c` (1) |
| `legal.c` | `widgets.c` (9), `shell.c` (3), `scene.c` (2), `input.c` (1) |
| `loaders.c` | `shell.c` (6), `art.c` (3), `genres.c` (2), `stats.c` (2), `npdraw.c` (1) |
| `npdraw.c` | `shell.c` (13), `widgets.c` (13), `loaders.c` (5), `queue.c` (3), `input.c` (2), `eq.c` (1), `layout.c` (1), `rows.c` (1), `scene.c` (1) |
| `playlists.c` | `shell.c` (18), `loaders.c` (6), `art.c` (2), `scene.c` (2), `chrome.c` (1), `input.c` (1), `keyboard.c` (1) |
| `queue.c` | `playlists.c` (8), `shell.c` (7), `loaders.c` (5), `scene.c` (3), `art.c` (2), `npdraw.c` (1), `stats.c` (1), `widgets.c` (1) |
| `rows.c` | `widgets.c` (31), `shell.c` (29), `loaders.c` (4), `layout.c` (3), `playlists.c` (3), `art.c` (2), `eq.c` (1), `genres.c` (1), `npdraw.c` (1), `queue.c` (1), `scene.c` (1) |
| `scene.c` | `shell.c` (28), `widgets.c` (21), `layout.c` (15), `chrome.c` (8), `npdraw.c` (7), `art.c` (5), `loaders.c` (4), `rows.c` (4), `home.c` (3), `stats.c` (2), `clock.c` (1), `diskuse.c` (1), `eq.c` (1), `keyboard.c` (1), `legal.c` (1), `playlists.c` (1), `trackinfo.c` (1) |
| `shell.c` | `widgets.c` (36), `art.c` (30), `loaders.c` (29), `playlists.c` (20), `stats.c` (15), `chrome.c` (10), `input.c` (9), `scene.c` (9), `layout.c` (7), `shows.c` (6), `npdraw.c` (5), `queue.c` (5), `diskuse.c` (3), `grid.c` (3), `keyboard.c` (3), `rows.c` (3), `usbscreen.c` (3), `clock.c` (1), `eq.c` (1), `home.c` (1) |
| `shows.c` | `loaders.c` (19), `shell.c` (10), `art.c` (2), `chrome.c` (1), `input.c` (1), `npdraw.c` (1) |
| `stats.c` | `shell.c` (15), `art.c` (3), `widgets.c` (3), `npdraw.c` (1), `scene.c` (1) |
| `trackinfo.c` | `widgets.c` (13), `loaders.c` (5), `shell.c` (4), `scene.c` (2), `genres.c` (1), `input.c` (1), `npdraw.c` (1), `rows.c` (1) |
| `usbscreen.c` | `widgets.c` (22), `chrome.c` (2), `shell.c` (2), `input.c` (1) |
| `widgets.c` |  |

## Where the documents' names are

Every function, macro and struct a document names between backticks,
and where the sources define it.

| Name | Defined at | Named in |
|---|---|---|
| `art_poke()` | `apps/shell/art.c:1841` | ARCHITECTURE |
| `art_thread()` | `apps/shell/art.c:1813` | ARCHITECTURE |
| `art_urgent()` | `apps/shell/art.c:158` | ARCHITECTURE |
| `batt_watch()` | `apps/shell/shell.c:2626` | ARCHITECTURE |
| `battery_trap()` | `bootloader/ipod-s5l87xx.c:318` | NOTES |
| `book_watch()` | `apps/shell/shows.c:222` | ARCHITECTURE |
| `boost()` | `apps/shell/shell.c:108` | ARCHITECTURE |
| `button_get()` | `firmware/drivers/button_queue.c:216` | ARCHITECTURE |
| `CASE()` | `tools/ipod6g/tests/fake.h:71` | AGENTS |
| `charge_watch()` | `apps/shell/shell.c:2728` | ARCHITECTURE |
| `clk_moving()` | `apps/shell/clock.c:70` | ARCHITECTURE |
| `col_moving()` | `apps/shell/shell.c:2106` | ARCHITECTURE |
| `db_blocked()` | `apps/shell/shell.c:939` | AGENTS, ARCHITECTURE |
| `db_gen_watch()` | `apps/shell/shell.c:2353` | ARCHITECTURE |
| `db_watch()` | `apps/shell/shell.c:2675` | ARCHITECTURE |
| `disk_for_user()` | `apps/shell/art.c:1884` | ARCHITECTURE |
| `disk_up()` | `apps/shell/art.c:1872` | ARCHITECTURE |
| `draw_column()` | `apps/shell/rows.c:737` | ARCHITECTURE |
| `draw_frame()` | `apps/shell/scene.c:1234` | ARCHITECTURE |
| `eq_moving()` | `apps/shell/eq.c:176` | ARCHITECTURE |
| `fill()` | `apps/shell/widgets.c:280` | ARCHITECTURE |
| `go()` | `apps/shell/scene.c:103` | ARCHITECTURE |
| `handle()` | `apps/shell/input.c:1740` | ARCHITECTURE, DECISIONS |
| `hg_step()` | `apps/shell/grid.c:143` | ARCHITECTURE |
| `hide()` | `apps/shell/shell.c:2615` | ARCHITECTURE |
| `home_watch()` | `apps/shell/shell.c:2332` | ARCHITECTURE |
| `kb_step()` | `apps/shell/keyboard.c:493` | ARCHITECTURE |
| `launch_ask()` | `apps/shell/shell.c:1982` | ARCHITECTURE |
| `launch_cancel()` | `apps/shell/shell.c:1821` | ARCHITECTURE |
| `launch_fail()` | `apps/shell/shell.c:1888` | ARCHITECTURE |
| `launch_job()` | `apps/shell/shell.c:1844` | ARCHITECTURE |
| `launch_run()` | `apps/shell/shell.c:1903` | ARCHITECTURE |
| `light_step()` | `apps/shell/npdraw.c:99` | ARCHITECTURE |
| `load_column()` | `apps/shell/shell.c:945` | ARCHITECTURE |
| `load_fonts()` | `apps/shell/widgets.c:151` | ARCHITECTURE |
| `load_tags()` | `apps/shell/loaders.c:81` | ARCHITECTURE |
| `makeup_step()` | `apps/shell/shell.c:1460` | ARCHITECTURE |
| `pend_watch()` | `apps/shell/shell.c:1918` | ARCHITECTURE |
| `plf_step()` | `apps/shell/playlists.c:612` | ARCHITECTURE |
| `pod_watch()` | `apps/shell/shows.c:138` | ARCHITECTURE |
| `queue_step()` | `apps/shell/queue.c:138` | ARCHITECTURE |
| `recent_sync()` | `apps/shell/shell.c:643` | ARCHITECTURE, DECISIONS |
| `resume_find()` | `apps/shell/input.c:1350` | ARCHITECTURE |
| `root_menu()` | `apps/root_menu.c:966` | ARCHITECTURE |
| `run()` | `apps/shell/shell.c:2743` | ARCHITECTURE |
| `scene_capture()` | `apps/shell/scene.c:821` | ARCHITECTURE |
| `screen_helper_setfont()` | `apps/screen_access.c:58` | AGENTS |
| `session_end()` | `apps/shell/stats.c:399` | ARCHITECTURE |
| `session_frame()` | `apps/shell/stats.c:296` | ARCHITECTURE |
| `setup()` | `apps/shell/shell.c:2523` | ARCHITECTURE |
| `shell_screen()` | `apps/shell/shell.c:3288` | ARCHITECTURE |
| `show()` | `apps/shell/shell.c:2587` | ARCHITECTURE |
| `slot()` | `apps/shell/layout.c:287` | ARCHITECTURE |
| `stor_busy()` | `apps/shell/diskuse.c:128` | ARCHITECTURE |
| `stor_walk()` | `apps/shell/diskuse.c:281` | ARCHITECTURE |
| `struct shell_ui` | `apps/shell/shell_internal.h:502` | ARCHITECTURE |
| `sw_step()` | `apps/shell/shell.c:2440` | ARCHITECTURE |
| `text()` | `apps/shell/widgets.c:318` | ARCHITECTURE |
| `toast_frame()` | `apps/shell/chrome.c:157` | ARCHITECTURE |
| `update()` | `apps/shell/shell.c:2130` | ARCHITECTURE |
| `wd_note()` | `apps/shell/stats.c:364` | ARCHITECTURE |
| `wd_watch()` | `apps/shell/stats.c:115` | ARCHITECTURE |
| `wheel_status()` | `firmware/target/arm/ipod/button-clickwheel.c:336` | NOTES |
| `write_log()` | `apps/shell/stats.c:447` | ARCHITECTURE |
